#pragma once
#include <algorithm>
#include <functional>
#include <type_traits>
#include <map>
#include <set>
#include <atomic>
#include "LtmNfa.h"
#include <cstdint>
#include <unordered_map>
#include <memory>
#include <string>
#include <vector>

namespace rakupp {

// A sorted flat map exposing the std::map subset the matcher uses. The parse
// tree's child/named maps are built, snapshot-copied, and torn down constantly
// during a grammar parse, and std::map pays one heap node per key where one
// contiguous buffer suffices — profiled at ~45% of a capturing parse in
// allocator time, 28% in memo teardown alone. Iteration stays key-sorted,
// exactly like std::map, because Match assembly walks these in key order.
// Unlike std::map, mutation invalidates references/iterators to OTHER
// entries — the matcher re-looks-up by key around its continuations, which
// is why the swap is safe here; don't hold a reference across an insert.
template <typename V>
class FlatMap {
    using Vec = std::vector<std::pair<std::string, V>>;
    Vec v_;
    static bool keyLess(const std::pair<std::string, V>& e, const std::string& k) { return e.first < k; }
public:
    using value_type = typename Vec::value_type;
    using iterator = typename Vec::iterator;
    using const_iterator = typename Vec::const_iterator;
    iterator begin() { return v_.begin(); }
    iterator end() { return v_.end(); }
    const_iterator begin() const { return v_.begin(); }
    const_iterator end() const { return v_.end(); }
    bool empty() const { return v_.empty(); }
    size_t size() const { return v_.size(); }
    void clear() { v_.clear(); }
    iterator find(const std::string& k) {
        auto it = std::lower_bound(v_.begin(), v_.end(), k, keyLess);
        return it != v_.end() && it->first == k ? it : v_.end();
    }
    const_iterator find(const std::string& k) const {
        auto it = std::lower_bound(v_.begin(), v_.end(), k, keyLess);
        return it != v_.end() && it->first == k ? it : v_.end();
    }
    size_t count(const std::string& k) const { return find(k) != v_.end() ? 1 : 0; }
    V& operator[](const std::string& k) {
        auto it = std::lower_bound(v_.begin(), v_.end(), k, keyLess);
        if (it == v_.end() || it->first != k) it = v_.insert(it, {k, V{}});
        return it->second;
    }
    size_t erase(const std::string& k) {
        auto it = find(k);
        if (it == v_.end()) return 0;
        v_.erase(it);
        return 1;
    }
    iterator erase(const_iterator it) { return v_.erase(it); }
};

// Non-owning callable reference for match continuations: two words, no heap, one
// indirect call. Continuations only live for the duration of the match call chain
// (they are never stored), so borrowing the callable from the caller's stack is safe.
struct FnRef {
    void* ctx;
    bool (*fn)(void*, long);
    template <class F, class = std::enable_if_t<!std::is_same_v<std::decay_t<F>, FnRef>>>
    FnRef(F&& f) : ctx((void*)&f), fn([](void* c, long v) { return (*(std::remove_reference_t<F>*)c)(v); }) {}
    bool operator()(long v) const { return fn(ctx, v); }
};

// Interpreter callbacks that let the grammar matcher evaluate embedded Raku at
// match time — code assertions, `:my`/`{…}` side-effects, runtime `$var` atoms,
// and `** { … }` quantifier bounds — all against the interpreter's live scope.
struct ParseNode; // declared below — the hooks reference completed nodes
struct RxCursorCaps;   // defined below, once ChildMap is — the mid-match cursor's capture lists

// A rule parameter's value travels through the matcher as a string. A value
// that is not a Str is tagged so it reaches the callee's code blocks with its
// type (#150): "\x04" + tag + its Str form, tag B (Bool), I (Int), N (Num) or
// T (a type object). Any other object is tag V: "\x04V" + an index into the
// parse's value table + "\x1f" + its Str form, so `<entity-name($obj)>` hands
// the callee the object itself. A Str stays as it is. Interpolated into a
// pattern, or read as an atom, a parameter is its Str form: rxArgStr.
inline bool rxArgTagged(const std::string& v) { return v.size() >= 2 && v[0] == '\x04'; }
inline std::string rxArgStr(const std::string& v) {
    if (!rxArgTagged(v)) return v;
    if (v[1] == 'V') {
        size_t sep = v.find('\x1f', 2);
        if (sep != std::string::npos) return v.substr(sep + 1);
    }
    return v.substr(2);
}

struct GrammarHooks {
    using NamedMap = FlatMap<std::pair<long, long>>; // named-capture byte spans, for $/ / $<x>
    using ParamMap = std::map<std::string, std::string>;           // current rule params, e.g. $indent
    // Action firing DURING the match, Rakudo-style: a completed subrule fires its
    // action method immediately — and a later backtrack/overall failure does NOT
    // unfire it (HTTP::Header sets header fields from actions of a parse whose
    // TOP ultimately fails on a missing trailing newline). hasAction gates the
    // node assembly so rules with no method cost nothing; onRule fires it.
    // Fired on FRESH completions only — a memo replay reuses the first firing —
    // and never inside a probe (a memo entry a probe left fires on its first real replay).
    std::function<bool(const std::string&)> hasAction;
    std::function<void(ParseNode)> onRule; // by value: fire sites move their freshly built node in
    std::function<bool(const std::string&, long, long, const NamedMap&, const ParamMap&)> assertPass; // <?{…}>
    // Same as `assertPass`, but carrying the POSITIONAL captures, so the
    // assertion's `$/` is the CURSOR — the match so far, with `$0` and friends.
    // Preferred over `assertPass` when set.
    std::function<bool(const std::string&, long, long, const NamedMap&,
                       const std::vector<std::pair<long, long>>&, const ParamMap&)> assertPassCaps;
    // …and with the cursor's OCCURRENCE LISTS too, as `runCursor` below gives a
    // block: a quantified capture reads as its list (`(\w)+ <?{ $0.tail eq "b" }>`,
    // S05-capture/caps.t), not as the last occurrence's flat span. Preferred
    // over `assertPassCaps` when set.
    std::function<bool(const std::string&, long, long, const NamedMap&,
                       const std::vector<std::pair<long, long>>&,
                       const RxCursorCaps&, const ParamMap&)> assertPassCursor;
    std::function<void(const std::string&, long, long, const NamedMap&, const ParamMap&)> run;        // :my / {…}
    // Same as `run`, but carrying the POSITIONAL captures too so the block's `$/`
    // can offer `$0`. Set by the plain-regex path; preferred over `run` when set.
    std::function<void(const std::string&, long, long, const NamedMap&,
                       const std::vector<std::pair<long, long>>&, const ParamMap&)> runCaps;
    // Same again, plus the cursor's per-name occurrence lists — so `$<n>` inside
    // the block has the SHAPE it will have when the match finishes, list and all.
    // Preferred over `runCaps` when set.
    std::function<void(const std::string&, long, long, const NamedMap&,
                       const std::vector<std::pair<long, long>>&,
                       const RxCursorCaps&, const ParamMap&)> runCursor;
    std::function<std::string(const std::string&, const NamedMap&, const ParamMap&)> str;             // $var atom
    // A rule ARGUMENT evaluated as Raku code (`<.on(False)>`, `<r($n - 1)>`),
    // answered in the tagged form rxArgEncode gives (see below): the value
    // keeps its type on its way to the callee's parameter.
    std::function<std::string(const std::string&, const ParamMap&)> argVal;
    std::function<std::pair<long,long>(const std::string&, const NamedMap&, const ParamMap&)> range;  // ** {…}
    // Save/restore interpreter side-effect state (`:my` vars, deferred makes) so an LTM
    // collect pass can measure branch lengths without polluting the commit pass.
    std::function<std::shared_ptr<void>()> saveState;
    std::function<void(std::shared_ptr<void>)> restoreState;
    // Snapshot the `*`-twigil dynamics live right now, to hang on the node being
    // recorded (see ParseNode::dynScope). Answers null when there are none.
    std::function<std::shared_ptr<const void>()> captureDyn;
    // LTM subrule expansion (phase 3): hand the NFA builder a named rule's
    // PATTERN TEXT + compile flags, or answer false for anything it will not
    // vouch for (builtins unless lexically shadowed, qualified names, protos,
    // sigspace rules). The NFA compiles and OWNS the callee; the text also
    // serves as a staleness stamp, since named-regex registration is
    // last-wins and a re-declared token must invalidate cached expansions.
    std::function<bool(const std::string& name, std::string& text, std::string& flags)> namedRule;
    // A plain regex's `<name>` / `<&name>` reaching a lexical `my regex NAME`
    // — the BACKTRACKING kind: answer its compiled body so the call threads its
    // continuation through it, as the grammar path does. The atomic resolver
    // took the callee's first match and never came back for another, so
    // `my regex r { <?> || x <&r> }; "x" ~~ /<&r> $/` matched "" at 1 instead
    // of "x" at 0. Null (or a null answer: a token/rule, or a name it does not
    // know) keeps the resolver.
    std::function<std::shared_ptr<const class Regex>(const std::string& name)> lexCallee;
    // A `<name>` that is neither a rule nor a proto of the grammar but an
    // ORDINARY METHOD on it. Rakudo compiles every subrule call as a method
    // call on the cursor, so `<.panic("…")>` reaches `method panic` — the
    // die-for-parse-errors idiom (issue #64). hasMethod answers once per name
    // (cached in GrammarRuleMeta); callMethod invokes the method with the
    // cursor as `self` and answers 1 matched (endOut/nodeOut filled) or 0
    // failed. `cursor` lets the method's own `self.rule(…)` re-enter this
    // very matcher. An exception thrown inside propagates out of the parse.
    std::function<bool(const std::string&)> hasMethod;
    // The grammar's metaclass overrides `find_method` (a profiler, a tracer —
    // roast's Advent::GrammarProfiler): Rakudo resolves EVERY subrule call
    // through it, so the rules the grammar defines go through callMethod too,
    // which asks the HOW for the code to run. A rule body the HOW's answer
    // calls back into (`$meth($cursor)`) runs directly (GrammarMatcher::
    // directOnce_). LTM probes measure the rules themselves, never the hook.
    bool viaHow = false;
    std::function<int(const std::string& name, const std::string& args, long pos,
                      const NamedMap&, const std::vector<std::pair<long, long>>&, const ParamMap&,
                      struct RxCursorCall& cursor, long& endOut, ParseNode& nodeOut)> callMethod;
    // `<{ code }>` — the block runs at match time, with the cursor as `$/`, and
    // its RESULT is the pattern: a Regex value is called as itself (its own
    // adverbs kept), anything else is its Str read as regex SOURCE, a List is
    // an alternation of its elements. `flags` carries the character adverbs
    // in force at the assertion (`i`, `m`), which reach into the callee as
    // they do for `<$var>`. Answers the compiled callee — owned and cached by
    // the interpreter, so the pointer outlives the match — and throws for a
    // result that is no pattern at all (undefined, or the null regex).
    std::function<const class Regex*(const std::string& code, long from, long to,
                                     const NamedMap&, const std::vector<std::pair<long, long>>&,
                                     const ParamMap&, const std::string& flags)> dynRule;
};

// A node of the parse tree recorded by the backtracking GrammarMatcher: which rule
// matched which span, its positional captures ($0..) and named/subrule children.
// A leaf with an empty `name` records a plain named capture ($<x>=[…]), not a rule.
// The child map is FROZEN behind a shared_ptr when the node is recorded, so
// re-recording a memoized sub-match is a refcount bump, not a subtree copy.
struct ParseNode;
using ChildMap = FlatMap<std::vector<ParseNode>>;

// What a MID-MATCH code block needs beyond the flat capture spans: the per-name
// occurrence lists and which captures are list-valued. Without them the `$/` a
// `{…}` block sees collapses every repeated name to its last occurrence, so
// `<n> '+' <n> { $<n>.elems }` read 0 where the finished match reads 2.
struct RxCursorCaps {
    const ChildMap* children = nullptr;
    const std::map<int, std::vector<std::pair<long, long>>>* capReps = nullptr;
    std::shared_ptr<const std::set<int>> listCaps;
    std::shared_ptr<const std::set<std::string>> listNames;
    bool block = true;   // the code is a `{ … }` or an assertion, not a `:my …;`
    std::shared_ptr<const void>* made = nullptr;   // where a `make` in the code goes, the frame's (MState::made)
};
// The cursor — the match so far of the frame whose code is about to be read —
// for the code a hook evaluates with no captures of its own among its
// arguments: a subrule's arguments, `** { … }`, `<{ … }>` and `$( … )`. The
// engine sets it round every such call whose text rxReadsMatch says can look at
// the match, and the hook that meets such text builds its `$/` from it.
struct RxCursor {
    long from = 0, to = 0;
    const GrammarHooks::NamedMap* named = nullptr;
    const std::vector<std::pair<long, long>>* caps = nullptr;
    RxCursorCaps cc;
};
bool readsMade(const std::string& code);      // …or `.made` / `.ast`, what an action or a block gave?
bool rxReadsMatch(const std::string& code);   // does the text name `$/`, `$0`, `$<x>`, `$¢`?
const RxCursor*& rxCursor();                  // this thread's, null outside such a call
struct RxCursorHold {
    const RxCursor* was;
    bool on;
    RxCursorHold(const RxCursor& c, bool use) : was(nullptr), on(use) { if (on) { was = rxCursor(); rxCursor() = &c; } }
    RxCursorHold(const RxCursorHold&) = delete;
    ~RxCursorHold() { if (on) rxCursor() = was; }
};
struct ParseNode {
    std::string name;
    std::string actualRule; // proto entry: the winning `name:sym<…>` candidate (else empty)
    long from = 0, to = 0;
    // Which `$n` of its PARENT's scope this node is, when it is a positional
    // capture that captured something itself (-1 = a named capture or a rule,
    // which the parent files under its name instead).
    int capLocal = -1;
    // Nonzero when this record is one of two keys for ONE capture:
    // `<alias=rule>` files the match under the alias AND the rule name, and
    // both records carry the same id, so a builder makes ONE Match and
    // publishes it under each key — Rakudo's `$<v> === $<rule>`, with the
    // rule's action fired once. Built per record, the action fired once per
    // key and nested aliases rebuilt each subtree 2^depth times (YAMLish).
    uint64_t aliasId = 0;
    std::vector<std::pair<long, long>> caps;              // positional captures ($0,$1,…)
    GrammarHooks::NamedMap named;                         // named-capture spans ($<x>)
    std::shared_ptr<const ChildMap> kids;                 // frozen sub-trees (null = leaf); a vector collates repeated captures
    // capture keys under a repetition quantifier in THIS rule's pattern (<pair>* etc.):
    // list-valued regardless of occurrence count (Rakudo: even 0 or 1 gives an Array).
    // Shared from the rule's compiled Regex; null = none.
    std::shared_ptr<const std::set<std::string>> listNames;
    // positional captures under a repetition quantifier (`(...)+` → $0 is an Array
    // of every occurrence, as in Rakudo): which indices are list-valued, and the
    // per-iteration spans. Shared/frozen like kids; null = none.
    std::shared_ptr<const std::set<int>> listCaps;
    std::shared_ptr<const std::map<int, std::vector<std::pair<long, long>>>> capReps;
    // The `*`-twigil dynamics that were LIVE when this rule completed — its own
    // `:my %*FOO` and every enclosing rule's. The scope has to travel with the
    // node because actions do NOT run at the fire site: they replay bottom-up
    // from this tree after the whole parse, by which time each subrule's exit
    // has rolled its dynamic scope back (saveState/restoreState). Opaque here
    // for the same reason saveState's state is — Regex.h does not know Value.
    // Null whenever the parse declared no dynamics, which is the usual case and
    // reduces the cost for most grammars to one null pointer per node.
    std::shared_ptr<const void> dynScope;
    std::shared_ptr<const void> made;   // what the callee's own code `make`d, opaque too: RegexCode.h
};

// Result of a regex match against a subject string (byte offsets).
struct RxMatch {
    bool matched = false;
    long from = 0, to = 0;
    std::vector<std::pair<long, long>> caps;            // positional captures ($0,$1,..); {-1,-1} = unset
    std::map<int, std::vector<std::pair<long, long>>> capReps; // occurrences per list-valued positional capture
    std::set<int> listCaps;                             // which positional indices are list-valued ($n under */+/**)
    GrammarHooks::NamedMap named;                       // named captures ($<name>) byte ranges
    ChildMap children;                                  // per-name occurrence list; repeated captures collate here
    std::shared_ptr<const std::set<std::string>> listNames; // subrule keys under a quantifier → always list-valued
    std::shared_ptr<const std::set<std::string>> hashNames; // `%<name>=…` keys → built as a Hash of matched strings
    std::shared_ptr<const void> made;                   // what its own code `make`d (ParseNode::made)
};

// A capture that captured something of its own is recorded as a child under this
// key plus its flat slot, so the one map carries both kinds of child and the
// collation/backtracking already written for names serves positional captures
// too. The prefix cannot collide with a capture NAME: no Raku identifier holds a
// control character. Presentation reads `ParseNode::capLocal`, not the key.
// RAKUPP_GRAMMAR_FAST: 1 (the default) = grammars that can be are matched by
// the compiled matcher, 0 = off, 2 ("check") = both matchers run and their
// trees and action logs are compared, the old one's answer standing.
int grammarFastMode();
bool parseNodeSame(const ParseNode& a, const ParseNode& b, std::string& why);

inline bool isPositionalKey(const std::string& k) { return !k.empty() && k[0] == '\x01'; }

// A fresh ParseNode::aliasId. Ids only have to differ between the siblings of
// one frame, which a single thread records, so a per-thread counter will do.
inline uint64_t newAliasId() { static thread_local uint64_t n = 0; return ++n; }

// Resolver for grammar subrule calls <name>: match rule `name` against `subj`
// anchored at `pos`; on success fill `out` (with out.to = end offset) and return true.
using SubResolver = std::function<bool(const std::string& name, const std::string& subj, long pos, RxMatch& out)>;

// The compiled pattern a LEXICAL subrule (`my token sp { … }`) stands for, as
// the caller that resolves those names knows it — or null when it cannot say
// (a body that reads runtime values). A lookbehind consults it to bound how far
// back its window reaches; without it a call to `<sp>` inside `<?after …>` was
// of unknown width and the window was the whole prefix, at every position.
// Installed per thread for the duration of a search by LexRegexScope.
using LexRegexLookup = std::function<std::shared_ptr<const Regex>(const std::string& name)>;
struct LexRegexScope {
    const LexRegexLookup* saved;
    explicit LexRegexScope(const LexRegexLookup* f);
    ~LexRegexScope();
    LexRegexScope(const LexRegexScope&) = delete;
    LexRegexScope& operator=(const LexRegexScope&) = delete;
};

// Per-rule-name metadata the GrammarMatcher caches once and subrule call sites
// reuse on every call (via a pointer cached on the compiled AST node), so the
// hot path never re-resolves the name through string-keyed maps.
class Regex;
struct GrammarFast;
struct GrammarRuleMeta {
    bool ratchet = false; int id = 0;
    Regex* singleChar = nullptr;   // !=null: body is one char matcher (inlined at call sites)
    const void* rule = nullptr;    // the GrammarMatcher::Rule* this name resolves to (null = unknown)
    Regex* noArg = nullptr;        // pre-compiled body for a parameterless rule
    const std::vector<std::string>* proto = nullptr; // protoregex candidate names (if this name is a proto)
    bool isWs = false;             // built-in <ws>
    bool hasAct = false;           // the actions class acts on it (hooks.hasAction, asked once): an inlined or built-in call fires it
    bool isMethod = false;         // not a rule/proto, but the grammar has an ordinary method by this name
    bool viaHow = false;           // a rule of a grammar whose HOW overrides find_method (GrammarHooks::viaHow)
    bool scoped = false;           // body declares `:my` — its dynamic vars are per-invocation
                                   // (save/restore interpreter scope around the call)
    bool dynDep = false;           // body declares `:my` or reads a dynamic var ($*/@*/%*): its match
                                   // can depend on caller state not in the packrat key, so don't memoise
    std::string builtinClass;      // unknown name: built-in char-class flags ("d","a",…), else empty
    // proto dispatch, RAKUPP_LTM=1: the union NFA over the candidates'
    // declarative prefixes, built once per (matcher, proto) — the matcher is
    // per-parse, so there is no cross-parse staleness to manage
    mutable std::shared_ptr<LtmNfa> protoNfa;
    mutable bool protoNfaTried = false; // a failed build is not retried per position
};

// A compiled Raku regex supporting a pragmatic core of the language:
//   literals, '.' , quoted '...', \d \w \s (+negated), \n \t \r escapes,
//   <[...]> / <-[...]> char classes with a..z ranges, named classes
//   (<digit> <alpha> <alnum> <space> <upper> <lower> <xdigit> <ws> <print>),
//   groups [ ] (non-capturing) and ( ) (capturing), alternation | and ||,
//   quantifiers * + ? and ** N / ** N..M (greedy, or frugal with trailing ?),
//   anchors ^ $ (and ^^ $$ treated the same), insignificant whitespace,
//   and the :i (ignorecase) / :s (sigspace) adverbs.
class Regex {
public:
    explicit Regex(const std::string& pattern, const std::string& flags = "");
    // A pattern a `<{ … }>` block answered: kept for the interpreter's life
    // and called from any grammar whose block answers the same text. What an
    // alternation of it ranks by is that grammar's rules, so its automaton is
    // the calling matcher's (GrammarMatcher::guestNfa_), not the node's.
    bool guest_ = false;
    bool ok() const { return ok_; }
    const std::string& obsolete() const { return obsolete_; } // non-empty: retired P5 metachar
    const std::string& badEscape() const { return badEscape_; } // non-empty: unknown backslash sequence
    // non-empty: a symbol the pattern matches as itself, unquoted (noteUnquoted), and whether more follows it
    const std::string& unquoted() const { return unquoted_; }
    bool unquotedFollowed() const { return unquotedFollowed_; }
    // Find the first match whose start is >= startPos (unanchored search).
    bool search(const std::string& subject, long startPos, RxMatch& out) const;
    bool search(const std::string& subject, long startPos, RxMatch& out, const SubResolver& r,
                const std::set<std::string>* lexNames = nullptr,
                const GrammarHooks* hooks = nullptr) const;
    // The same search for a caller that wants the span alone, in a pattern
    // that standsAlone() (RegexPlan.cpp).
    bool searchSpan(const std::string& subject, long startPos, long& from, long& to) const;
    // Does a match depend on nothing but the pattern and the subject: no code,
    // no variable, no rule but the built-in ones? `rules`: it calls one of
    // those, which a `my token` of the same name would replace. With `code`,
    // blocks and assertions of its own are no objection, and it says whether there are any.
    bool standsAlone(bool& rules, bool* code = nullptr) const {
        rules = false; if (code) *code = false;
        return root_ && aloneNode(root_.get(), rules, code);
    }
    // Can a Match of it hold anything besides its span?
    bool captures() const { return ncaps_ > 0 || listNames_ || hashNames_ || subtreeCaptures(root_.get()); }
    // Match anchored exactly at `pos` (used for grammar subrule calls).
    bool matchAt(const std::string& subject, long pos, RxMatch& out, const SubResolver& r,
                 const std::set<std::string>* lexNames = nullptr,
                 const GrammarHooks* hooks = nullptr) const;
    // `:exhaustive` — every match at every start position and every length.
    std::vector<RxMatch> searchExhaustive(const std::string& subject, const SubResolver& r,
                 const std::set<std::string>* lexNames = nullptr,
                 const GrammarHooks* hooks = nullptr) const;
    // Optional interpreter callbacks for standalone (non-grammar) matches — lets a
    // plain `/ … { make 1 } … /` execute its code blocks. Null = lenient no-op.
    // A SHARED (cached) Regex must get its hooks through the per-call parameter
    // above instead: this member is per-object state, and the interpreter's
    // pattern cache hands one object to nested and repeated matches whose hook
    // frames are on different stacks.
    const GrammarHooks* runHooks = nullptr;

private:
    friend class LtmNfa; // the declarative-prefix ranking NFA reads Node directly
    friend struct GrammarFast; // …and so does the compiled grammar matcher (GrammarFast.inc)
    enum class K { Lit, Any, Class, Seq, Alt, Conj, Rep, Group, AnchorStart, AnchorEnd, WBLeft, WBRight, Nop, Subrule, Look, Code, VarMatch, CapStart, CapEnd, CondRef };
    struct Node {
        K k;
        std::string lit;                 // Lit
        std::vector<std::unique_ptr<Node>> kids;
        // Class
        std::vector<std::pair<unsigned char, unsigned char>> ranges;
        std::vector<std::pair<uint32_t, uint32_t>> cpRanges; // codepoint ranges (>0xFF chars, named/hex escapes in classes)
        std::vector<std::string> clusterMembers; // NFG class members that are multi-codepoint graphemes (\c[A, COMBINING…])
        std::string classFlags;          // subset of "dws" (positive), uppercase = negated
        std::string negClassFlags;       // `-rule` difference members: char must NOT match these
        std::string uprop;               // Unicode property for <:Nd>/<:L>/… (Class node, codepoint-aware)
        bool negate = false;
        signed char crlfIn = -1;         // Class: is the CR LF grapheme a member (before negate)? -1 = by its flags
        // `<~~>` — recurse into the pattern this node was WRITTEN in. Null means
        // the whole regex being matched; a sub-pattern spliced in from a Regex
        // value points at its own root, so `my $re = rx/ '(' <~~>* ')' /` recurses
        // into `$re` and not into whatever host interpolated it.
        const Node* recTarget = nullptr;
        bool icase = false;              // case-insensitive at THIS node (scoped inline :i)
        bool imark = false;              // Lit: :ignoremark — compare base codepoints, consume the whole grapheme
        bool multiline = false;          // AnchorStart/AnchorEnd: `^^`/`$$` (line) vs `^`/`$` (string)
        bool absEnd = false;             // AnchorEnd: P5 `\z` — absolute end, not before a final newline
        bool p5Line = false;             // AnchorStart, P5 (?m) `^`: after a \n but NOT at the very end
        mutable uint32_t byteset[8];     // per-byte match result (incl. icase+negate), built on first use
        mutable std::atomic<bool> bytesetReady{false}; // release-published after the
                                          // byteset words are filled; readers acquire-load (the flag
                                          // gates a 32-byte array, so relaxed would not be enough)
        // Rep
        long min = 0, max = -1;          // max = -1 => unbounded
        bool greedy = true;
        bool possessive = false;         // `a*:` — grab greedily and never give any back
        bool forceBack = false;          // `a*!` — backtracks even under :ratchet
        // Rep: does the atom (or its separator) capture? -1 = not asked yet. A
        // possessive repetition KEEPS its grabs' captures (it never backtracks
        // into them), so when the continuation then fails it has to put the
        // capture state back itself — and only a capturing atom needs to pay.
        mutable std::atomic<signed char> repCaptures{-1};
        std::unique_ptr<Node> sep;       // `X+ % Y` / `X+ %% Y` separator (null if none)
        bool sepTrail = false;           // `%%`: an optional TRAILING separator may follow the last item
        std::string repCode;             // `** { … }` — evaluate this at match time for (min,max)
        // Code / VarMatch: `lit` holds the code / variable expression; `runOnly` = `:my`/`{…}` (execute, always pass)
        bool runOnly = false;
        bool ltmStop = false; // a bare `{…}` code block — ends the LTM declarative prefix (`:my`/assertions do not)
        // Alt
        bool firstMatch = false;         // `||` (sequential first-match) vs `|` (LTM, longest wins)
        bool classCombo = false;         // SYNTHESIZED first-match Alt for a composed char class
                                         // (`<+a +b>` / `<-a +b>`): semantically a one-char UNION,
                                         // so the LTM prefix model must union it, not take kid 0
        // Group
        int capIndex = -1;               // -1 => non-capturing
        // Which `$n` this group is INSIDE ITS OWN SCOPE. Capture numbering
        // restarts at 0 in every capture, so the `(b)` of `( (a) (b) )` is the
        // outer capture's `$1` and has no top-level number at all; `capIndex`
        // stays the flat slot the matcher indexes `st.caps` by. -1 = never
        // presented positionally (a group whose slot a NAME took).
        int capLocal = -1;
        // The direct positional children of this group's scope, as flat slots in
        // local order — what `ParseNode::caps` is filled from when the group closes.
        std::vector<int> scopeCaps;
        // The child-map key an UNNAMED capture records itself under (empty = it
        // captures nothing itself and needs no record). See isPositionalKey.
        std::string scopeKey;
        std::string capName;
        bool listCap = false;            // capture is under a repetition quantifier (*/+/**) → $n is a list
        // `$<a>=( … )`: the parens are a CAPTURE, and a capture is its own
        // capture scope — names matched inside belong to `$<a>`, not to the
        // enclosing match. `$<a>=[ … ]` only groups, so its contents stay where
        // they were written. Decided at parse time; only these groups pay for
        // the bookkeeping.
        bool nestNames = false;
        // Subrule
        std::string ruleName;
        std::string ruleArgs;            // raw args of a parameterised call <name($x, '')>
        std::string ruleAlias;           // capture key for <alias=rule> (else = ruleName)
        std::vector<std::string> aliasMore; // <a=b=rule>: the further names (`b`), the same Match under each
        bool aliasDotted = false;        // <alias=.rule> — the alias captures, the rule name does NOT
        bool ruleCapture = true;         // <name> captures as $<name>; <.name> does not
        bool noBack = false;             // written under :ratchet — the call commits to its first match
        // `<$var>` / `<alias=$var>`: the interpolated value, compiled with its own
        // front-end and CALLED here rather than pasted in. Owned by the host regex
        // (inlineSubs_), so the pointer lives exactly as long as this node does.
        const Regex* inlineRx = nullptr;
        // `<{ code }>`: the block whose RESULT is the pattern, decided at match
        // time (GrammarHooks::dynRule) — so there is no callee to own here.
        std::string dynCode;
        mutable const GrammarRuleMeta* metaCache = nullptr; // per-node name resolution (grammar path)
        mutable uint64_t metaOwner = 0;                     // …and the GrammarMatcher::serial it was resolved in
        // Look: zero-width assertion — kids[0] is the inner pattern; `negate` = <!…>,
        // `behind` = lookbehind (<?after…>) vs lookahead (<?before…>/<?…>).
        bool behind = false;
        // lookbehind scan window = the inner pattern's possible match width, computed
        // once — bounds the start-position scan to O(width) instead of O(pos).
        // lookChars: the most CHARACTERS it spans (-1 = unbounded), which still
        // bounds the window when the byte width does not (see RxWidth)
        mutable long lookMin = 0, lookMax = -1, lookChars = -1;
        mutable bool lookWidthReady = false;
        // Alt: the declarative-prefix ranking NFA, built once on first use.
        // Cached ON the node (the byteset precedent) — a process compiles
        // many regexes, and a map keyed by Node* was poisoned when freed
        // node addresses were recycled (found by the phase-1 harness on
        // S05-mass/rx.t: stale NFAs produced empty or nonsense ranks).
        mutable std::unique_ptr<LtmNfa> ltmNfa;
    };
    using NodePtr = std::unique_ptr<Node>;

    std::string pat_;
    size_t pos_ = 0;
    int ncaps_ = 0;
    // Capture numbering is per SCOPE, and every capture opens one: `$0` inside
    // `( … )` is that capture's own first child, not the pattern's. These track
    // the scope being parsed — how many captures it has taken so far, and their
    // flat slots in order — and are saved/restored around each capturing group.
    int scopeLocal_ = 0;
    std::vector<int> scopeCaps_;
    std::vector<int> topCaps_;           // the OUTERMOST scope's slots, in `$0 $1 …` order
    bool capsFlat_ = true;               // topCaps_ is 0,1,2,… — no capture nests in another
    std::set<int> listCaps_;             // positional capture indices under a repetition quantifier
    mutable std::shared_ptr<const std::set<int>> listCapsFrozen_; // lazily frozen copy for ParseNode sharing
    std::shared_ptr<std::set<std::string>> listNames_; // subrule capture keys under a repetition quantifier
    std::shared_ptr<std::set<std::string>> hashNames_; // `%<name>=…` hash-valued capture keys
    static bool subtreeCaptures(const Node* n); // does anything under here capture?
    static bool subtreeMakes(const Node* n);    // …or run a block that may `make`?
    bool singleEnd(const Node* n) const;  // can a match of it from one position end in one place only?
    void collectListNames(const Node* n); // walk a quantified atom, gathering capturing subrule keys
    void markRepeatedNames();             // …and the names a single path can reach twice
    void countCaptureNames(const Node* n, std::map<std::string, int>& out);
    static bool aliasAlsoRuleName(const Node* n); // `<alias=rule>` records under the rule name too
    // SEARCH PREFILTERS, computed once when the pattern is compiled. An
    // unanchored search tries every start position, and each attempt builds a
    // match state and walks the tree; most positions of a long subject cannot
    // begin a match at all. Two facts about the pattern rule them out first:
    //   - the bytes a match can START with: a position whose byte is not one
    //     of them would fail on its first comparison, so it is not attempted;
    //   - a literal EVERY match contains: if the subject has none from the
    //     start position on, nothing can match and no attempt is made.
    // Both are conservative (anything not understood means "any byte" / "no
    // literal"), and the second is only used when no attempt could have a
    // side effect (`{…}` code, subrules, interpolation): skipping an attempt
    // that would fail before running anything is unobservable, skipping one
    // that runs code on the way to failing is not.
    struct FirstInfo { uint32_t set[8] = {0}; bool any = false; bool nullable = false; };
    void firstOf(const Node* n, FirstInfo& out) const;
    static bool hasEffects(const Node* n);
    static bool aloneNode(const Node* n, bool& rules, bool* code);
    // Literals one of which every match contains (empty = none known). A
    // single entry is a literal every match has; an alternation of literal
    // branches gives one per branch.
    static std::vector<std::string> requiredLits(const Node* n);
    bool reqLitAbsent(const std::string& subject, long from) const;
    void buildPrefilter();
    bool pfFirstOn_ = false;             // pfFirst_ is a usable start-byte filter
    uint32_t pfFirst_[8] = {0};          // the bytes a match can start with
    int pfSingle_ = -1;                  // …when that is one ASCII byte: memchr finds the candidates
    std::vector<std::string> pfReqLits_; // one of these is in every match (empty = none known)
    bool pfStart(unsigned char c) const { return (pfFirst_[c >> 5] >> (c & 31)) & 1; }
    bool ok_ = true;
    std::string obsolete_;               // retired metachar seen (e.g. "\\A"), for X::Obsolete
    std::string badEscape_;              // unknown backslash sequence seen (e.g. "\\y")
    std::string unquoted_;               // the first unquoted symbol read as a literal (noteUnquoted)
    bool unquotedFollowed_ = false;
    bool icase_ = false;
    bool curIcase_ = false; // parse-time adverb state: :i/:!i scoped to the enclosing group
    bool curImark_ = false; // parse-time adverb state: :m/:ignoremark scoped to the enclosing group
    bool curRatchet_ = false; // parse-time adverb state: :r/:ratchet scoped to the enclosing group
    bool sigspace_ = false;
    bool ratchet_ = false; // `token`/`rule`: quantifiers are possessive, matches commit (no backtracking)
    int assertDepth_ = 0; // >0 while parsing an assertion inner (so parseSeq stops at `>`)
    NodePtr root_;
    // Sub-patterns this regex CALLS rather than contains (`<$var>` assertions).
    // Kept whole — the call site needs the callee's capture count and list-capture
    // sets, not just its tree — and owned here so a node's `inlineRx` never dangles.
    std::vector<std::unique_ptr<Regex>> inlineSubs_;

    // :P5/:Perl5 — the pattern is Perl 5 syntax. A second FRONT-END over the same
    // Node AST; the matcher is untouched. Parse-time state mirrors the Raku
    // parser's scoped-adverb vars: (?i)/(?m)/(?s)/(?x) apply to the end of the
    // enclosing group.
    bool p5_ = false;
    bool p5Multi_ = false;   // (?m): ^/$ anchor at line boundaries
    bool p5DotAll_ = false;  // (?s): `.` also matches \n
    bool p5Ext_ = false;     // (?x): whitespace and #-comments are insignificant
    int p5Depth_ = 0;        // group nesting (an unmatched `)` is a syntax error)
    struct P5BadPattern {};  // thrown on P5 syntax errors → ok_ = false
    NodePtr p5Alt();
    NodePtr p5Seq();
    NodePtr p5Quant(NodePtr atom);
    NodePtr p5Atom();
    NodePtr p5Group();
    NodePtr p5Escape();
    NodePtr p5Class();
    void p5SkipX();          // (?x) mode: skip whitespace + # comments
    uint32_t p5Codepoint();  // decode ONE UTF-8 codepoint at pos_, advance

    // parser
    NodePtr parseAlt();
    NodePtr parseConj();
    NodePtr parseSeq();
    NodePtr parseQuant();
    NodePtr parseAtom();
    void noteUnquoted(const std::string& ch);
    static NodePtr wsWrap(NodePtr inner); // sigspace: Seq(inner, <.ws>)
    void parseClassBodyMember(Node* node);
    void skipWs();
    void skipRegexComment(); // pos_ on a `#`: to the end of the line, or an embedded #`(…) to its closer
    std::string takeCodeBlock(); // pos_ on a `{`: the code inside (codeBlockEnd), pos_ left past its `}`
    char peek(size_t o = 0) const { return pos_ + o < pat_.size() ? pat_[pos_ + o] : '\0'; }
    bool eof() const { return pos_ >= pat_.size(); }

public:
    // matcher state — captures for the rule currently being matched
    struct MState {
        const std::string& s;
        std::vector<std::pair<long, long>> caps;
        GrammarHooks::NamedMap named;
        ChildMap children;                                 // named subrule sub-trees (grammar path)
        const SubResolver* resolver = nullptr;             // plain-regex subrule path (atomic)
        class GrammarMatcher* grammar = nullptr;           // grammar path (backtrackable)
        const std::set<std::string>* lexNames = nullptr;   // lexical `my regex NAME` overrides — shadow built-in subrules
        std::map<int, std::vector<std::pair<long, long>>> capReps; // list-valued positional capture occurrences
        long startPos = 0;                                 // where this frame's match began (for $/ in code assertions)
        long capFrom = -1;                                 // `<(` capture-start position (overall match .from), -1 = none
        long capTo = -1;                                   // `)>` capture-end position (overall match .to), -1 = none
        const GrammarHooks* hooks = nullptr;               // interpreter callbacks (null = lenient/no runtime eval)
        const std::string* curSym = nullptr;               // proto candidate's sym value, so `<sym>` matches it
        const Regex* rx = nullptr;                         // whose body calls a subrule with arguments (its list captures)
        long firstCode = -1;                               // string pos at the first bare `{…}` block (ends the LTM declarative prefix)
        // Depth of the Alt RANKING probe. Ranking must not execute user code —
        // the probe measures how far each branch reaches, and a bare `{…}` is
        // zero-width and always passes, so running it changes no measurement and
        // fires its side effects a second time (`| 'print' <v> { say … }` said
        // everything twice). Assertions still run: they DECIDE the branch.
        int probing = 0;
        // …and the same, inherited by every RULE FRAME the probe descends into.
        // `probing` itself is deliberately per frame — a called rule's blocks and
        // `:my` still run under a probe (its assertions may read them) — but a
        // grammar METHOD is user code that Rakudo's ranking never reaches, so it
        // passes zero-width anywhere under a probe. (`[ <a> | <b> ]` with a
        // `<.panic>` at the end of `a` must rank, then commit to `b`.)
        int probeAbove = 0;
        long litPrefix = -1;                               // end pos of the leading literal-atom run from startPos (-1 = not started)
        // Backtracking step budget (guards catastrophic patterns): 8M, and 16
        // a byte of subject, so a long subject is not cut off for its length
        // (#250). 64-bit even where `long` is not: 16 a byte overflowed 32
        // bits at 134 MB, and every match on such a subject failed at once.
        int64_t steps = 0;
        int64_t stepLimit = 8000000 + 16 * (int64_t)s.size();
        // The last `make` of THIS frame's code. Every regex called has its own, and
        // so has a `( … )`: `$<r>.made` is what `r` made, and `$/.made` is not.
        std::shared_ptr<const void> made;
        const void* aliasMoreDone = nullptr;               // the <a=b=rule> node whose extra names are being filed
        // Bare `{…}` blocks QUEUED rather than run where they appear: the matcher
        // is CPS + backtracking, so a block sitting on a branch that is later
        // abandoned would otherwise fire its side effects anyway — and fire them
        // again on every retry. Queued here, unwound when a branch fails, and run
        // in order only once the overall match is accepted. Off by default: the
        // GRAMMAR path wants its blocks eager (a later `<?{…}>` can read what one
        // set), so only the plain-regex entry points turn it on and drain it.
    };
    // Thrown when a match exceeds the step budget — a pathological pattern
    // (nested-quantifier backtracking) would otherwise hang or overflow the C++
    // stack. Caught at the match entry points and reported as a no-match/error.
    struct StepLimitExceeded {};
    // Thrown by the parser on a retired Perl 5 metachar (\A \z \G \p \Q \1 …);
    // the ctor records it so callers can raise X::Obsolete instead of no-match.
    struct ObsoleteEscape { std::string seq; };
    struct BadEscape { std::string seq; };      // an unknown `\x` letter escape — a compile error, not the letter
    bool matchNode(const Node* n, MState& st, long pos, const FnRef& k) const;
    bool searchIn(MState& st, long startPos, long& from, long& to) const;   // the loop both searches run
    // A repetition's run, out of matchNode's recursion: a greedy run of one
    // atom, and any run past its 256th iteration (see Regex.cpp).
    bool repAtomGreedy(const Node* n, long mn, long mx, long count, long p, MState& st, const FnRef& k) const;
    bool repDeep(const Node* n, long mn, long mx, long count, long p, MState& st, const FnRef& k) const;
    // How wide a match of the pattern can be: `lo`/`hi` in BYTES, and `chars`, the
    // most characters (graphemes) it spans; -1 = unbounded/unknown. A lookbehind
    // needs `chars` because a one-character rule (`<.alnum>`) is 1..n bytes: with
    // only the byte bound its window reached back to the start of the input on
    // every call, which made YAMLish's `<!after <.alnum>>` quadratic.
    struct RxWidth { long lo, hi, chars; };
    RxWidth nodeWidth(const Node* n, MState& st) const;
    const Node* root() const { return root_.get(); }
    int ncaps() const { return ncaps_; }
    // The common case: no capture nests inside another, so the flat slots ARE
    // `$0 $1 …` and nothing below needs re-reading.
    bool capsFlat() const { return capsFlat_; }
    // Re-read a finished frame's flat capture slots as this pattern's own
    // `$0 $1 …`: the slots the outermost scope owns, in its order, with the
    // list-capture bookkeeping renumbered to match. A capture nested inside
    // another is left out — the capture that owns it presents it.
    void localizeCaps(std::vector<std::pair<long, long>>& caps,
                      std::set<int>& listCaps,
                      std::map<int, std::vector<std::pair<long, long>>>& capReps) const;
    // Subrule capture keys under a repetition quantifier (null = none) — shared
    // into ParseNode/RxMatch so Match building can honour Rakudo's list arity.
    static RxCursor cursorOf(const Regex* rx, const MState& st, long pos);   // `st`'s match so far, for RxCursorHold
    std::shared_ptr<const std::set<std::string>> listNamesPtr() const { return listNames_; }
    // the rule's list-valued positional capture indices, frozen on first request
    std::shared_ptr<const std::set<int>> listCapsPtr() const {
        if (!listCapsFrozen_ && !listCaps_.empty())
            listCapsFrozen_ = std::make_shared<const std::set<int>>(listCaps_);
        return listCapsFrozen_;
    }
    // ---- spliced sub-pattern ----
    // A regex VALUE interpolated into another regex (`s/^($token)…/`) cannot be
    // pasted in as text when the two are in different flavours: `rx:P5/[a-z]/`
    // read as Raku is a GROUP over `a`, `-`, `z`. So the splice carries its own
    // syntax with it, as an opaque marker the interpolation passes copy through
    // whole and the parser compiles with the right front-end:
    //     \x01 KIND LENGTH \x01 SOURCE          KIND = 'P' (Perl 5) | 'R' (Raku)
    // The length is what makes it opaque: the source may contain ANY character,
    // including the `]` and `$` that a delimiter-scanning marker would trip on.
    static std::string spliceOf(const std::string& src, bool p5) {
        return std::string("\x01") + (p5 ? 'P' : 'R') + std::to_string(src.size()) + "\x01" + src;
    }
    // The ASSERTION spelling of the same thing — `<$var>` and `<alias=$var>`. There
    // the value is not pasted into the host at all: Rakudo reads the angles as a
    // CALL, so the sub-pattern matches in its own capture frame and its groups fill
    // the sub-match's `$0`, never the host's. KIND 'S' carries the capture key the
    // call records under ("" = <$var>, which captures nothing):
    //     \x01 S LENGTH \x01 FLAVOUR NAME \x1f SOURCE   FLAVOUR = 'P' | 'R'
    static std::string subSpliceOf(const std::string& capName, const std::string& src, bool p5) {
        std::string payload = std::string(1, p5 ? 'P' : 'R') + capName + "\x1f" + src;
        return std::string("\x01S") + std::to_string(payload.size()) + "\x01" + payload;
    }
    // Index just past the `}` that closes the `{` at `i` in a pattern — the CODE
    // of a block, `<?{ }>`, `<{ }>`, `** { }`, or a `{ }` in a quoted atom — or 0
    // when it never closes. The code is Raku: a brace in a string (`'}'`), in a
    // `#` comment or in a nested regex's character class (`<["}]>`) is not the
    // block's. Every scanner that has to step over such a block asks this.
    static size_t codeBlockEnd(const std::string& p, size_t i);
    // Where the NAME of the variable at `i` (its sigil) begins in a pattern: past
    // the twigil of `$*x`, `@*x`, `$.x`, `@.x`. 0 when no variable is named there
    // (`$` the anchor, `@` an unquoted character). Every reader of a pattern asks
    // here, so a variable one of them knows is one the others do.
    static size_t varNameStart(const std::string& s, size_t i);
    // The end of the declaration (`:my …;`, `:temp …;`, `:let …;`) at `i`: code that
    // ends at its `;`, or at a `}` that ends the line. 0 when it never terminates.
    static size_t declEnd(const std::string& p, size_t i);
    // Total byte length of the marker starting at `i`, or 0 if there is none.
    static size_t spliceSpan(const std::string& s, size_t i) {
        if (i >= s.size() || s[i] != '\x01' || i + 2 >= s.size()) return 0;
        if (s[i + 1] != 'P' && s[i + 1] != 'R' && s[i + 1] != 'S') return 0;
        size_t j = i + 2, n = 0;
        while (j < s.size() && s[j] >= '0' && s[j] <= '9') n = n * 10 + (size_t)(s[j++] - '0');
        if (j == i + 2 || j >= s.size() || s[j] != '\x01') return 0;
        return (j + 1 + n <= s.size()) ? j + 1 + n - i : 0;
    }
    // Fast path for a rule whose whole body is a single character matcher (e.g.
    // `token space { <[\ \t]> }`): returns true if this regex is exactly that.
    bool rootIsSingleChar() const;
    bool rootIsSingleLiteral() const; // …and it is a literal char (LTM tiebreak)
    // The pattern tree as a JavaScript object literal, for the --target=js backend
    // (src/codegen/Js.cpp): the runtime's matcher interprets it. Code / VarMatch /
    // CondRef nodes carry Raku text the emitter has to compile; `embed` turns
    // (kind, text) into the JS expression to splice in ("code", "var", "range").
    std::string toJsTree(const std::function<std::string(const std::string&, const std::string&)>& embed) const;
    NodePtr parseSplice(); // compile a \x01-marked sub-pattern with its own front-end
    NodePtr parseSubSplice(); // …and the KIND 'S' form, which is CALLED, not pasted
    // Match an inline sub-pattern as a subrule: fresh capture frame, recorded
    // under `n->ruleName` when the assertion is aliased. `re` is the callee —
    // the node's own `inlineRx` for `<$var>`, or whatever a `<{ code }>` block
    // answered at match time.
    bool matchInlineSub(const Node* n, const Regex* re, MState& st, long pos, const FnRef& k,
                        const std::string* capKeyOverride = nullptr, const std::string* alsoName = nullptr) const;
    // If rootIsSingleChar(), test it at `pos`: returns pos+1 on match, -1 on no match.
    long trySingleChar(const std::string& s, long pos) const;
private:
    bool classMatch(const Node* n, char c) const;
};

// Backtrackable grammar engine: matches a table of named rules with the
// continuation threaded THROUGH subrule calls, so `<a> <b>` can backtrack into
// <a> when <b> fails. Supports parameterised rules `<r($x)>`, per-rule capture
// frames, and records a ParseNode tree the interpreter turns into Match values.
struct GrammarRule {
    std::string pattern, kind; std::vector<std::string> params;
    // `multi rule expr(0)` — candidates constrained to LITERAL argument
    // values, in declaration order. A call evaluates its arguments once and
    // takes the first candidate whose literals all match; none matching
    // falls through to this rule's own body (the generic `multi rule
    // expr($p)`), or fails outright when `litOnly` says there is no generic.
    struct Lit { std::vector<std::string> args; std::string pattern, kind; };
    std::vector<Lit> lits;
    bool litOnly = false;
    // Where the rule was written, as an index the interpreter hands out
    // (0 = the parse's own scope): a token composed in from a role runs its
    // code in the role's scope. See currentHome().
    int home = 0;
};

// What a grammar's rules come to, through its parents and roles: everything a
// parse reads about the grammar that is the same for every parse. It is built
// once and shared, by parses on other threads too, so nothing in it may change
// after grammarTableFor hands it out; whatever a parse finds out or keeps is
// the GrammarMatcher's, which lives for one parse.
struct Env;
struct GrammarTable {
    std::map<std::string, GrammarRule> rules;
    std::map<std::string, std::vector<std::string>> protos; // proto name -> candidate rule names (`x:<sym>`)
    // Each rule's HOME, the scope it was written in (GrammarRule::home indexes
    // these; 0 = none). Held, so that an address in `key` cannot come to mean
    // another scope.
    std::vector<std::shared_ptr<Env>> homes{nullptr};
    // the rules as one text, which a compiled image is kept under (adoptImage);
    // null when the compiled matcher is off
    std::shared_ptr<const std::string> print;
    // What it was built from (GrammarTable.cpp, tableKey).
    std::vector<uint64_t> key;
};

class GrammarMatcher {
public:
    using Rule = GrammarRule;
    explicit GrammarMatcher(std::shared_ptr<const GrammarTable> t)
        : table(std::move(t)), rules(table->rules), protos(table->protos) {}
    const std::shared_ptr<const GrammarTable> table;
    const std::map<std::string, Rule>& rules;
    const std::map<std::string, std::vector<std::string>>& protos;
    GrammarHooks hooks; // interpreter callbacks for match-time evaluation (set by grammarParse)

    // Parse `input` from rule `top`. On success fills `out` (the tree) and returns
    // the end offset in `endOut`; requires a full match unless `subparse`.
    bool parse(const std::string& input, const std::string& top, bool subparse, ParseNode& out, long& endOut,
               long startPos = 0); // startPos: match from this byte offset (a slang seam runs a token mid-source)

    // The same parse by the compiled matcher (GrammarFast.inc), for a grammar
    // that runs no code while it matches. True: `out` and `endOut` are what
    // parse() would have given, and `fireLog` holds the nodes whose actions
    // parse() would have fired, in that order, for the caller to hand to
    // hooks.onRule. False: it declined (or the text does not match) and has
    // done nothing; call parse().
    bool fastParse(const std::string& input, const std::string& top, bool subparse, ParseNode& out,
                   long& endOut, long startPos, std::vector<ParseNode>& fireLog);

    // With the compiled matcher on: take back what an earlier matcher for the same
    // grammar text compiled (adoptImage, before the parse, once the hooks are
    // set), and hand it on afterwards (stashImage, which leaves
    // this matcher fit only for destruction). See GrammarFast.inc.
    bool adoptImage();
    void stashImage();
    std::shared_ptr<void> fastState_;   // the compiled matcher's lowered rules

    // Called by Regex::matchNode for a `<name(args)>` subrule; threads `k` through
    // the callee. `capKey` (empty for <.name>) is the parent-frame capture key.
    bool matchSub(const std::string& name, const std::string& args, const std::string& capKey,
                  Regex::MState& st, long pos, const FnRef& k);
    // Same, with the name already resolved (call sites cache the meta on the AST node).
    bool matchSubMeta(const GrammarRuleMeta& meta, const std::string& name, const std::string& args,
                      const std::string& capKey, Regex::MState& st, long pos, const FnRef& k,
                      bool alsoBareName = false);
    // Same, for a call written under :ratchet (every call in a `token` or
    // `rule`): it commits to the callee's FIRST completion, so a `regex` or
    // a proto is not backtracked into when what follows the call fails.
    bool matchSubCommitted(const GrammarRuleMeta& meta, const std::string& name, const std::string& args,
                           const std::string& capKey, Regex::MState& st, long pos, const FnRef& k,
                           bool alsoBareName = false);

    // The parameter bindings of the rule currently being matched (for code-block access).
    const std::map<std::string, std::string>& currentParams() const;
    // …and the home (Rule::home) of that rule: kept in step with the param
    // frames, so a caller's continuation sees the caller's.
    int currentHome() const { return homes_.empty() ? 0 : homes_.back(); }
    // The frame of the rule whose code is about to run: `start` is where that
    // rule was called, and `st` (or `fast`, under the compiled matcher) is what
    // its `self.rule` matches through. Every site that calls a code hook sets
    // it first. The hook reads it on entry and puts it back when it leaves, for
    // the code may match rules of its own; it means nothing at any other time.
    struct CodeFrame { Regex::MState* st = nullptr; struct GrammarFast* fast = nullptr; long start = 0; };
    CodeFrame codeFrame;

    // Packrat memo of a ratchet (token/rule) subrule's deterministic match at a given
    // (rule, params, pos): tokens don't backtrack, so their first complete match is THE
    // match — caching it collapses the exponential re-descent of recursive LTM probing.
    struct MemoEntry {
        bool matched = false;
        long end = 0;
        long declEnd = 0; // string pos where the LTM declarative prefix ends (first bare code block, else end)
        long litPrefix = 0; // length of the leading literal-atom run (LTM specificity tie-break)
        long capFrom = -1, capTo = -1; // the rule body's `<( … )>` span (-1 = none): the
                                       // CAPTURE is trimmed to it, while matching continues at `end`
        std::vector<std::pair<long, long>> caps;
        GrammarHooks::NamedMap named;
        std::shared_ptr<const ChildMap> kids; // frozen once; replays share, never copy
        std::shared_ptr<const std::set<std::string>> listNames; // the rule's quantified capture keys
        std::shared_ptr<const std::set<int>> listCaps; // list-valued positional capture indices
        std::shared_ptr<const std::map<int, std::vector<std::pair<long, long>>>> capReps; // their per-iteration spans
        std::shared_ptr<const void> made; // what the rule's own code `make`d
        bool fired = false; // its action has run (a completion inside a probe has not; a later replay fires it)
    };
    // Completions inside a legacy proto RANKING pass (no NFA for the proto)
    // fire no action: that pass only measures, and the winner is matched again.
    int noFire_ = 0;
    // How many `:my` subrules are currently on the stack. Zero — the answer for
    // every grammar that declares no dynamics, and for most nodes of one that
    // does — means there is nothing for captureDyn to find, so the node skips
    // the hook call and the scope scan entirely. A `:my` in TOP does not count
    // and does not need to: TOP is not entered through the subrule path, so its
    // scope is never rolled back and is still live when the actions replay.
    int dynScopeDepth_ = 0;
    // An Alt RANKING probe does not run user code, so a method call (`<.ws>`
    // in a grammar that defines `method ws`) is skipped there. Each skip is
    // counted, with the furthest position one was reached at: a branch that
    // got as far as user code is a candidate even when the zero-width stand-in
    // made the rest of it fail (its declarative prefix ends at the method), and
    // a rule whose body saw a skip is not memoised (its probe result is not
    // its real match).
    long probeMethodHits_ = 0;
    long probeMethodPos_ = -1;
    // A rule the metaclass's answer is running right now (`$meth($cursor)` in a
    // find_method wrapper reaches the cursor's callRule): its NEXT entry runs
    // the body instead of asking the HOW again. One-shot — the rule's own
    // subrules still go through the HOW.
    std::string directOnce_;
    long candDeclEnd_ = -1; // set by matchSubMeta after a candidate match: its declarative-prefix end (for proto LTM)
    long candLitPrefix_ = 0; // set alongside candDeclEnd_: leading-literal length (LTM specificity)
    void clearMemo() { reapMemo(); }
    // Destroying the packrat memo walks every frozen subtree — measured at
    // ~28% of a capturing grammar parse, all in destructor recursion and
    // page-return madvise, none of it needed before the parse result can be
    // used: the trees are refcounted and self-contained (the winning parse
    // holds its own refs, and shared_ptr counts are atomic). reapMemo hands
    // a large memo to a detached reaper thread so the frees happen off the
    // parse's critical path; small memos (or a saturated reaper) destroy
    // inline, which is exactly the old behavior.
    ~GrammarMatcher() { reapMemo(); }

    // G1 highwater (GRAMMAR-PLAN): the furthest input position where a named
    // rule FRESHLY failed during this parse, and which rule — rule-grained
    // parse diagnostics. Strict `>`: at one position the FIRST failure wins,
    // and recursive descent fails innermost-first, so that is the deepest,
    // most specific expectation (<key>, not the <entry> wrapping it). Reset
    // by parse(); read by the interpreter when the whole parse fails. Byte
    // offsets, as all matcher positions are.
    long hwPos = -1;
    std::string hwRule;
    void noteFail(long pos, const std::string& rule) {
        if (pos > hwPos) { hwPos = pos; hwRule = rule; }
    }

    using NameMeta = GrammarRuleMeta;
    // This matcher among all there have been: what a node's cached NameMeta is
    // checked against (nodeMeta, Regex.cpp). An address would not do — the
    // next parse's matcher is a local at the same one.
    const uint64_t serial = nextSerial();
    std::unordered_map<const void*, std::shared_ptr<LtmNfa>> guestNfa_;
    static uint64_t nextSerial() { static std::atomic<uint64_t> n{0}; return ++n; }
    const NameMeta& nameMeta(const std::string& name);      // cached per-name metadata (see GrammarRuleMeta)
    // The LTM expansion route for this grammar's rules (see LtmExpand::grammar):
    // 0 refuse, 1 = regexOut is the rule's compiled no-arg body, 2 = <ws>,
    // 3 = a single-char builtin class in flagOut, 5 = a proto (LtmExpand::proto),
    // 6 = a call that ends the prefix where it stands (a multi rule's).
    int ltmResolve(const std::string& name, const void*& regexOut, char& flagOut);
    void ltmExpand(LtmExpand& e); // fills e.grammar and e.proto from this grammar
    bool ltmProtoCands(const std::vector<std::string>& cands,
                       std::vector<const void*>& bodies, std::vector<std::string>& syms);

private:
    void reapMemo(); // defer a large memo's destruction to the background (see ~GrammarMatcher)
    std::unordered_map<uint64_t, MemoEntry> memo_;          // ratchet-token packrat cache (per parse), integer-keyed
    std::unordered_map<std::string, NameMeta> nameMeta_;    // per-name metadata cache (avoids repeated rules.find)
    std::map<std::string, std::unique_ptr<Regex>> cache_;   // name(+arg values) → compiled
    std::vector<std::map<std::string, std::string>> scope_; // parameterised-rule param bindings
    std::vector<int> homes_; // Rule::home of each scope_ frame
    friend struct GrammarFast; // (the compiled matcher keeps homes_ in step around a rule's code)
    mutable std::map<std::string, std::string> mergedParams_; // currentParams() scratch: outer dynamic-var params merged in
    mutable std::map<std::string, std::string> litVal_;     // literal-candidate arg text → its evaluated value (constants: evaluated once)
    Regex* compiled(const std::string& name, const std::string& argstr, std::map<std::string, std::string>& boundOut);
    Regex* compiledFor(const Rule& rule, const std::string& name, const std::string& argstr, std::map<std::string, std::string>& boundOut);
    std::string evalArg(const std::string& e) const;
    std::vector<std::string> splitArgs(const std::string& s) const;
    std::string interpParams(const std::string& pat, const std::map<std::string, std::string>& sc) const;
};

// The engine side of a `<.method>` call's `self`: while the method runs, its
// `self.rule(…)` comes back through here and matches in the SAME parse — same
// memo, same dynamic scope, same completion log — rather than in a fresh one.
// Borrowed from the matcher's stack: valid only while callMethod is running,
// which is why the interpreter's cursor drops its pointer when the call ends.
struct RxCursorCall {
    GrammarMatcher* gm;
    Regex::MState* st;
    GrammarFast* fast = nullptr;   // the compiled matcher is the one running (then st is null)
    bool hasRule(const std::string& name) const;
    // Match rule `name` at `pos` (args as `<rule(…)>` call text). On success fill
    // `out` (name = the rule, span, captures, subtree) and return true.
    bool callRule(const std::string& name, const std::string& args, long pos, ParseNode& out);
    // a BUILT-IN rule (`ws`, `alpha`, `ident` …) at `pos`, past any grammar
    // method of that name: where `callsame` in a `method ws` lands. The end
    // position, or < 0 for no match (-2: no such built-in).
    long callBuiltin(const std::string& name, long pos) const;
};

} // namespace rakupp
