// InterpreterRegex.cpp — regexes, substitution, grammars and hyperoperators
//
// One of the parts InterpreterParts.h lists; what they share is declared there.
#include "CallLanes.h"        // the frame pool
#include "GrammarTable.h"
#include "InterpreterParts.h"
#include "RegexCode.h"
#include "IntOps.h"           // add_ovf & co.: the hyper kernels' Int arithmetic
#include <atomic>
#include <chrono>
#include <condition_variable>

namespace rakupp {

// A rule argument's value in the matcher's tagged string form (Regex.h,
// rxArgTagged), and back. Bool, Int and Num keep their type on the way to the
// callee's parameter (#150); a type object comes back as itself; with the
// parse's value table at hand any other non-Str value is parked there and
// comes back as the very object; without one it travels as its Str.
void stampMatchGrammar(const Value& m, const std::string& g) {
    if (m.t == VT::Array && m.arr()) { for (auto& e : *m.arr()) stampMatchGrammar(e, g); return; }
    if (m.t != VT::Match || !m.md() || m.md()->grammar == g) return;
    // in place: the matches of a parse just finished are its own, and every
    // view of one of them is the same object of the grammar
    const_cast<MatchData*>(m.md())->grammar = g;
    // a lazy match hands its grammar to its captures when it builds them
    if (m.md()->pending.v.load(std::memory_order_acquire)) return;
    if (m.md()->pos) for (auto& e : *m.md()->pos) stampMatchGrammar(e, g);
    if (m.md()->named) for (auto& kv : *m.md()->named) stampMatchGrammar(kv.second, g);
}

// Set `$/` after a match/substitution. If an enclosing scope already has a $/,
// UPDATE that one — a match inside a desugared block (`(S/// with X)` becomes
// `do { with X { … } }`) must be visible to the caller, like Rakudo's
// per-routine $/ declaration.
void Interpreter::setMatchVar(Value v, bool overParam) {
    // a match made on the caller's behalf (junction collapse, .grep/.first
    // matcher) publishes nothing — see matchVarSuppressed_ in the header
    if (matchVarSuppressed_) return;
    Env* const top = magicalTop();
    for (Env* e = tctx().cur.get(); e; e = e->parent.get()) {
        auto it = e->vars.find("$/");
        if (it != e->vars.end()) {
            // A READONLY `$/` is a routine PARAMETER — an action method's
            // `method plain($/)`. Rakudo leaves it standing: a `~~`, `.subst` or
            // `.match` in the body does not overwrite the match that was passed
            // in. Clobbering it made YAMLish's `$value.=subst(…)` wipe `$/`, so
            // the `$<properties>` read on the next line saw an empty Match.
            // A regex's code block is the exception (overParam): its `$/` and
            // `$0` are the cursor's, and its binder puts the parameter back.
            if (it->second.readonly && !overParam) return;
            it->second = std::move(v); return; // update the visible $/
        }
        if (e == top || e->routineFrame || e->ownMagic || !e->parent) { e->vars["$/"] = std::move(v); return; } // scope to the routine (or program top)
    }
}

// The `$/` slot setMatchVar would update (nullptr: it would make one). A save
// and restore around a match goes through this, not `find`, which walks on
// past the routine into a scope other threads write (a module's, a class's).
Value* Interpreter::matchVarSlot() {
    Env* const top = magicalTop();
    for (Env* e = tctx().cur.get(); e; e = e->parent.get()) {
        auto it = e->vars.find("$/");
        if (it != e->vars.end()) return &it->second;
        if (e == top || e->routineFrame || e->ownMagic || !e->parent) return nullptr;
    }
    return nullptr;
}

// A thread's `$/` and `$!` are its own. A block's go to the routine it is
// written in, and on the main thread that is the routine's frame or the
// program's top. A worker may run a block written in a scope another thread is
// using — a tap's, a cue's, one a `start` calls — and two threads assigning
// one `$/` freed its value twice: `my &m = { 'a1' ~~ /\d/ }`, called in a
// `start` beside a match on the main thread, died every run. So a worker's stop
// at the outermost frame its own calls made; in compiled code, whose closures
// make no frame, at the scope the worker began in (enterWorkerScope).
Env* Interpreter::magicalTop() {
    if (!t_hot.poll.isWorker) return nullptr;
    ExecContext& t = tctx();
    Env* at = nullptr;
    for (Env* e = t.cur.get(); e; e = e->parent.get()) {
        if (e->madeBy == t.threadTag && (e->callEnv || e->routineFrame || e->ownMagic)) at = e;
        if (e->routineFrame || e->ownMagic) break;
    }
    return at ? at : t.cur.get();
}
Value& Interpreter::ownMagical(const std::string& name) {
    Env* const top = magicalTop();
    for (Env* e = tctx().cur.get();; e = e->parent.get()) {
        if (Value* p = e->local(name)) return *p;
        if (e == top || e->routineFrame || e->ownMagic || !e->parent) return e->define(name, Value::nil());
    }
}

// Compiled code's frames for the two (see Interpreter.h). A compiled routine
// makes no frame of the interpreter's, so its match and its error went to
// whatever scope was current: the program's, which every routine shared. `sub g
// { "g4" ~~ /\d/ }` left its caller's `$/` at 4, and a `try` in a lexical sub
// left its caller's `$!` at its own error.
// The parent is the first scope out that is no such frame: they are not nested
// in one another, and a chain as deep as the recursion would be.
RtMagicScope::RtMagicScope(Interpreter&) : t(Interpreter::tctx()), env(FramePool{t.framePool}.acquire()) {
    env->routineFrame = env->ownMagic = true;
    env->madeBy = t.threadTag;
    const std::shared_ptr<Env>* out = &t.cur;
    while (*out && (*out)->ownMagic && (*out)->routineFrame && !(*out)->routineFrameId) out = &(*out)->parent.sp();
    env->parent = *out;
    saved = std::move(t.cur);
    t.cur = env;
}
RtMagicScope::~RtMagicScope() {
    t.cur = std::move(saved);
    FramePool{t.framePool}.release(std::move(env));
}
RtMagicIn::RtMagicIn(Interpreter& I, const std::shared_ptr<Env>& home) : t(Interpreter::tctx()) {
    const std::shared_ptr<Env>& h = home ? home : I.global_;
    if (t_hot.poll.isWorker && h->madeBy != t.threadTag) {
        own = true;
        env = FramePool{t.framePool}.acquire();
        env->routineFrame = true;   // (no ownMagic: a read goes on to the routine's)
        env->madeBy = t.threadTag;
        env->parent = h;
    }
    else env = h;
    saved = std::move(t.cur);
    t.cur = env;
}
RtMagicIn::~RtMagicIn() {
    t.cur = std::move(saved);
    if (own) FramePool{t.framePool}.release(std::move(env));
}

// A code block or assertion in a regex sees the cursor as `$/` even when the
// match itself publishes nothing. A `.grep` matcher or a junction's eigenstate
// sets matchVarSuppressed_ for the whole match, and the block's `$/` stayed
// whatever it was: `.grep(/ \d+ <?{ $/.chars > 1 }> /)` read Any and kept every
// element. The block is the program's own code (the flag must never wrap that,
// see the header), so regexMatch's cursor binders lift the flag while it runs,
// then put it back, taking away a `$/` the cursor had to create: the caller
// still gets none.
bool liftMatchVarQuiet() {
    const bool quiet = Interpreter::matchVarSuppressed_;
    Interpreter::matchVarSuppressed_ = false;
    return quiet;
}
void restoreMatchVarQuiet(bool quiet, bool hadSlash) {
    if (!quiet) return;
    Env* const top = Interpreter::magicalTop();
    if (!hadSlash)   // (where setMatchVar made it: the first scope out that has one)
        for (Env* e = Interpreter::tctx().cur.get(); e; e = e->parent.get())
            if (e->vars.erase("$/") || e == top || e->routineFrame || e->ownMagic || !e->parent) break;
    Interpreter::matchVarSuppressed_ = true;
}

using RxArgTable = std::vector<Value>;
static std::string rxArgEncode(const Value& v, RxArgTable* tab = nullptr,
                               const std::function<bool(const Value&, const Value&)>& same = nullptr) {
    const bool plain = v.enumName().empty() && v.enumType().empty() && v.hashKind.empty();
    if (v.t == VT::Bool) return std::string("\x04" "B") + (v.b ? "True" : "False");
    if (v.t == VT::Int && plain && v.s.empty()) return "\x04I" + v.toStr();
    if (v.t == VT::Num && plain) return "\x04N" + v.toStr();
    if (v.t == VT::Type && !v.s.empty()) return "\x04T" + v.s;
    if (tab && !(v.t == VT::Str && plain)) {
        // the same object again (a recursive rule handing its argument on)
        // reuses its slot, so the packrat key it folds into stays the same
        size_t id = tab->size();
        if (same)
            for (size_t i = tab->size(), seen = 0; i > 0 && seen < 16; i--, seen++)
                if (same((*tab)[i - 1], v)) { id = i - 1; break; }
        if (id == tab->size()) tab->push_back(v);
        return "\x04V" + std::to_string(id) + "\x1f" + v.toStr();
    }
    return v.toStr();
}
static Value rxArgDecode(const std::string& v, const RxArgTable* tab = nullptr) {
    if (!rxArgTagged(v)) return Value::str(v);
    if (v[1] == 'V') {
        size_t sep = v.find('\x1f', 2);
        if (tab && sep != std::string::npos) {
            size_t id = std::strtoull(v.c_str() + 2, nullptr, 10);
            if (id < tab->size()) return (*tab)[id];
        }
        return Value::str(sep != std::string::npos ? v.substr(sep + 1) : v.substr(2));
    }
    const std::string body = v.substr(2);
    switch (v[1]) {
        case 'B': return Value::boolean(body == "True");
        case 'I': {
            errno = 0; char* end = nullptr;
            long long n = std::strtoll(body.c_str(), &end, 10);
            if (errno == 0 && end && *end == '\0') return Value::integer(n);
            return Value::bigint(BigInt::fromString(body));
        }
        case 'N': {
            if (body == "Inf") return Value::number(HUGE_VAL);
            if (body == "-Inf") return Value::number(-HUGE_VAL);
            if (body == "NaN") return Value::number(NAN);
            return Value::number(std::strtod(body.c_str(), nullptr));
        }
        case 'T': return Value::typeObj(body);
    }
    return Value::str(body);
}


// Escape regex metacharacters so an interpolated string matches literally.
static std::string spliceRegexValueFwd(const std::string& src);
static std::string quoteMetaRx(const std::string& s) {
    std::string out;
    for (char c : s) {
        // WHITESPACE is insignificant in a regex, so an interpolated string
        // containing spaces has to escape them or it silently matches the
        // squashed text: `/$msg/` with $msg = 'info test message' was matching
        // "infotestmessage" (Log's test writes exactly that).
        if (c == '\n') { out += "\\n"; continue; }
        if (c == '\t') { out += "\\t"; continue; }
        if (c == '\r') { out += "\\r"; continue; }
        if (c == ' ')  { out += "\\ "; continue; }
        // EVERY ASCII non-alphanumeric gets a backslash — the engine reads
        // backslash+punct as the literal char. The old curated list missed `&`
        // (regex CONJUNCTION), so an interpolated query string
        // (`/^POST\s$file/` with `?r=1&r=2`) became two branches that could
        // never match at one spot.
        if ((unsigned char)c < 0x80 && !ascii::isalnum((unsigned char)c) && c != '_')
            out += '\\';
        out += c;
    }
    return out;
}

// End of a Raku-CODE region inside a regex pattern: given the `{` at `i`, the
// index just past its matching `}` (Regex::codeBlockEnd — the engine's parser
// reads the block with the same scan). 0 when the brace never closes — the
// caller then treats it as the literal character it must be (`<[{]>`), rather
// than swallowing the rest.
static size_t rxCodeBraceEnd(const std::string& p, size_t i) { return Regex::codeBlockEnd(p, i); }
// A variable's name in a pattern, from its first character at s[i]: through
// `-` and `'` as uniIdentEnd reads it, and on across `::` into a package's
// name, as the lexer reads `$M::N::s-x`. Read up to the `::` only, the rest
// was looked up as a lexical and the variable never found.
static size_t rxVarNameEnd(const std::string& s, size_t i) {
    size_t q = uniIdentEnd(s, i, true);
    while (q + 2 < s.size() && s[q] == ':' && s[q + 1] == ':' && uniIdentCharAt(s, q + 2, true))
        q = uniIdentEnd(s, q + 2, true);
    return q;
}
// Does the text written so far end in the `<` that opens an assertion, so that
// a variable and a `>` after it are `<$x>`, a call? The second `<` of `<<`
// does not: `<<$x>>` is the variable between two word boundaries. An escaped
// `\<` is a character and opens nothing.
static bool rxOpensAngle(const std::string& out) {
    size_t b = out.size(), n = 0;
    while (b > 0 && out[b - 1] == '<') { b--; n++; }
    size_t slashes = 0;
    while (b > slashes && out[b - 1 - slashes] == '\\') slashes++;
    if (n && slashes % 2) n--;
    return n % 2 == 1;
}
// The variable a pattern names, sigil and all: the scope's, or for a name
// with a package in it (`$M::s`, `@OUR::a`, `$GLOBAL::x`) the one code reads
// under that name, its value held in `tmp`; so for `$.x`, and `$*x` is found as
// any dynamic variable is. Null when nothing has the name.
static Value* rxFindVar(Interpreter& in, const std::string& name, Value& tmp) {
    auto& cur = in.tctx().cur;
    if (!cur) return nullptr;
    if (Value* v = cur->find(name)) return v;
    if (name.size() > 2 && name[1] == '*') return in.findDynamicLenient(name);
    if (name.find("::") == std::string::npos && !(name.size() > 2 && name[1] == '.')) return nullptr;
    try { tmp = in.evalString(name); }
    catch (FeatureNotBuilt&) { throw; }
    catch (...) { return nullptr; }
    return &tmp;
}

// The end of a character-class assertion opened by the `<` at `i` — `<[…]>`,
// `<-[…]>`, `<+[…]>`, `<?[…]>`, `<![…]>`, `<:L>`, `<-alpha>`, `<[a..z] - [q]>` —
// the index just past its `>`, or 0 when the `<` opens something else. The
// scans over a pattern copy one through whole: a quote or a brace inside is a
// MEMBER, so `<+["]>` opens no quoted span and `<[{]>` no code block. Only `<[`
// and `<-` were known, and `/ a <+["]> { … } /` read its block as qq text.
size_t rxClassEnd(const std::string& p, size_t i) {
    size_t j = i + 1;
    if (j < p.size() && (p[j] == '?' || p[j] == '!')) j++;
    const bool sign = j < p.size() && (p[j] == '+' || p[j] == '-');
    if (sign) j++;
    if (j >= p.size()) return 0;
    if (!(p[j] == '[' || (p[j] == ':' && j + 1 < p.size() && p[j + 1] != ':') ||
          (sign && (ascii::isalpha((unsigned char)p[j]) || p[j] == '_')))) return 0;
    bool inBr = false;   // brackets do not nest in a class: `[` inside one is a member
    for (; j < p.size(); j++) {
        char c = p[j];
        if (c == '\\') { j++; continue; }
        if (c == '[' && !inBr) inBr = true;
        else if (c == ']' && inBr) inBr = false;
        else if (c == '>' && !inBr) return j + 1;
    }
    return 0;
}

// The value of a `{ … }` inside a double-quoted atom, as text of that atom.
// `$`, `{` and `@` are escaped as well as `\` and `"`: the scalar pass repeats
// until the pattern is stable, and an unescaped one in the VALUE was read again
// as a variable or a block — `{$v}` with $v = 'a$w' matched "a" followed by
// $w's value instead of the text "a$w".
static void rxAppendQqText(std::string& out, const std::string& s) {
    for (char c : s) {
        if (c == '\\' || c == '"' || c == '$' || c == '{' || c == '@') out += '\\';
        out += c;
    }
}

// …and of a `:my …;` declaration, as the engine's parser reads it (Regex::declEnd)
static size_t rxDeclEnd(const std::string& p, size_t i) { return Regex::declEnd(p, i); }

// A grammar rule's ARRAY atoms — `@names`, `@$ref`, `@( expr )`, and each of
// them aliased as `<alias=…>` — are an alternation of the elements' LITERAL
// text, read when the rule MATCHES: MUGS' command grammar reads
// `<thing=@($*ctx.items)>` from whatever context the parse runs in. A rule body
// is compiled once per grammar, so the atom becomes a `<{ … }>` block marked
// "\x01L" (rxLiteralAlternatives reads the mark), and the value is looked up
// at match time like any other code in the rule.
std::string grammarArrayAtoms(const std::string& pat) {
    if (pat.find('@') == std::string::npos) return pat;
    std::string out;
    out.reserve(pat.size() + 16);
    for (size_t i = 0; i < pat.size(); i++) {
        char c = pat[i];
        if (c == '\\') { out += c; if (i + 1 < pat.size()) out += pat[++i]; continue; }
        if (c == '\'' || c == '"') {
            size_t j = i + 1;
            for (; j < pat.size(); j++) { if (pat[j] == '\\') { j++; continue; } if (pat[j] == c) break; }
            out += pat.substr(i, std::min(j + 1, pat.size()) - i); i = j; continue;
        }
        if (c == '#') {
            size_t j = pat.find('\n', i);
            if (j == std::string::npos) j = pat.size();
            out += pat.substr(i, j - i); i = j - 1; continue;
        }
        if (c == '{') {
            if (size_t e = rxCodeBraceEnd(pat, i)) { out += pat.substr(i, e - i); i = e - 1; continue; }
        }
        if (c == ':' && (pat.compare(i, 4, ":my ") == 0 || pat.compare(i, 6, ":temp ") == 0 ||
                         pat.compare(i, 5, ":let ") == 0)) {
            if (size_t e = rxDeclEnd(pat, i)) { out += pat.substr(i, e - i); i = e - 1; continue; }
        }
        // a character class: `<[…]>`, `<-[…]>`, `<+[…]>`
        if (c == '[' && !out.empty() && (out.back() == '<' || out.back() == '-' || out.back() == '+')) {
            size_t j = i + 1;
            for (; j < pat.size() && pat[j] != ']'; j++) if (pat[j] == '\\') j++;
            out += pat.substr(i, std::min(j + 1, pat.size()) - i); i = j; continue;
        }
        if (c != '@' || i + 1 >= pat.size()) { out += c; continue; }
        // the atom's extent: `@name`, `@$name` or `@( … )`
        size_t j = i + 1;
        if (pat[j] == '(') {
            int d = 0; char q = 0;
            for (; j < pat.size(); j++) {
                char cj = pat[j];
                if (q) { if (cj == '\\') j++; else if (cj == q) q = 0; continue; }
                if (cj == '\'' || cj == '"') { q = cj; continue; }
                if (cj == '(') d++;
                else if (cj == ')' && --d == 0) { j++; break; }
            }
            if (d != 0) { out += c; continue; }
        }
        else {
            j = Regex::varNameStart(pat, pat[j] == '$' ? j : i);
            if (!j) { out += c; j = i; continue; }
            j = rxVarNameEnd(pat, j);
            // `@a=( … )` binds a capture to the variable: not an atom
            size_t e = j;
            while (e < pat.size() && (pat[e] == ' ' || pat[e] == '\t')) e++;
            if (e + 1 < pat.size() && pat[e] == '=' && pat[e + 1] != '=') { out += pat.substr(i, j - i); i = j - 1; continue; }
        }
        const std::string expr = pat.substr(i, j - i);
        const bool closes = j < pat.size() && pat[j] == '>';
        // `<@arr>` — the assertion form compiles each element as a REGEX
        if (closes && !out.empty() && out.back() == '<') {
            out += "{ " + expr + " }"; i = j - 1; continue;
        }
        const std::string block = "<{\x01L " + expr + " }>";
        // `<alias=@…>`
        if (closes && !out.empty() && out.back() == '=') {
            size_t b = out.size() - 1, e = b;
            while (e > 0 && (ascii::isalnum((unsigned char)out[e - 1]) || out[e - 1] == '_' || out[e - 1] == '-')) e--;
            if (e > 0 && e < b && out[e - 1] == '<') {
                std::string alias = out.substr(e, b - e);
                out.erase(e - 1);
                out += "$<" + alias + ">=[" + block + "]";
                i = j;   // past the '>'
                continue;
            }
        }
        out += block;
        i = j - 1;
    }
    return out;
}

// What a "\x01L"-marked `<{ … }>` (grammarArrayAtoms) answered, as the list
// dynRegexFor reads: a Str element matches as its literal text, a Regex as
// itself, and an empty list matches nothing.
static Value rxLiteralAlternatives(const Value& v) {
    ValueList els;
    auto add = [&](const Value& e) {
        if (e.t == VT::Nil || e.t == VT::Any || e.t == VT::Type) return;
        els.push_back(e.t == VT::Regex ? e : Value::regex(quoteMetaRx(e.toStr())));
    };
    if (v.t == VT::Array && v.arr() && v.enumName().empty()) for (auto& e : *v.arr()) add(e);
    else add(v);
    if (els.empty()) return Value::regex("<!>");
    return Value::list(std::move(els));
}

// A regex value's variables belong to the scope it was WRITTEN in: pasting the
// source alone left `sub g { my @k = …; rx{@k} }` to resolve @k where it is
// spliced, which usually has no @k at all (IO::Glob's character classes).
// An anonymous `rule` or `token` keeps its own adverbs wherever its source goes
// (`<$r>`, `/ $r /`): a rule's sigspace and ratchet, a token's ratchet. They are
// the value's kind, not text in its source, as regexRoutineAsRegex's are.
std::string rxKindAdverbs(const Value& v) {
    return v.t != VT::Regex ? "" : v.hashKind == "rule" ? ":r :s " : v.hashKind == "token" ? ":r " : "";
}

// A regex VALUE that names itself — `my $r; $r = / a <$r>? /`, or two that
// name each other. Expanding `<$r>` pasted $r's source, its own `<$r>` pasted
// it again, and the C++ stack ran out before one character was matched
// (SIGBUS, rakudo#3775). Rakudo resolves `<$r>` when the match reaches it. So
// while a value is being expanded (t_rxExpanding: its scope and source), its
// reappearance becomes a `<{…}>` call that fetches the value back at match
// time: `\x01Q<n>` names slot n of g_rxSelf, which keeps the value — and the
// scope its variables read from — alive. Every dynRule hook answers the mark.
static std::mutex g_rxSelfMu;
static std::vector<Value> g_rxSelf;
static thread_local std::vector<std::pair<const void*, std::string>> t_rxExpanding;
static bool rxBeingExpanded(const Value& v) {
    if (v.t != VT::Regex || !v.ext() || t_rxExpanding.empty()) return false;
    const std::string src = v.s.copyText();
    for (auto& e : t_rxExpanding)
        if (e.first == v.ext().get() && e.second == src) return true;
    return false;
}
static std::string rxSelfCallMark(const Value& v) {
    const std::string src = v.s.copyText();
    std::lock_guard<std::mutex> lock(g_rxSelfMu);
    size_t n = 0;
    while (n < g_rxSelf.size() && !(g_rxSelf[n].ext() == v.ext() && g_rxSelf[n].hashKind == v.hashKind &&
                                    g_rxSelf[n].s.copyText() == src)) n++;
    if (n == g_rxSelf.size()) g_rxSelf.push_back(v);
    return "<{\x01" "Q" + std::to_string(n) + "}>";
}
bool isRxSelfCall(const std::string& code) { return code.size() > 2 && code[0] == '\x01' && code[1] == 'Q'; }
Value rxSelfCallee(const std::string& code) {
    const size_t n = std::strtoul(code.c_str() + 2, nullptr, 10);
    std::lock_guard<std::mutex> lock(g_rxSelfMu);
    return n < g_rxSelf.size() ? g_rxSelf[n] : Value();
}

std::string Interpreter::closedRegexSource(const Value& v) {
    std::string src = v.s.copyText();
    if (isP5Pattern(src)) return src;
    if (!v.ext()) return rxKindAdverbs(v) + src;
    // (a declared `token {…}` keeps its $vars for the match-time hook)
    const bool arr = src.find('@') != std::string::npos,
               sc = v.hashKind.empty() && rxNeedsScalarPass(src);
    if (!arr && !sc) return rxKindAdverbs(v) + src;
    auto savedOuter = tctx().cur;
    tctx().cur = std::static_pointer_cast<Env>(v.ext());
    t_rxExpanding.emplace_back(v.ext().get(), src);
    try {
        if (sc) src = interpRegexPattern(src);
        if (arr) src = rxInterpArrays(src);
    }
    catch (...) { tctx().cur = savedOuter; t_rxExpanding.pop_back(); throw; }
    tctx().cur = savedOuter;
    t_rxExpanding.pop_back();
    return rxKindAdverbs(v) + src;
}

// Interpolate @array variables into a regex as an LTM `|` alternation of the
// elements' literal (quotemeta'd) text, LONGEST-FIRST — `/@alpha/` matches any
// element, as in Rakudo.
// Base64 decodes via `$str.comb(/@alpha/)`. Left untouched: `@<name>` list
// captures, escaped `\@`, '…' literal spans, and unknown/empty arrays.
std::string Interpreter::rxInterpArrays(const std::string& pat) {
    // `<%h>` — a hash as a regex assertion is reserved
    for (size_t p = pat.find("<%"); p != std::string::npos && tctx().cur; p = pat.find("<%", p + 2)) {
        if (p > 0 && pat[p - 1] == '\\') continue;
        size_t j = p + 2;
        while (j < pat.size() && (ascii::isalnum((unsigned char)pat[j]) || pat[j] == '_' || pat[j] == '-')) j++;
        if (j > p + 2 && j < pat.size() && pat[j] == '>' && tctx().cur->find("%" + pat.substr(p + 2, j - p - 2)))
            throw RakuError{Value::typeObj("X::Syntax::Reserved"), "The use of a hash as a regex assertion is reserved"};
    }
    if (pat.find('@') == std::string::npos || !tctx().cur) return pat;
    std::string out;
    bool inSq = false; // inside '…': a literal span — no interpolation
    for (size_t i = 0; i < pat.size(); i++) {
        if (size_t sp = Regex::spliceSpan(pat, i)) { out += pat.substr(i, sp); i += sp - 1; continue; }
        if (pat[i] == '\\' && i + 1 < pat.size()) { out += pat[i]; out += pat[i + 1]; i++; continue; }
        if (pat[i] == '\'') { inSq = !inSq; out += pat[i]; continue; }
        if (inSq) { out += pat[i]; continue; }
        // A character class is copied through whole, so that a literal `{`
        // inside it cannot open a false code span and swallow the pattern after
        // it. (The scalar pass a few functions down has always done this; the
        // two are the same scan and should read the same.)
        if (size_t e = pat[i] == '<' ? rxClassEnd(pat, i) : 0) { out += pat.substr(i, e - i); i = e - 1; continue; }
        // A brace region is Raku CODE, not pattern — a `{…}` block, a `<?{…}>`
        // or `<!{…}>` assertion, an interpolated `<{…}>`, a `**{…}` bound — and
        // `@a` in code is the ARRAY the code reads, not an alternation to
        // splice. Rewriting it there handed the block `[ 'x' | 'y' ]`, which as
        // Raku code is an array of ONE junction: Cro's route matcher asked its
        // bind check for `@handlers[1]`, got Nil off that one-element array,
        // and every route with a captured segment answered 404.
        if (pat[i] == '{') {
            if (size_t e = rxCodeBraceEnd(pat, i)) { out += pat.substr(i, e - i); i = e - 1; continue; }
        }
        // Same for a declaration: `:my @segs = @outer;` is code to the `;`.
        if (pat[i] == ':' && (pat.compare(i, 4, ":my ") == 0 || pat.compare(i, 6, ":temp ") == 0 ||
                              pat.compare(i, 5, ":let ") == 0)) {
            if (size_t e = rxDeclEnd(pat, i)) { out += pat.substr(i, e - i); i = e - 1; continue; }
        }
        // `@( … )` — the list contextualizer: the expression's elements are an
        // alternation, longest first, exactly as a bare `@arr`'s are
        // (`$<cat>=@(%h.keys)`, `@( <a b c o> )+`)
        if (pat[i] == '@' && i + 1 < pat.size() && pat[i + 1] == '(') {
            int depth = 0;
            size_t j = i + 1;
            for (; j < pat.size(); j++) {
                if (pat[j] == '(') depth++;
                else if (pat[j] == ')' && --depth == 0) { j++; break; }
            }
            if (depth == 0) {
                Value v = evalString(pat.substr(i, j - i));
                std::vector<std::pair<std::string, bool>> els;
                auto add = [&](const Value& e) { els.push_back({e.t == VT::Regex ? e.s.copyText() : e.toStr(), e.t == VT::Regex}); };
                if (v.arr()) for (auto& e : *v.arr()) add(e);
                else add(v);
                std::stable_sort(els.begin(), els.end(),
                    [](const std::pair<std::string, bool>& a, const std::pair<std::string, bool>& b) {
                        return a.first.size() > b.first.size(); });
                // `<alias=@( … )>` — aliased like `<alias=@arr>` below: one call
                // frame, captured under the alias (MUGS' `<thing=@($*ctx.items)>`)
                std::string alias;
                if (j < pat.size() && pat[j] == '>' && !out.empty() && out.back() == '=') {
                    size_t b = out.size() - 1, e = b;
                    while (e > 0 && (ascii::isalnum((unsigned char)out[e - 1]) ||
                                     out[e - 1] == '_' || out[e - 1] == '-')) e--;
                    if (e > 0 && e < b && out[e - 1] == '<') alias = out.substr(e, b - e);
                }
                if (!alias.empty()) {
                    std::string src;
                    for (size_t k = 0; k < els.size(); k++) {
                        if (k) src += " | ";
                        src += "[ "; src += els[k].second ? spliceRegexValueFwd(els[k].first) : els[k].first; src += " ]";
                    }
                    if (els.empty()) src = "<!>";
                    out.erase(out.size() - alias.size() - 2);  // drop `<alias=`
                    out += Regex::subSpliceOf(alias, src, false);
                    i = j;                                     // skip the '>'
                    continue;
                }
                if (els.empty()) out += "<!>";                // an empty list matches nothing
                else {
                    out += "[";
                    for (size_t k = 0; k < els.size(); k++) {
                        if (k) out += "|";
                        out += els[k].second ? spliceRegexValueFwd(els[k].first) : quoteMetaRx(els[k].first);
                    }
                    out += "]";
                }
                i = j - 1;
                continue;
            }
        }
        // `@$aref` — the array a scalar holds, interpolated like `@arr`
        if (pat[i] == '@' && i + 2 < pat.size() && pat[i + 1] == '$' && uniIdentCharAt(pat, i + 2, true)) {
            size_t j = rxVarNameEnd(pat, i + 2);
            Value held;
            Value* v = rxFindVar(*this, "$" + pat.substr(i + 2, j - i - 2), held);
            if (v && v->t == VT::Array && v->arr() && !v->arr()->empty()) {
                std::vector<std::string> els;
                for (auto& e : *v->arr()) els.push_back(e.toStr());
                std::stable_sort(els.begin(), els.end(),
                    [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
                // no blanks inside: under :sigspace a blank after an atom is a
                // <.ws>, and it would land INSIDE the caller's capture group
                out += "[";
                for (size_t k = 0; k < els.size(); k++) { if (k) out += "|"; out += quoteMetaRx(els[k]); }
                out += "]";
                i = j - 1;
                continue;
            }
        }
        if (const size_t at = pat[i] == '@' ? Regex::varNameStart(pat, i) : 0) {
            size_t j = rxVarNameEnd(pat, at);   // `@𝐯`, `@M::list` too
            const std::string arrName = pat.substr(i, j - i);
            Value held;
            Value* v = rxFindVar(*this, arrName, held);
            if (!v && arrName[1] == '*' && pat.find(":my") == std::string::npos) dynNotFoundThrow(arrName);
            if (v && v->t == VT::Array && v->arr() && !v->arr()->empty()) {
                // `<@arr>` compiles each element AS A REGEX; a bare `@arr` is an
                // alternation of LITERALS (issue #15). Same positional rule as
                // the scalar form.
                bool inAngle = rxOpensAngle(out) && j < pat.size() && pat[j] == '>';
                if (inAngle)   // `<@a>` holding a hash — reserved, whichever element it is
                    for (auto& e : *v->arr())
                        if (e.t == VT::Hash && (e.hashKind.empty() || e.hashKind == "Hash"))
                            throw RakuError{Value::typeObj("X::Syntax::Reserved"), "The use of a hash as a regex assertion is reserved"};
                // `<alias=@arr>` — the aliased assertion, found by the same
                // leftward scan the scalar `<alias=$var>` does. Without it the
                // `<alias=` stayed put and the substituted alternation read as an
                // inline CHARACTER CLASS (`<w=[…]>`), so `<w=@arr>` over
                // ('A (\S+) A', 'zz') matched the single letter "A".
                std::string alias;
                bool aliased = false;
                if (!inAngle && j < pat.size() && pat[j] == '>' && !out.empty() && out.back() == '=') {
                    size_t b = out.size() - 1, e = b;
                    while (e > 0 && (ascii::isalnum((unsigned char)out[e - 1]) ||
                                     out[e - 1] == '_' || out[e - 1] == '-')) e--;
                    if (e > 0 && e < b && out[e - 1] == '<') { alias = out.substr(e, b - e); aliased = true; }
                }
                std::vector<std::string> els;
                std::set<size_t> rxEls;   // elements that are REGEXES match as patterns
                for (auto& e : *v->arr()) els.push_back(e.toStr());
                {
                    std::vector<std::pair<std::string, bool>> tagged;
                    for (auto& e : *v->arr()) tagged.push_back({e.t == VT::Regex ? e.s.copyText() : e.toStr(), e.t == VT::Regex});
                    std::stable_sort(tagged.begin(), tagged.end(),
                        [](const std::pair<std::string, bool>& a, const std::pair<std::string, bool>& b) {
                            return a.first.size() > b.first.size(); });
                    els.clear();
                    for (size_t k = 0; k < tagged.size(); k++) {
                        els.push_back(tagged[k].first);
                        if (tagged[k].second) rxEls.insert(k);
                    }
                }
                // The ASSERTION forms are CALLS, like their scalar counterparts:
                // the alternation matches in its own capture frame, so an element's
                // `(…)` fills the sub-match's `$0` rather than renumbering onto the
                // host's — and `$<alias>` is that whole frame.
                if (inAngle || aliased) {
                    std::string src;
                    for (size_t k = 0; k < els.size(); k++) {
                        if (k) src += " | ";        // `|` — see the LTM note below
                        src += "[ "; src += els[k]; src += " ]";
                    }
                    if (aliased) out.erase(out.size() - alias.size() - 2); // drop `<alias=`
                    else out.pop_back();                                   // drop the '<'
                    out += Regex::subSpliceOf(alias, src, false);
                    i = j;                          // skip the '>'
                    continue;
                }
                // `|| @arr` asks for SEQUENTIAL alternation: the elements in
                // their own order, first match wins
                bool seqAlt = false;
                {
                    size_t b = out.size();
                    while (b > 0 && (out[b - 1] == ' ' || out[b - 1] == '\t')) b--;
                    seqAlt = b >= 2 && out[b - 1] == '|' && out[b - 2] == '|';
                }
                if (seqAlt) {
                    std::vector<std::pair<std::string, bool>> orig;
                    for (auto& e : *v->arr()) orig.push_back({e.t == VT::Regex ? e.s.copyText() : e.toStr(), e.t == VT::Regex});
                    out += "[";
                    for (size_t k = 0; k < orig.size(); k++) {
                        if (k) out += "||";
                        out += orig[k].second ? spliceRegexValueFwd(orig[k].first) : quoteMetaRx(orig[k].first);
                    }
                    out += "]";
                    i = j - 1;
                    continue;
                }
                out += "[";   // no blanks inside — see the `@$aref` arm
                for (size_t k = 0; k < els.size(); k++) {
                    // `|`, not `||`: Rakudo interpolates @arr as an LTM
                    // alternation. Under the probe the two are equivalent for
                    // literals (greedy end == literal length, longest-first
                    // sort keeps ties right), but under RAKUPP_LTM=1 a `||`
                    // rewrite gave the branch ONLY the first element as its
                    // declarative prefix — `[ arrow || time ] flies` on
                    // "timeflies" pruned the whole branch (exhaustive.t 71).
                    if (k) out += "|";
                    if (rxEls.count(k)) out += spliceRegexValueFwd(els[k]);
                    else out += quoteMetaRx(els[k]);
                }
                out += "]";
                i = j - 1;
                continue;
            }
        }
        out += pat[i];
    }
    return out;
}
// `rx/$base$tail/` where $base and $tail hold REGEXES composes them. In Rakudo
// the regex closes over those variables; here a Regex value is its source text,
// so the composition is baked in when the `rx//` term is evaluated — with the
// variables that are in scope at that moment. Deferring it to match time
// re-reads the names against whatever they mean *then*, which is wrong as soon
// as the result is fed back into the same variable, as IO::Glob does when it
// folds a glob's terms into one matcher. Str-valued variables are left for the
// match-time path, where they still interpolate literally.
// The `$var` atoms of a regex SOURCE, resolved against the current scope: a
// Regex value splices as a sub-pattern, anything else interpolates as literal
// text. Repeated until stable, because a spliced regex may name more of them.
// Shared by `~~` and by every builtin that compiles a raw pattern (`.split`).
// A `:P5`/`:Perl5` adverb among the leading `:adv ` tokens the lexer bakes into
// a regex literal — the whole pattern is Perl 5 syntax.
bool isP5Pattern(std::string_view pat) {
    size_t p = 0;
    while (p < pat.size() && pat[p] == ':') {
        size_t j = p + 1;
        if (j < pat.size() && pat[j] == '!') j++;
        size_t ns = j;
        while (j < pat.size() && ascii::isalnum((unsigned char)pat[j])) j++;
        if (j == ns) return false;
        const std::string_view name = pat.substr(ns, j - ns);
        if (j < pat.size() && pat[j] == '(') {
            int d = 0;
            while (j < pat.size()) { char c = pat[j++]; if (c == '(') d++; else if (c == ')' && --d == 0) break; }
        }
        if (j < pat.size() && pat[j] == ' ') j++;
        else if (j < pat.size()) return false;
        if (name == "P5" || name == "Perl5") return true;
        p = j;
    }
    return false;
}

// A `{ … }` inside a double-quoted atom is evaluated by the same pass as `$var`,
// so a pattern with no `$` in it still needs the pass: `/"x {NAME} y"/` over a
// constant was handed to the engine unevaluated and never matched (issue #138).
bool rxNeedsScalarPass(const std::string& pat) {
    if (pat.find('$') != std::string::npos) return true;
    size_t q = pat.find('"');
    return q != std::string::npos && pat.find('{', q + 1) != std::string::npos;
}

// How a regex VALUE goes into another regex's pattern. Same-flavour, its source
// pastes in, grouped so an alternation inside stays contained. ACROSS flavours it
// cannot: `[a-z]+` is a P5 character class and a Raku group over `a`, `-`, `z`,
// so the foreigner goes in as a marked splice (Regex::spliceOf) that the parser
// compiles with its own front-end. Both directions, one pair of functions —
// three copies of this rule had already drifted apart.
static std::string spliceRegexValue(const std::string& src) {   // …into a RAKU pattern
    if (isP5Pattern(src)) return Regex::spliceOf(src.substr(src.find(' ') + 1), true);
    // `<~~>` means "the pattern this is written in". Pasting the TEXT would make
    // it mean the HOST's pattern, so a self-recursive regex goes in as a marked
    // splice too — the parser compiles that with its own root and the recursion
    // stays inside it (`my $re = rx/ '(' <~~>* ')' /; "(())" ~~ /^$re$/`).
    // …and so does one with `<(` / `)>`: those mark the INNER match only, and
    // the splice drops them (`/ $re /` over "foobar" with `$re = / o <( o )> b /`
    // is "oob")
    if (src.find("<~~>") != std::string::npos || src.find("<(") != std::string::npos ||
        src.find(")>") != std::string::npos)
        return Regex::spliceOf(src, false);
    // One whose block may `make` is CALLED, as `<$re>` is: the value is the
    // inner match's, not the host's
    if (src.find('{') != std::string::npos && src.find("make") != std::string::npos)
        return Regex::subSpliceOf("", src, false);
    return "[ " + src + " ]";
}
static std::string spliceRegexValueFwd(const std::string& src) { return spliceRegexValue(src); }
static std::string spliceRegexValueP5(const std::string& src) { // …into a PERL 5 one
    return isP5Pattern(src) ? "(?:" + src.substr(src.find(' ') + 1) + ")"
                            : Regex::spliceOf(src, false);
}

// The regex SOURCE behind an interpolated value, for the ASSERTION forms `<$var>`
// and `<alias=$var>` — which COMPILE the value instead of matching it literally.
// A Regex hands over its own pattern text (with a `:P5` prefix peeled off; the
// flavour travels beside the source, not inside it); anything else, its Str.
static std::string rxSourceOf(const Value& v, bool& p5) {
    if (v.t == VT::Hash && (v.hashKind.empty() || v.hashKind == "Hash"))   // `<$h>` — reserved
        throw RakuError{Value::typeObj("X::Syntax::Reserved"), "The use of a hash as a regex assertion is reserved"};
    std::string src = v.t == VT::Regex ? v.s.copyText() : v.toStr();
    p5 = isP5Pattern(src);
    if (p5) src = src.substr(src.find(' ') + 1);
    return p5 ? src : rxKindAdverbs(v) + src;
}

// A declared `my regex/token/rule NAME` bound to a variable (`my $p = &NAME`)
// is the Callable its declaration made, not a Regex value, and `<$p>` and a
// bare `$p` read its `.Str` as the pattern: URL::Find's `<$protocol>`
// matched nothing, and so its finder found no URL. It stands for a Regex of
// the source it was declared with (regexRoutineSrc_), its kind's adverbs in
// front, which a subrule call or a splice keeps to the routine's own text.
bool Interpreter::regexRoutineAsRegex(const Value& v, Value& out) {
    if (v.t != VT::Code || !v.code() || !v.code()->ci().isRegexRoutine) return false;
    auto it = regexRoutineSrc_.find(v.code());
    if (it == regexRoutineSrc_.end()) return false;
    const std::string& k = it->second.second;
    out = Value::regex((k == "rule" ? ":r :s " : k == "token" ? ":r " : "") + it->second.first);
    return true;
}

// A STRING compiled as a pattern at run time (`<$x>`, `<{ '…' }>`) is data,
// not code: Rakudo compiles it in restricted mode, where anything that would
// RUN something — a `{…}` block or assertion, `:my`, `$( … )`, an
// interpolating string, a call with arguments, a `::( … )` dynamic name — is
// refused with X::SecurityPolicy::Eval rather than executed. A Regex value is
// code its author wrote and is never checked.
bool Interpreter::rxRestricted() {
    Value* p = tctx().cur ? tctx().cur->find("$?NO-MONKEY-SEE-NO-EVAL") : nullptr;
    return p && p->truthy();
}
static void rxRestrictedCheck(const std::string& src) {
    auto refuse = []() {
        throw RakuError{Value::typeObj("X::SecurityPolicy::Eval"), "Prohibited regex interpolation"};
    };
    char q = 0;
    for (size_t i = 0; i < src.size(); i++) {
        char c = src[i];
        if (c == '\\') { i++; continue; }
        if (q == '\'') { if (c == q) q = 0; continue; }
        if (q == '"') {
            if (c == '"') q = 0;
            else if (c == '$' || c == '@' || c == '%' || c == '&' || c == '{') refuse();
            continue;
        }
        if (c == '\'' || c == '"') { q = c; continue; }
        if (c == '{') refuse();
        if (c == '$' && i + 1 < src.size() && src[i + 1] == '(') refuse();
        // `<$x>` / `<@x>` would reinterpret a variable AGAIN — only one level is allowed
        if (c == '<' && i + 1 < src.size() && (src[i + 1] == '$' || src[i + 1] == '@')) refuse();
        // …and `<&name>` calls a routine of the caller's by name
        if (c == '<' && i + 1 < src.size() && src[i + 1] == '&') refuse();
        if (c == ':' && src.compare(i, 4, ":my ") == 0) refuse();
        if (c == ':' && i + 2 < src.size() && src[i + 1] == ':' && src[i + 2] == '(') refuse();
        if (c == '}') refuse();
        if (c == '<') {
            size_t j = i + 1;
            if (j < src.size() && (src[j] == '?' || src[j] == '!' || src[j] == '.')) j++;
            size_t b = j;
            bool call = false;
            while (j < src.size() && (ascii::isalnum((unsigned char)src[j]) || src[j] == '_' ||
                                      src[j] == '-' || src[j] == ':' || src[j] == '(')) {
                if (src[j] == '(') {   // `::( … )` inside a long name, or a call
                    call = true;
                    int d = 0;
                    for (; j < src.size(); j++) { if (src[j] == '(') d++; else if (src[j] == ')' && --d == 0) { j++; break; } }
                    continue;
                }
                j++;
            }
            // `<a::b=…>` — an alias cannot be a long name
            if (j < src.size() && src[j] == '=' && src.substr(b, j - b).find("::") != std::string::npos)
                throw RakuError{Value::typeObj("X::Syntax::Regex::Alias::LongName"),
                                "Can only alias to a short name (without '::')"};
            if (call && j > b) refuse();
        }
    }
}

// What a `<{ … }>` block answered, as the PATTERN it stands for. The value is
// read exactly as `<$var>` reads a variable: a Regex is its own source (flavour
// peeled off and carried as a flag), a Str is regex source, a List is an
// alternation of its elements read the same way, longest first as `<@arr>`
// orders its members. An undefined value and the null regex are ERRORS, as in
// Rakudo: `<{ %h{$k} }>` with no such key must not quietly turn into a
// zero-width match — that accident is what issue #81 reports.
// Compiled once per distinct (flags, source) and kept for the interpreter's
// life: the matcher holds the pointer for the rest of the match, possibly on
// another thread, so nothing is ever dropped. The map grows with the distinct
// sources a program produces (`(\w+) <{ $0 }>` compiles one per capture), the
// way an EVAL cache does.
const Regex* Interpreter::dynRegexFor(const Value& v, const std::string& flags) {
    if (Value r; regexRoutineAsRegex(v, r)) return dynRegexFor(r, flags);
    auto undefined = [](const Value& x) { return x.t == VT::Nil || x.t == VT::Any || x.t == VT::Type; };
    if (undefined(v))
        throw RakuError{Value::typeObj("X::AdHoc"),
                        "<{ … }> in a regex produced an undefined value, not a pattern"};
    std::string src;
    bool p5 = false;
    if (v.t == VT::Array && v.arr()) {
        std::vector<std::string> els;
        for (auto& e : *v.arr()) {
            if (undefined(e)) continue;
            bool ep5 = false;
            std::string es = e.t == VT::Regex && e.ext() ? closedRegexSource(e) : rxSourceOf(e, ep5);
            if (e.t == VT::Regex && e.ext()) { ep5 = isP5Pattern(es); if (ep5) es = es.substr(es.find(' ') + 1); }
            if (es.empty()) continue;
            els.push_back(ep5 ? Regex::spliceOf(es, true) : "[ " + es + " ]");
        }
        std::stable_sort(els.begin(), els.end(),
            [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
        for (size_t k = 0; k < els.size(); k++) { if (k) src += " | "; src += els[k]; }
    }
    else if (v.t == VT::Regex && v.ext()) {   // in the scope it closed over
        src = closedRegexSource(v);
        p5 = isP5Pattern(src);
        if (p5) src = src.substr(src.find(' ') + 1);
    }
    else src = rxSourceOf(v, p5);
    if (v.t == VT::Str && !p5 && rxRestricted()) rxRestrictedCheck(src);
    // a `$var` in the answered SOURCE names a variable of the match — a `:my`
    // declared earlier in it (`:my $a = 2; <{ '$a' }>`) — so it is read now,
    // as the pattern it stands in (a Regex value splices as one)
    if (v.t == VT::Str && !p5 && src.find('$') != std::string::npos && tctx().cur) src = interpRegexPattern(src);
    if (src.find_first_not_of(" \t\r\n") == std::string::npos)
        throw RakuError{Value::typeObj("X::Syntax::Regex::NullRegex"), "Null regex not allowed"};
    std::string f = flags;
    if (p5) f += '5';
    std::string key = f + '\x01' + src;
    std::lock_guard<std::mutex> lock(dynRxMutex_);
    auto it = dynRxCache_.find(key);
    if (it == dynRxCache_.end()) {
        it = dynRxCache_.emplace(key, std::make_shared<Regex>(src, f)).first;
        it->second->guest_ = true;
    }
    const Regex* re = it->second.get();
    return re->ok() && re->root() ? re : nullptr;
}

// :P5 interpolation — Perl semantics: `$var` splices its value as raw regex
// SOURCE (`my $r = '\d+'; m:P5/$r/` compiles the \d+). No quotemeta, no code
// braces, no single-quote spans; `\$`, `$` anchors and `$1` digits pass through.
std::string Interpreter::interpP5Pattern(const std::string& in) {
    if (in.find('$') == std::string::npos || !tctx().cur) return in;
    std::string out;
    for (size_t i = 0; i < in.size(); i++) {
        if (size_t sp = Regex::spliceSpan(in, i)) { out += in.substr(i, sp); i += sp - 1; continue; }
        if (in[i] == '\\' && i + 1 < in.size()) { out += in[i]; out += in[i + 1]; i++; continue; }
        if (in[i] == '$' && i + 1 < in.size() && (ascii::isalpha((unsigned char)in[i + 1]) || in[i + 1] == '_')) {
            size_t j = i + 1;
            while (j < in.size() && (ascii::isalnum((unsigned char)in[j]) || in[j] == '_')) j++;
            if (Value* v = tctx().cur->find("$" + in.substr(i + 1, j - i - 1))) {
                out += v->t == VT::Regex ? spliceRegexValueP5(v->s.copyText()) : v->toStr();
                i = j - 1;
                continue;
            }
        }
        out += in[i];
    }
    return out;
}
thread_local std::vector<RxTempSave> g_rxTemps;

std::string Interpreter::interpRegexPattern(const std::string& in) {
    std::string pat = in;
    // `:my $y = ' yack';` / `:constant $x = 'foo';` / `:our $o = …;` /
    // `:state $z++;` — a declaration inside the pattern. Its variable is what
    // the later `$y` atoms read, so each one runs NOW in a scope of its own
    // (state ones in a scope kept per pattern) and leaves the pattern text.
    std::shared_ptr<Env> declSaved;
    if (tctx().cur && pat.find(':') != std::string::npos) {
        std::string out; bool inSq = false; int braces = 0;
        for (size_t i = 0; i < pat.size(); i++) {
            char c = pat[i];
            if (c == '\\' && i + 1 < pat.size()) { out += c; out += pat[++i]; continue; }
            if (c == '{') braces++;
            else if (c == '}' && braces) braces--;
            else if (c == '\'' && !braces) inSq = !inSq;
            if (c == ':' && !inSq && !braces) {
                static const char* kw[] = {"my", "our", "constant", "state", "temp", "let"};
                std::string word;
                for (const char* k : kw) {
                    size_t L = std::strlen(k);
                    if (pat.compare(i + 1, L, k) == 0 && i + 1 + L < pat.size() &&
                        ascii::isspace((unsigned char)pat[i + 1 + L])) { word = k; break; }
                }
                if (!word.empty()) {
                    size_t b = i + 1 + word.size();
                    while (b < pat.size() && ascii::isspace((unsigned char)pat[b])) b++;
                    // `:my token SIGN { <[+-]> }` — a lexical rule for the rest of
                    // the pattern: registered as `my token` is, and taken out
                    if (word == "my") {
                        size_t kb = b, ke = b;
                        while (ke < pat.size() && ascii::isalpha((unsigned char)pat[ke])) ke++;
                        std::string kind = pat.substr(kb, ke - kb);
                        if ((kind == "token" || kind == "rule" || kind == "regex") &&
                            ke < pat.size() && ascii::isspace((unsigned char)pat[ke])) {
                            size_t nb = ke;
                            while (nb < pat.size() && ascii::isspace((unsigned char)pat[nb])) nb++;
                            size_t ne = nb;
                            while (ne < pat.size() && (ascii::isalnum((unsigned char)pat[ne]) || pat[ne] == '_' || pat[ne] == '-')) ne++;
                            size_t ob = ne;
                            while (ob < pat.size() && ascii::isspace((unsigned char)pat[ob])) ob++;
                            size_t e = ne > nb && ob < pat.size() && pat[ob] == '{' ? rxCodeBraceEnd(pat, ob) : 0;
                            if (e) {
                                std::string name = pat.substr(nb, ne - nb);
                                namedRegex_[name] = pat.substr(ob + 1, e - ob - 2);
                                namedRegexKind_[name] = kind;
                                if (!declSaved) {
                                    declSaved = tctx().cur;
                                    auto env = makeSlabShared<Env>(); env->parent = tctx().cur;
                                    tctx().cur = env;
                                }
                                i = e - 1;
                                continue;
                            }
                        }
                    }
                    // `:temp $a = 5;` / `:let $a = 5;` — assign the OUTER variable now,
                    // so a subrule reached later reads the new value; `:temp` puts it
                    // back when the whole match is over (RxTempGuard in regexMatch)
                    if (word == "temp" || word == "let") {
                        size_t e = (b < pat.size() && pat[b] == '$') ? rxDeclEnd(pat, b) : 0;
                        if (e) {
                            std::string body = pat.substr(b, e - 1 - b);
                            size_t ne = 1;
                            while (ne < body.size() && (ascii::isalnum((unsigned char)body[ne]) || body[ne] == '_' || body[ne] == '-')) ne++;
                            std::string var = body.substr(0, ne);
                            if (Value* slot = tctx().cur->find(var)) {
                                g_rxTemps.push_back({tctx().cur, var, *slot, word == "let"});
                                try { evalString(body); } catch (FeatureNotBuilt&) { throw; } catch (...) {}
                            }
                            if (!declSaved) {   // (the rewritten text is kept only with a decl scope)
                                declSaved = tctx().cur;
                                auto env = makeSlabShared<Env>(); env->parent = tctx().cur;
                                tctx().cur = env;
                            }
                            i = e - 1;
                            continue;
                        }
                    }
                    size_t e = (b < pat.size() && (pat[b] == '$' || pat[b] == '@' || pat[b] == '%'))
                                   ? rxDeclEnd(pat, b) : 0;
                    if (e) {
                        std::string body = pat.substr(b, e - 1 - b); // `$y = ' yack'` (no `;`)
                        size_t ne = 1;
                        while (ne < body.size() && (ascii::isalnum((unsigned char)body[ne]) || body[ne] == '_' || body[ne] == '-')) ne++;
                        std::string var = body.substr(0, ne);
                        if (!declSaved) {
                            declSaved = tctx().cur;
                            auto env = makeSlabShared<Env>(); env->parent = tctx().cur;
                            tctx().cur = env;
                        }
                        try {
                            if (word == "state") {
                                static thread_local std::map<std::string, std::shared_ptr<Env>> stateEnvs;
                                auto& se = stateEnvs[in + '\x01' + var];
                                if (!se) { se = makeSlabShared<Env>(); se->define(var, Value::any()); }
                                se->parent = tctx().cur;
                                auto sv = tctx().cur; tctx().cur = se;
                                try { evalString(body); } catch (...) { tctx().cur = sv; throw; }
                                tctx().cur = sv;
                                tctx().cur->define(var, *se->find(var));
                            }
                            else {
                                Value v = evalString(body.size() > ne ? "my " + body : "my " + body + " = Any");
                                (void)v;
                            }
                        } catch (FeatureNotBuilt&) { throw; } catch (...) {}
                        // a `my`/`our` declaration stays in the pattern too: it runs
                        // again at match time, where a `{ … }` block reads it
                        if (word == "my" || word == "our") out += pat.substr(i, e - i);
                        i = e - 1;
                        continue;
                    }
                }
            }
            out += c;
        }
        if (declSaved) pat = out;
    }
    struct DeclRestore { std::shared_ptr<Env>& cur; std::shared_ptr<Env> saved;
        ~DeclRestore() { if (saved) cur = saved; } } declRestore{tctx().cur, declSaved};
    // The source a `<$r>` / `<alias=$r>` calls. A regex VALUE reads its own
    // variables where it was written, as it does spliced bare (`/ $r /`): the
    // raw source left `sub g { my $x = 'abc'; rx/$x/ }` to look for $x here,
    // and `<$r>` over g() matched nothing.
    auto calleeSource = [this](const Value& v, bool& p5) {
        if (v.t != VT::Regex || !v.ext()) return rxSourceOf(v, p5);
        std::string s = closedRegexSource(v);
        p5 = isP5Pattern(s);
        if (p5) s = s.substr(s.find(' ') + 1);
        return s;
    };
    // A variable a code block of this pattern ASSIGNS (`{ $seen = ~$0 } '-'
    // $seen`) changes while the match runs: its atom is read when the match
    // comes to it (a VarMatch), not pasted beforehand with the value it had
    std::set<std::string> setInBlocks;
    if (pat.find('{') != std::string::npos)
        for (size_t i = 0; i < pat.size(); i++) {
            if (pat[i] == '\\') { i++; continue; }
            size_t e = pat[i] == '{' ? rxCodeBraceEnd(pat, i) : 0;
            if (!e) continue;
            for (size_t k = i + 1; k + 1 < e; k++) {
                if (pat[k] != '$' || !uniIdentCharAt(pat, k + 1, true)) continue;
                size_t ne = uniIdentEnd(pat, k + 1), m = ne;
                while (m < e && (pat[m] == ' ' || pat[m] == '\t')) m++;
                bool assigns = (m + 1 < e && (pat.compare(m, 2, "++") == 0 || pat.compare(m, 2, "--") == 0)) ||
                               (m < e && pat[m] == '=' && (m + 1 >= e || (pat[m + 1] != '=' && pat[m + 1] != '>' && pat[m + 1] != '~'))) ||
                               (m + 1 < e && std::strchr("~+-*/", pat[m]) && pat[m + 1] == '=' && (m + 2 >= e || pat[m + 2] != '='));
                if (k > i + 1 && (pat[k - 1] == '+' || pat[k - 1] == '-') && k > i + 2 && pat[k - 2] == pat[k - 1]) assigns = true;
                if (assigns) setInBlocks.insert(pat.substr(k, ne - k));
                k = ne - 1;
            }
            i = e - 1;
        }
    for (int pass = 0; pass < 8 && rxNeedsScalarPass(pat) && tctx().cur; pass++) {
        std::string out;
        bool inSq = false; // inside '…': a literal span — $vars do NOT interpolate there
        bool inDq = false; // inside "…": a qq span — $vars AND {…} interpolate
        int braces = 0;    // inside `{…}` / `<?{…}>` / `**{…}`: CODE, not pattern — a
                           // `$var` there is the block's own variable and must reach the
                           // block verbatim, or `{ $c = $¢ }` arrives as `1 = $¢`.
        for (size_t i = 0; i < pat.size(); i++) {
            // an already-spliced sub-pattern is opaque: its source is another
            // regex's text and must not be reread as this one's
            if (size_t sp = Regex::spliceSpan(pat, i)) { out += pat.substr(i, sp); i += sp - 1; continue; }
            // `:my $y = …;` is CODE to its `;` — its `$y` is the declaration itself
            if (pat[i] == ':' && !braces && !inSq && !inDq &&
                (pat.compare(i, 4, ":my ") == 0 || pat.compare(i, 5, ":our ") == 0)) {
                if (size_t e = rxDeclEnd(pat, i)) { out += pat.substr(i, e - i); i = e - 1; continue; }
            }
            if (pat[i] == '\\' && i + 1 < pat.size()) { out += pat[i]; out += pat[i + 1]; i++; continue; }
            // a character class: copy it through so a literal `{` or `"` inside
            // cannot open a false code span or quoted span (rxClassEnd)
            if (size_t e = pat[i] == '<' && !inDq ? rxClassEnd(pat, i) : 0) { out += pat.substr(i, e - i); i = e - 1; continue; }
            // inside a DOUBLE-quoted span, `{…}` is qq-interpolation, not a
            // code block: evaluate now and splice the Str (escaped for the
            // quoted-literal parser) — /"warning!{$nl}"/ is Test::Output's
            // spelling, and Rakudo matches it
            if (pat[i] == '"' && !braces && !inSq) { inDq = !inDq; out += pat[i]; continue; }
            if (inDq) {
                // (the block's end steps over its own quoted spans: `{'a}b'}`)
                if (size_t j = pat[i] == '{' ? rxCodeBraceEnd(pat, i) : 0) {
                    rxAppendQqText(out, evalString(pat.substr(i + 1, j - i - 2)).toStr());
                    i = j - 1;
                    continue;
                }
                // $vars fall through to the interpolation below, everything
                // else is literal text of the quoted span
                if (pat[i] != '$') { out += pat[i]; continue; }
            }
            // a block is CODE, copied whole: counting its braces one by one took
            // the `}` in `{ $x = '}'; say $y }` for its end, and then pasted $y's
            // value into the code
            if (pat[i] == '{' && !inSq) {
                if (size_t e = rxCodeBraceEnd(pat, i)) { out += pat.substr(i, e - i); i = e - 1; continue; }
                braces++; out += pat[i]; continue;
            }
            if (pat[i] == '}') { if (braces) braces--; out += pat[i]; continue; }
            if (pat[i] == '\'' && !braces && !inDq) { inSq = !inSq; out += pat[i]; continue; }
            if (inSq || braces) { out += pat[i]; continue; }
            // `<::( expr )>` — a SYMBOLIC subrule: the expression names the rule
            if (pat.compare(i, 4, "<::(") == 0) {
                int depth = 0;
                size_t j = i + 3;
                for (; j < pat.size(); j++) {
                    if (pat[j] == '(') depth++;
                    else if (pat[j] == ')' && --depth == 0) break;
                }
                if (depth == 0 && j + 1 < pat.size() && pat[j + 1] == '>') {
                    out += "<" + evalString(pat.substr(i + 4, j - i - 4)).toStr() + ">";
                    i = j + 1;
                    continue;
                }
            }
            // `<&name($t)>` / `<name($t, :n(2))>` / `<&name: $t>` — the
            // arguments are CODE, evaluated when the call is made: pasting
            // `$t`'s text there made `<&the($t)>` call a routine named by it
            if (pat[i] == '<' && !inDq) {
                size_t j = i + 1;
                {   // (an alias first: `<c=&the($t)>`)
                    size_t a = j;
                    while (a < pat.size() && (ascii::isalnum((unsigned char)pat[a]) || pat[a] == '_' || pat[a] == '-')) a++;
                    if (a > j && a + 1 < pat.size() && pat[a] == '=' && (pat[a + 1] == '&' || pat[a + 1] == '.' ||
                                                                         ascii::isalpha((unsigned char)pat[a + 1])))
                        j = a + 1;
                }
                if (j < pat.size() && (pat[j] == '.' || pat[j] == '&')) j++;
                if (j < pat.size() && pat[j] == '&') j++;
                const size_t nb = j;
                while (j < pat.size() && (ascii::isalnum((unsigned char)pat[j]) || pat[j] == '_' || pat[j] == '-' ||
                                          (pat[j] == ':' && j + 1 < pat.size() && pat[j + 1] == ':') ||
                                          (pat[j] == ':' && j > nb && pat[j - 1] == ':')))
                    j++;
                const bool colonForm = j > nb && j + 1 < pat.size() && pat[j] == ':' && ascii::isspace((unsigned char)pat[j + 1]);
                if (j > nb && j < pat.size() && (pat[j] == '(' || colonForm)) {
                    int depth = 0; char q = 0; size_t k = j;
                    for (; k < pat.size(); k++) {
                        char x = pat[k];
                        if (q) { if (x == '\\') k++; else if (x == q) q = 0; continue; }
                        if (x == '\'' || x == '"') q = x;
                        else if (x == '(') depth++;
                        else if (x == ')') depth--;
                        else if (x == '>' && depth <= 0) break;
                    }
                    if (k < pat.size()) { out += pat.substr(i, k - i + 1); i = k; continue; }
                }
            }
            // `$( … )` — an expression, matched as its Str. Only an IDENTIFIER
            // was interpolated here, so `$($x.bytes)` was left in the pattern
            // verbatim: the `$` then read as the end anchor and the parenthesis
            // as a group, and the match failed for reasons having nothing to do
            // with the value. It never errored — it just quietly matched
            // something else, which is the worst way for a pattern to be wrong.
            if (pat[i] == '$' && i + 1 < pat.size() && pat[i + 1] == '(') {
                int depth = 0;
                size_t j = i + 1;
                for (; j < pat.size(); j++) {
                    if (pat[j] == '(') depth++;
                    else if (pat[j] == ')' && --depth == 0) { j++; break; }
                }
                if (depth == 0) {
                    Value v = evalString(pat.substr(i, j - i));   // the whole `$( … )`
                    out += v.t != VT::Regex ? quoteMetaRx(v.toStr())
                         : rxBeingExpanded(v) ? rxSelfCallMark(v) : spliceRegexValue(closedRegexSource(v));
                    i = j - 1;
                    continue;
                }
            }
            // `$^name` (and `$:name`) is a PLACEHOLDER — the enclosing block binds it
            // under the bare name, so the twigil is skipped for the lookup.
            // IO::Glob builds its alternation regexes as `@alts.map({ rx/$base$^alt/ })`.
            size_t tw = (pat[i] == '$' && i + 2 < pat.size() && (pat[i + 1] == '^' || pat[i + 1] == ':' || pat[i + 1] == '*') &&
                         uniIdentCharAt(pat, i + 2, true)) ? 1 : 0;
            // …and `$*name` is a DYNAMIC variable, looked up by its full name
            const bool dynTw = tw && pat[i + 1] == '*';
            // …`$.name`, what the object's accessor answers
            if (pat[i] == '$' && pat.compare(i + 1, 1, ".") == 0 && Regex::varNameStart(pat, i)) tw = 1;
            const bool ownTw = tw && pat[i + 1] == '.';
            if (pat[i] == '$' && i + 1 + tw < pat.size() && !(i > 0 && pat[i - 1] == '@') &&   // `@$aref` is the array pass's
                uniIdentCharAt(pat, i + 1 + tw, true)) {
                // kebab-case names too: `-`/`'` + letter continues the identifier
                // (`/^ \\h* $comment-char /` — Text::Utils), as rxInterpArrays does;
                // and a name beyond ASCII is one name (`/$é/`)
                size_t j = rxVarNameEnd(pat, i + 1 + tw);
                if (!tw && !inDq && setInBlocks.count(pat.substr(i, j - i))) {
                    out += pat.substr(i, j - i); i = j - 1; continue;
                }
                Value held;
                Value* v = dynTw ? findDynamicLenient("$*" + pat.substr(i + 2, j - i - 2))
                                 : rxFindVar(*this, "$" + pat.substr(i + 1 + (ownTw ? 0 : tw), j - i - 1 - (ownTw ? 0 : tw)), held);
                Value vRx;   // (a `my token` held in it: regexRoutineAsRegex)
                if (v && v->t == VT::Code && regexRoutineAsRegex(*v, vRx)) v = &vRx;
                // a `$*name` nothing declares — and the pattern does not declare
                // either (`:my $*name`) — is X::Dynamic::NotFound when the regex
                // runs, as reading it anywhere else would be
                if (dynTw && !v && pat.find(":my") == std::string::npos &&
                    pat.find(":our") == std::string::npos && pat.find(":temp") == std::string::npos &&
                    pat.find(":let") == std::string::npos && !isBuiltinDynamic("$*" + pat.substr(i + 2, j - i - 2)))
                    dynNotFoundThrow("$*" + pat.substr(i + 2, j - i - 2));
                // POSITION decides the reading (issue #15): `<$p>` compiles the
                // string AS A REGEX, a bare `$p` matches it LITERALLY. The
                // assertion form is `<` immediately before and `>` right after
                // the variable — anything else keeps the literal meaning. In a
                // double-quoted span the angles are text: `"<$k>"` matches
                // `<abc>` (issue #188)
                bool inAngle = !inDq && rxOpensAngle(out) && j < pat.size() && pat[j] == '>';
                if (v && inAngle) {
                    out.pop_back();                 // drop the '<'
                    // A CALL, not a paste: the value matches in its own capture
                    // frame, so an inner `(…)` stays the callee's `$0` and never
                    // renumbers onto the host's — Rakudo discards it entirely for
                    // the unaliased form, since nothing names the sub-match.
                    // (A value already being expanded is called at match time.)
                    if (rxBeingExpanded(*v)) { out += rxSelfCallMark(*v); i = j; continue; }
                    bool vp5 = false;
                    std::string vsrc = calleeSource(*v, vp5);
                    if (v->t == VT::Str && !vp5 && rxRestricted()) rxRestrictedCheck(vsrc);
                    // A `$name` in that string is compiled HERE, so it names a
                    // variable of this scope, which must exist — Rakudo reports
                    // X::Undeclared for `$var = '$i'; /<$var>/` with no `$i`.
                    // (Code in the string may declare its own; that is left alone.)
                    if (v->t == VT::Str && !vp5 && vsrc.find('{') == std::string::npos &&
                        vsrc.find(":my") == std::string::npos && vsrc.find(":our") == std::string::npos) {
                        char q = 0;
                        for (size_t a = 0; a < vsrc.size(); a++) {
                            char c = vsrc[a];
                            if (c == '\\') { a++; continue; }
                            if (q) { if (c == q) q = 0; continue; }
                            if (c == '\'') { q = c; continue; }
                            if (c != '$' || a + 1 >= vsrc.size() ||
                                !(ascii::isalpha((unsigned char)vsrc[a + 1]) || vsrc[a + 1] == '_')) continue;
                            size_t e = a + 1;
                            while (e < vsrc.size() && (ascii::isalnum((unsigned char)vsrc[e]) || vsrc[e] == '_' ||
                                   (vsrc[e] == '-' && e + 1 < vsrc.size() && ascii::isalpha((unsigned char)vsrc[e + 1])))) e++;
                            std::string vn = "$" + vsrc.substr(a + 1, e - a - 1);
                            if (!tctx().cur->find(vn)) throwUndeclaredVar(vn);
                            a = e - 1;
                        }
                    }
                    out += Regex::subSpliceOf("", vsrc, vp5);
                    i = j;                          // skip the '>'
                    continue;
                }
                // `<alias=$var>` — the ALIASED assertion form: the value compiles
                // as a regex and its match captures under `alias`. Rewritten to the
                // equivalent named-capture group `$<alias>=[ … ]`. Without this the
                // `$var` fell through to the literal reading and left
                // `<alias=value>` — a call to an unknown subrule, which matched as
                // a zero-width no-op, i.e. ALWAYS. Sparrow6's whole check engine
                // sits on this spelling (`$data.comb(/<mymatch=$pattern>/,:match)`),
                // so every `regexp:` check-file line passed against any output.
                if (v && !inDq && j < pat.size() && pat[j] == '>' && !out.empty() && out.back() == '=') {
                    size_t b = out.size() - 1;      // the '='
                    size_t e = b;                   // scan the alias identifier leftwards
                    while (e > 0 && (ascii::isalnum((unsigned char)out[e - 1]) || out[e - 1] == '_' || out[e - 1] == '-')) e--;
                    if (e > 0 && e < b && out[e - 1] == '<') {
                        std::string alias = out.substr(e, b - e);
                        out.erase(e - 1);           // drop `<alias=`
                        // The aliased call captures the CALLEE's frame under
                        // `alias`. Rewriting it to `$<alias>=[ … ]` instead only
                        // grouped: the callee's `(\S+)` became the host's `$0` and
                        // `$<alias>` reported the whole span, so Sparrow6 read
                        // "ABCDCBA" where Rakudo reads "BCDCB".
                        if (rxBeingExpanded(*v)) { out += "[ $<" + alias + ">=" + rxSelfCallMark(*v) + " ]"; i = j; continue; }
                        bool vp5 = false;
                        std::string vsrc = calleeSource(*v, vp5);
                        out += Regex::subSpliceOf(alias, vsrc, vp5);
                        i = j;                      // skip the '>'
                        continue;
                    }
                }
                // A variable holding a REGEX splices as a sub-pattern, not as
                // literal text — `rx/$base$match/` composes two regexes, which is
                // how IO::Glob assembles a glob out of per-term matchers. Only a
                // Str value keeps the quote-it-literally reading.
                if (v && v->t == VT::Regex) {
                    out += rxBeingExpanded(*v) ? rxSelfCallMark(*v) : spliceRegexValue(closedRegexSource(*v));
                    i = j - 1;
                    continue;
                }
                if (v && v->t == VT::Hash)
                    throw RakuError{Value::typeObj("X::Syntax::Reserved"),
                                    "The use of hash variables in regexes is reserved"};
                // an undefined value matches nothing at all (Rakudo warns and
                // interpolates the empty string, but never matches with it)
                if (v && (v->t == VT::Any || v->t == VT::Nil || v->t == VT::Type)) {
                    out += "<!>"; i = j - 1; continue;
                }
                // a junction is an alternation of its eigenstates
                if (v && v->t == VT::Array && v->arr() &&
                    (v->enumName() == "any" || v->enumName() == "one")) {
                    out += "[ ";
                    for (size_t k = 0; k < v->arr()->size(); k++) {
                        if (k) out += " | ";
                        out += quoteMetaRx((*v->arr())[k].toStr());
                    }
                    out += " ]";
                    i = j - 1; continue;
                }
                if (v) {
                    // An ordinary variable's text is not part of the DECLARATIVE
                    // prefix an alternation ranks by — only a constant's is (its
                    // value exists when the regex is compiled): an empty `{}`
                    // ends the prefix where the variable begins
                    const std::string vname = "$" + pat.substr(i + 1 + tw, j - i - 1 - tw);
                    if (!inDq && pat.find('|') != std::string::npos && !constantNames_.count(vname)) out += "{}";
                    // the text is ONE atom: a quantifier after it (`$t+`,
                    // `$t ** 2`) repeats all of it, not its last character
                    const std::string txt = v->toStr();
                    const bool many = !inDq && txt.size() > 1 && graphemeCount(txt) > 1;
                    if (many) out += "[";
                    out += quoteMetaRx(txt);
                    if (many) out += "]";
                    i = j - 1; continue;
                }
            }
            out += pat[i];
        }
        if (out == pat) break;
        pat = out;
    }
    return pat;
}

std::string Interpreter::spliceRegexVars(const std::string& pat) {
    if (pat.find('$') == std::string::npos || !tctx().cur) return pat;
    std::string out;
    bool inSq = false, sawRegex = false;
    int braces = 0;
    for (size_t i = 0; i < pat.size(); i++) {
        char c = pat[i];
        if (c == '\\' && i + 1 < pat.size()) { out += c; out += pat[i + 1]; i++; continue; }
        if (c == '{') { braces++; out += c; continue; }
        if (c == '}') { if (braces) braces--; out += c; continue; }
        if (c == '\'' && !braces) { inSq = !inSq; out += c; continue; }
        if (inSq || braces) { out += c; continue; }
        size_t tw = (c == '$' && i + 2 < pat.size() && (pat[i + 1] == '^' || pat[i + 1] == ':') &&
                     uniIdentCharAt(pat, i + 2, true)) ? 1 : 0;
        if (c == '$' && i + 1 + tw < pat.size() && !(i > 0 && pat[i - 1] == '@') &&
            uniIdentCharAt(pat, i + 1 + tw, true)) {
            // kebab-case names continue through `-`/`'` + letter (same rule as above)
            size_t j = rxVarNameEnd(pat, i + 1 + tw);
            // `<$p>` is the assertion form: it already compiles the value as a
            // regex at match time, so leave it alone.
            bool inAngle = rxOpensAngle(out) && j < pat.size() && pat[j] == '>';
            Value held;
            Value* v = rxFindVar(*this, "$" + pat.substr(i + 1 + tw, j - i - 1 - tw), held); // `$^x` binds as `$x`
            if (v && !inAngle) {
                if (v->t == VT::Regex) {
                    // An `@array` atom inside the spliced value belongs to the
                    // scope that value was WRITTEN in. Pasting the source text
                    // alone would leave the name to be resolved HERE instead,
                    // where it usually does not exist — which is how
                    // Path::Finder's `{a,b}` and `[a-z]` matchers, built as
                    // `/@list/` inside a grammar action and then folded
                    // together by a `reduce`, came out matching nothing.
                    out += rxBeingExpanded(*v) ? rxSelfCallMark(*v) : spliceRegexValue(closedRegexSource(*v));
                    sawRegex = true;
                }
                else out += quoteMetaRx(v->toStr());
                i = j - 1;
                continue;
            }
        }
        out += c;
    }
    // Only a pattern that actually composes another REGEX is baked. Everything
    // else keeps the existing behaviour, where a `$var` atom is read at match
    // time — that is what a plain `rx/$word/` over a changing $word expects.
    return sawRegex ? out : pat;
}
// The `<NAME>` subrule resolver over the lexical `my regex/token/rule` table
// (and the qualified `<Grammar::rule>` form), built once and shared by every
// entry point that compiles a raw pattern — `~~` and the occurrence scanner
// behind subst/comb/split/match alike. It used to exist only on the `~~` path,
// so `$str.subst(&rule, …)` compiled `<name>` as an unknown assertion and
// matched it as zero-width: a pattern that matched perfectly under `~~`
// quietly matched nothing under .subst. `lexNames` and `useHooks` are the
// caller's and must outlive the resolver, which holds them by reference.
LexRegexLookup Interpreter::lexRegexLookup() {
    return [this](const std::string& name) -> std::shared_ptr<const Regex> {
        auto it = namedRegex_.find(name);
        // a body that reads a variable or an array is only known when it runs
        if (it == namedRegex_.end() || rxNeedsScalarPass(it->second) || it->second.find('@') != std::string::npos)
            return nullptr;
        const std::string& kind = namedRegexKind_.value(name);
        return compileRegexCached(it->second, kind == "rule" ? "sr" : kind == "token" ? "r" : "");
    };
}

void Interpreter::lexSubResolver(SubResolver& resolver, std::set<std::string>& lexNames,
                                 const GrammarHooks*& useHooks) {
    for (auto& kv : namedRegex_) lexNames.insert(kv.first);
    resolver = [&](const std::string& name, const std::string& subj, long pos, RxMatch& out) -> bool {
        if (name == "ws") { long p = pos; while (p < (long)subj.size() && ascii::isspace((unsigned char)subj[p])) p++; out.from = pos; out.to = p; out.matched = true; return true; }
        // `<Grammar::rule>` — a QUALIFIED rule reference inside a plain regex.
        // URI declares `subset Scheme of Str where /^ [ '' || <IETF::RFC_Grammar::URI::scheme> ] $/`,
        // and without this the name resolved to nothing, took the lenient
        // zero-width branch below, and the subset accepted only the empty string.
        {
            auto qs = name.rfind("::");
            if (qs != std::string::npos && qs > 0) {
                std::string gname = name.substr(0, qs), rname = name.substr(qs + 2);
                auto cit = classes_.find(gname);
                if (cit == classes_.end()) cit = classes_.find(resolveClassAlias(gname));
                // …and a package nothing declares is an error, not an empty match
                // (Rakudo refuses it while compiling)
                if (cit == classes_.end() && !(tctx().cur && tctx().cur->find(gname)))
                    throw RakuError{Value::typeObj("X::AdHoc"),
                                    "Could not locate compile-time value for symbol " + gname};
                if (cit != classes_.end() && cit->second && cit->second->findRule(rname)) {
                    Value m = grammarParse(cit->second.get(), subj.substr(pos),
                                           /*subparse=*/true, rname, Value());
                    if (!isDefined(m)) return false;
                    out.from = pos;
                    out.to = pos + (long)m.s.size();   // Match.s is the matched text
                    out.matched = true;
                    // Carry the rule's OWN captures back as spans. Returning only
                    // the extent threw away everything the rule matched inside —
                    // URI::Path reads `$path<segment>` / `$path<segment-nz>` off
                    // exactly this match to build its segment list, and without
                    // them every mutated path had one empty segment.
                    ParseNode root;
                    matchValueToNode(m, pos, root);
                    out.named = root.named; out.made = root.made;
                    if (root.kids) out.children = *root.kids;
                    if (root.listNames) out.listNames = root.listNames;
                    return true;
                }
            }
        }
        // `<&foo('a')>` / `<&foo: 'a'>` — a lexical regex WITH A SIGNATURE,
        // `my regex foo($s) { $s }`, is registered under its whole `foo($s)`
        // spelling: bind the call's arguments to its parameters in a scope of
        // their own, where the body's `$s` atoms read them, and match it there
        {
            size_t us = name.find('\x1f');
            const std::string base = us == std::string::npos ? name : name.substr(0, us);
            auto sit = namedRegex_.lower_bound(base + "(");
            if (!base.empty() && sit != namedRegex_.end() && sit->first.compare(0, base.size() + 1, base + "(") == 0) {
                // each parameter: its variable, whether it is NAMED (`:$n`), and
                // its default (`:$n = 1`), split on the signature's top-level commas
                struct RxParam { std::string var; bool named = false; std::string def; };
                std::vector<RxParam> params;
                const std::string& sig = sit->first;
                {
                    std::vector<std::string> parts; std::string cur; int depth = 0; char q = 0;
                    const size_t open = sig.find('(', base.size());
                    for (size_t k = open == std::string::npos ? sig.size() : open + 1; k < sig.size(); k++) {
                        char x = sig[k];
                        if (q) { cur += x; if (x == q) q = 0; continue; }
                        if (x == '\'' || x == '"') { q = x; cur += x; continue; }
                        if (x == '(' || x == '[' || x == '{') depth++;
                        if ((x == ')' || x == ']' || x == '}') && depth-- == 0) break;
                        if (x == ',' && depth == 0) { parts.push_back(cur); cur.clear(); continue; }
                        cur += x;
                    }
                    parts.push_back(cur);
                    for (auto& part : parts) {
                        size_t v = part.find_first_of("$@%");
                        if (v == std::string::npos) continue;
                        size_t e = v + 1;
                        while (e < part.size() && (ascii::isalnum((unsigned char)part[e]) || part[e] == '_' || part[e] == '-')) e++;
                        if (e == v + 1) continue;
                        RxParam rp; rp.var = part.substr(v, e - v);
                        rp.named = part.find(':') != std::string::npos && part.find(':') < v;
                        size_t eq = part.find('=', e);
                        if (eq != std::string::npos) rp.def = part.substr(eq + 1);
                        params.push_back(std::move(rp));
                    }
                }
                ValueList av;
                if (us != std::string::npos) {
                    const std::string src = "(" + name.substr(us + 1) + ",)";
                    Value l;
                    if (const RxCursor* at = rxReadsMatch(src) ? rxCursor() : nullptr) {
                        std::shared_ptr<std::string> orig;
                        RxCodeRun run{subj, orig, -1, {}};
                        l = runRxCode(run, src, {at->from, at->to, *at->named, *at->caps, &at->cc}, true);
                    }
                    else l = evalString(src);
                    if (l.arr()) av = *l.arr(); else av.push_back(l);
                }
                auto env = makeSlabShared<Env>(); env->parent = tctx().cur;
                // a Pair named for a named parameter binds it; the rest bind in order
                size_t ai = 0;
                std::vector<bool> used(av.size(), false);
                for (auto& rp : params) {
                    Value got; bool have = false;
                    if (rp.named) {
                        for (size_t k = 0; k < av.size(); k++)
                            if (!used[k] && av[k].t == VT::Pair && av[k].s == rp.var.substr(1)) {
                                got = av[k].pairVal() ? *av[k].pairVal() : Value::boolean(true);
                                have = true; used[k] = true; break;
                            }
                    } else {
                        while (ai < av.size() && used[ai]) ai++;
                        if (ai < av.size()) { got = av[ai]; have = true; used[ai] = true; ai++; }
                    }
                    if (!have && !rp.def.empty()) { got = evalString(rp.def); have = true; }
                    env->define(rp.var, have ? got : Value::any());
                }
                struct CurRestore { std::shared_ptr<Env>& cur; std::shared_ptr<Env> saved;
                    ~CurRestore() { cur = saved; } } curRestore{tctx().cur, tctx().cur};
                tctx().cur = env;
                const std::string& kind = namedRegexKind_.value(sig);
                std::string flags = kind == "rule" ? "sr" : kind == "token" ? "r" : "";
                auto sub = compileRegexCached(rxInterpArrays(interpRegexPattern(sit->second)), flags);
                return sub->matchAt(subj, pos, out, resolver, &lexNames, useHooks);
            }
        }
        auto it = namedRegex_.find(name);
        // An IMPORTED `token`/`rule`/`regex` is not in namedRegex_ — that map
        // holds what THIS unit declared, and an exported one arrives as a Regex
        // VALUE bound to `&name` in the importing scope. Without this it fell to
        // the lenient branch below and the subrule matched the EMPTY STRING:
        // `$line ~~ / ^ "1.2.3.4 - foo " <timefmt> … /` in Apache::LogFormat's
        // own test said True while matching sixteen characters and none of the
        // rest, which is a silent wrong answer rather than a refusal.
        if (it == namedRegex_.end() && tctx().cur) {
            if (Value* cv = tctx().cur->find("&" + name)) {
                std::string pat, kind;
                if (cv->t == VT::Regex) { pat = cv->s.str(); kind = cv->hashKind.str(); }
                else if (cv->t == VT::Code && cv->code()) {
                    auto rit = regexRoutineSrc_.find(cv->code());
                    if (rit != regexRoutineSrc_.end()) { pat = rit->second.first; kind = rit->second.second; }
                }
                if (!pat.empty()) {
                    const std::string f = kind == "rule" ? "sr"       // sigspace + ratchet
                                        : kind == "token" ? "r"        // ratchet
                                        : "";                          // backtracking
                    auto sub = compileRegexCached(rxInterpArrays(pat), f);
                    return sub->matchAt(subj, pos, out, resolver, &lexNames, useHooks);
                }
            }
        }
        // an unknown name stays a lenient zero-width match: Rakudo built-ins we lack
        // (`<commit>`, `<same>`) arrive here too, and a throw killed S05-mass/rx.t at
        // test 18 of 756 (Grand Review E, withdrawn; ledger L8 F27)
        // …but a name that is no built-in rule at all is a missing METHOD, as in
        // Rakudo: `/<nosuchrule>/` dies naming it
        if (it == namedRegex_.end()) {
            static const std::set<std::string> kLenient = {
                "commit", "same", "prior", "at", "cut", "fail", "null", "before", "after", "ww", "wb",
                "ident", "print", "graph", "blank", "cntrl", "punct", "xdigit", "upper", "lower", "alpha",
                "digit", "alnum", "space", "ws", "sym", "alpha-num", "longest", "LTM", "MATCH", "ACCEPTS",
                "WHAT", "WHO", "HOW", "WHICH", "Str", "Bool", "gist", "orig", "from", "to", "pos", "chars", "new"};
            bool plain = !name.empty() && ascii::isalpha((unsigned char)name[0]);
            for (char ch : name) if (!(ascii::isalnum((unsigned char)ch) || ch == '_' || ch == '-' || ch == '.')) plain = false;
            if (!kLenient.count(name) && plain && !tctx().cur->find("&" + name))
                throw RakuError{Value::typeObj("X::Method::NotFound"),
                                "No such method '" + name + "' for invocant of type 'Match'"};
            out.from = pos; out.to = pos; out.matched = true; return true;
        }
        const std::string& kind = namedRegexKind_.value(name);
        std::string flags = kind == "rule" ? "sr"       // rule:  sigspace + ratchet
                          : kind == "token" ? "r"        // token: ratchet (no backtracking)
                          : "";                          // regex: backtracking, no sigspace
        // …and an `@array` atom in the body is an alternation of its elements,
        // resolved when the subrule is REACHED (the array may have grown since
        // the declaration), exactly as for a regex matched directly.
        // …and a `$var` atom reads the variable as it is NOW (`my $a = 1;
        // my regex ma { $a $a }` matched through `<ma>` read nothing)
        auto sub = compileRegexCached(rxInterpArrays(rxNeedsScalarPass(it->second)
                                                         ? interpRegexPattern(it->second) : it->second), flags);
        // useHooks: a `my regex` body still runs its {…} blocks / <?{…}>
        return sub->matchAt(subj, pos, out, resolver, &lexNames, useHooks);
    };
}
// tr/from/to/ is Str.trans(from => to) with its adverbs (:d/:c/:s) passed
// along — Rakudo builds it the same way, so the replacement cycles and
// :delete/:complement/:squash all come from the one implementation. The
// pattern arrives as "\x01" + ":adv " … + raw.
std::string trApply(Interpreter& I, const std::string& subj, const std::string& pat,
                           const std::string& repl) {
    std::string from = pat.substr(1);
    ValueList args;
    std::vector<Value> advs;
    while (from.size() > 2 && from[0] == ':' && ascii::isalpha((unsigned char)from[1])) {
        size_t e = 1;
        while (e < from.size() && (ascii::isalnum((unsigned char)from[e]) || from[e] == '-')) e++;
        if (e >= from.size() || from[e] != ' ') break;
        std::string nm = from.substr(1, e - 1);
        Value p = Value::pair(nm, Value::boolean(true)); p.namedArg = true;
        advs.push_back(p);
        from = from.substr(e + 1);
    }
    auto unesc = [](const std::string& x) {
        std::string o;
        for (size_t i = 0; i < x.size(); i++) {
            if (x[i] == '\\' && i + 1 < x.size()) {
                char c = x[++i];
                if ((c == 'x' || c == 'o') && i + 1 < x.size()) { // \x20 / \o40 / \x[…]
                    bool br = x[i + 1] == '[';
                    size_t j = i + 1 + (br ? 1 : 0), st = j;
                    while (j < x.size() && (c == 'x' ? ascii::isxdigit((unsigned char)x[j]) : (x[j] >= '0' && x[j] <= '7'))) j++;
                    if (j > st) {
                        o += cpToUtf8((uint32_t)std::stoul(x.substr(st, j - st), nullptr, c == 'x' ? 16 : 8));
                        i = (br && j < x.size() && x[j] == ']') ? j : j - 1;
                        continue;
                    }
                }
                o += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
            } else o += x[i];
        }
        return o;
    };
    args.push_back(Value::pair(unesc(from), Value::str(unesc(repl))));
    for (auto& a : advs) args.push_back(a);
    return I.methodCall(Value::str(subj), "trans", args).toStr();
}

// ---- UTF-8 / grapheme helpers for :samemark / :ignoremark ----
static std::vector<uint32_t> smDecode(const std::string& s) {
    std::vector<uint32_t> out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i]; uint32_t cp; int n;
        if (c < 0x80) { cp = c; n = 1; }
        else if ((c >> 5) == 0x6) { cp = c & 0x1F; n = 2; }
        else if ((c >> 4) == 0xE) { cp = c & 0x0F; n = 3; }
        else if ((c >> 3) == 0x1E) { cp = c & 0x07; n = 4; }
        else { cp = c; n = 1; }
        for (int k = 1; k < n && i + k < s.size(); k++) cp = (cp << 6) | (s[i + k] & 0x3F);
        out.push_back(cp); i += n;
    }
    return out;
}
static std::string smEncode(uint32_t cp) {
    std::string r;
    if (cp < 0x80) r += (char)cp;
    else if (cp < 0x800) { r += (char)(0xC0 | (cp >> 6)); r += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { r += (char)(0xE0 | (cp >> 12)); r += (char)(0x80 | ((cp >> 6) & 0x3F)); r += (char)(0x80 | (cp & 0x3F)); }
    else { r += (char)(0xF0 | (cp >> 18)); r += (char)(0x80 | ((cp >> 12) & 0x3F)); r += (char)(0x80 | ((cp >> 6) & 0x3F)); r += (char)(0x80 | (cp & 0x3F)); }
    return r;
}
static uint32_t smLower(uint32_t c) {
    if (c < 128) return ascii::tolower((int)c);
    if ((c >= 0xC0 && c <= 0xDE && c != 0xD7) ) return c + 0x20; // Latin-1 uppercase block
    if ((c & 1) == 0 && ((c >= 0x100 && c <= 0x17F) || (c >= 0x1E00 && c <= 0x1EFF))) return c + 1; // Latin Ext-A/Additional even=upper
    return c;
}
static uint32_t smUpper(uint32_t c) {
    if (c < 128) return ascii::toupper((int)c);
    if ((c >= 0xE0 && c <= 0xFE && c != 0xF7)) return c - 0x20;
    if ((c & 1) == 1 && ((c >= 0x100 && c <= 0x17F) || (c >= 0x1E00 && c <= 0x1EFF))) return c - 1;
    return c;
}
// Grapheme-aligned case (:samecase) and/or combining-mark (:samemark) transfer:
// each replacement grapheme takes the case and/or the combining marks of the
// positionally aligned grapheme of the match; the last seen case carries on.
static std::string applyCaseMark(const std::string& orig, const std::string& repl, bool doCase, bool doMark) {
    using namespace rakupp;
    auto split = [](const std::vector<uint32_t>& cps) {
        std::vector<std::vector<uint32_t>> gs;
        for (size_t i = 0; i < cps.size();) {
            std::vector<uint32_t> g; g.push_back(cps[i++]);
            while (i < cps.size() && uniCombiningClass(cps[i]) != 0) g.push_back(cps[i++]);
            gs.push_back(g);
        }
        return gs;
    };
    auto og = split(smDecode(orig));
    struct GI { uint32_t base; bool hasCase, upper; std::vector<uint32_t> marks; };
    std::vector<GI> oi;
    for (auto& g : og) {
        auto nfd = uniNormalize(g, 0); GI gi{}; gi.base = nfd.empty() ? 0 : nfd[0];
        for (size_t k = 1; k < nfd.size(); k++) if (uniCombiningClass(nfd[k]) != 0) gi.marks.push_back(nfd[k]);
        gi.hasCase = smLower(gi.base) != smUpper(gi.base);
        gi.upper = gi.hasCase && gi.base == smUpper(gi.base);
        oi.push_back(gi);
    }
    auto rg = split(smDecode(repl));
    std::string out; bool lastUpper = false, haveLast = false;
    for (size_t i = 0; i < rg.size(); i++) {
        std::vector<uint32_t> g = rg[i];
        const GI* o = i < oi.size() ? &oi[i] : nullptr;
        if (doCase) {
            if (o && o->hasCase) { lastUpper = o->upper; haveLast = true; }
            if (haveLast) g[0] = lastUpper ? smUpper(g[0]) : smLower(g[0]);
        }
        // past the end of the match the LAST grapheme's marks carry on, as its case does
        const GI* om = o ? o : (oi.empty() ? nullptr : &oi.back());
        if (doMark && om) for (uint32_t mk : om->marks) g.push_back(mk);
        for (uint32_t cp : uniNormalize(g, 1)) out += smEncode(cp);
    }
    return out;
}
// …and under :sigspace WORD BY WORD: each word of the replacement aligns with
// the word of the match in its position (the last one past the end), so
// `s:mm:s/a+ o+/OOOOO UUU/` over "aääa öoöö" is "OÖÖOO ÜUÜ"
static std::string applyCaseMarkWords(const std::string& orig, const std::string& repl, bool doCase, bool doMark) {
    std::vector<std::string> ow;
    for (size_t i = 0; i < orig.size();) {
        while (i < orig.size() && ascii::isspace((unsigned char)orig[i])) i++;
        size_t b = i;
        while (i < orig.size() && !ascii::isspace((unsigned char)orig[i])) i++;
        if (i > b) ow.push_back(orig.substr(b, i - b));
    }
    if (ow.empty()) return applyCaseMark(orig, repl, doCase, doMark);
    std::string out; size_t wi = 0;
    for (size_t i = 0; i < repl.size();) {
        if (ascii::isspace((unsigned char)repl[i])) { out += repl[i++]; continue; }
        size_t b = i;
        while (i < repl.size() && !ascii::isspace((unsigned char)repl[i])) i++;
        out += applyCaseMark(ow[wi < ow.size() ? wi : ow.size() - 1], repl.substr(b, i - b), doCase, doMark);
        wi++;
    }
    return out;
}

// `:samecase` — each replacement character takes the case of the positionally
// aligned character of the match (`oO` → `au` gives `aU`); past the end of the
// match the LAST character decides. A source character with no case (a space,
// a digit) leaves the replacement character as it is — Rakudo's rule, so
// `"a b"` over `FOO` is `fOo`.
// It is `.samecase` with the match as the pattern, grapheme by grapheme in any
// script; a byte-wise ASCII pass left `s:ii/\w+/xyz/` over "e̲E̲" all lower.
std::string sameCase(const std::string& s, const std::string& pat);   // Builtins.cpp
static std::string applySamecase(const std::string& orig, const std::string& repl) {
    return sameCase(repl, orig);
}
// …and under `:sigspace` it works WORD by word: the n-th word of the
// replacement takes its case from the n-th word of the match (the last one
// once the match runs out of words), whitespace untouched.
static std::string applySamecaseWords(const std::string& orig, const std::string& repl) {
    std::vector<std::string> ow;
    for (size_t i = 0; i < orig.size(); ) {
        while (i < orig.size() && ascii::isspace((unsigned char)orig[i])) i++;
        size_t b = i;
        while (i < orig.size() && !ascii::isspace((unsigned char)orig[i])) i++;
        if (i > b) ow.push_back(orig.substr(b, i - b));
    }
    if (ow.empty()) return applySamecase(orig, repl);
    std::string out; size_t wn = 0;
    for (size_t i = 0; i < repl.size(); ) {
        if (ascii::isspace((unsigned char)repl[i])) { out += repl[i++]; continue; }
        size_t b = i;
        while (i < repl.size() && !ascii::isspace((unsigned char)repl[i])) i++;
        out += applySamecase(ow[wn < ow.size() ? wn : ow.size() - 1], repl.substr(b, i - b));
        wn++;
    }
    return out;
}

// `target ~~ s/pat/repl/` as one runtime call — mirrors the evalBinary SubstLit
// branch so native codegen can compile substitutions instead of bailing to bundle.
Value Interpreter::substApply(Value* target, const std::string& pattern, const std::string& repl, bool nonMut) {
    Value subj = target ? *target : Value::str("");
    if (isTrSubst(pattern)) { // tr/from/to/ — transliteration, returns a StrDistance
        std::string before = subj.toStr(), out = trApply(*this, before, pattern, repl);
        if (target && !nonMut) *target = Value::str(out);
        if (nonMut) return Value::str(out);
        Value sd = Value::makeHash(); sd.hashKind = "StrDistance";
        (*sd.hash())["before"] = Value::str(before);
        (*sd.hash())["after"] = Value::str(out);
        return sd;
    }
    long nsub = 0; ValueList noArgs; Value mres;
    std::string out = substSelect(subj.toStr(), pattern, nullptr, noArgs, nsub, false, &repl, &mres);
    if (nonMut) return Value::str(out); // S/// : return the new string, leave the target intact
    if (target) *target = Value::str(out);
    return mres;                        // s/// returns the Match / List of matches
}

// One capture's Match, WITH its own capture tree under it. A capture that
// matched through a subrule — or through a capture-scoping group, where
// `$<header>=( $<lang>=… )` puts `lang` inside `header` — carries nested
// captures, and a builder that keeps only its span answers Nil for
// `$<header><lang>`. Shared by every Match builder so they cannot disagree.
void Interpreter::matchValueToNode(const Value& mv, long offset, ParseNode& node) {
    node.from = offset + mv.rFrom();
    if (mv.pairVal()) node.made = rxMade(mv.pairValS());
    node.to   = offset + mv.rTo();
    // positional captures: one span each, and every occurrence of a list-valued one
    if (mv.arr()) {
        std::set<int> listed;
        std::map<int, std::vector<std::pair<long, long>>> reps;
        for (auto& p : *mv.arr()) {
            const Value* one = &p;
            if (p.t == VT::Array && p.arr()) {
                const int at = (int)node.caps.size();
                listed.insert(at);
                for (auto& e : *p.arr()) if (e.t == VT::Match) reps[at].push_back({offset + e.rFrom(), offset + e.rTo()});
                if (!p.arr()->empty()) one = &p.arr()->back();
            }
            if (one->t == VT::Match) node.caps.push_back({offset + one->rFrom(), offset + one->rTo()});
            else node.caps.push_back({-1, -1});
        }
        if (!listed.empty()) node.listCaps = std::make_shared<const std::set<int>>(std::move(listed));
        if (!reps.empty())
            node.capReps = std::make_shared<const std::map<int, std::vector<std::pair<long, long>>>>(std::move(reps));
    }
    if (!mv.hash()) return;
    auto kids = std::make_shared<ChildMap>();
    auto lists = std::make_shared<std::set<std::string>>();
    for (auto& kv : *mv.hash()) {
        auto addOne = [&](const Value& one) {
            if (one.t != VT::Match) return;
            ParseNode child; child.name = kv.first;
            matchValueToNode(one, offset, child);
            node.named[kv.first] = {child.from, child.to};
            (*kids)[kv.first].push_back(std::move(child));
        };
        if (kv.second.t == VT::Array && kv.second.arr()) {
            lists->insert(kv.first);          // a quantified capture stays a list
            for (auto& e : *kv.second.arr()) addOne(e);
        }
        else addOne(kv.second);
    }
    if (!kids->empty()) node.kids = kids;
    if (!lists->empty()) node.listNames = lists;
}

Value Interpreter::matchFromNode(const ParseNode& c, const std::string& subject,
                                 const std::shared_ptr<std::string>& orig, MatchMemo* memo,
                                 const FiredMatch* fired) {
    auto sub = [&](const ParseNode& n) -> Value {
        if (fired)
            if (const Value* done = (*fired)(n)) return *done;
        if (!memo || !n.kids) return matchFromNode(n, subject, orig, memo, fired);
        auto it = memo->find(n.kids.get());
        if (it != memo->end() && it->second.from == n.from && it->second.to == n.to) return it->second.v;
        Value v = matchFromNode(n, subject, orig, memo, fired);
        (*memo)[n.kids.get()] = {n.kids, n.from, n.to, v};
        return v;
    };
    Value cv = Value::matchVal(subject.substr(c.from, c.to - c.from), c.from, c.to);
    // `.orig`/.prematch/.postmatch read the WHOLE subject when the builder has
    // it to share; the callers that never did keep not doing it.
    if (orig) cv.extM() = orig;
    giveMade(cv, c.made);
    auto span = [&](long f, long t) {
        Value m = Value::matchVal(subject.substr(f, t - f), f, t);
        if (orig) m.extM() = orig;
        return m;
    };
    // The positional captures this one owns: a capture that captured something
    // itself was recorded as a child and is built from that record, so nesting
    // goes all the way down.
    std::map<int, const std::vector<ParseNode>*> capKids;
    if (c.kids) for (auto& ck : *c.kids)
        if (isPositionalKey(ck.first) && !ck.second.empty() && ck.second[0].capLocal >= 0)
            capKids[ck.second[0].capLocal] = &ck.second;
    for (size_t i = 0; i < c.caps.size(); i++) {
        auto kit = capKids.find((int)i);
        if (kit != capKids.end()) {
            const std::vector<ParseNode>& occ = *kit->second;
            if (occ.size() > 1 || (c.listCaps && c.listCaps->count((int)i))) {
                Value lst = Value::array();
                for (auto& o : occ) lst.arrRef().push_back(sub(o));
                cv.arrRef().push_back(lst);
            } else cv.arrRef().push_back(sub(occ[0]));
            continue;
        }
        if (c.listCaps && c.listCaps->count((int)i)) { // `( (a)+ )` — every occurrence
            Value lst = Value::array();
            if (c.capReps) {
                auto rit = c.capReps->find((int)i);
                if (rit != c.capReps->end())
                    for (auto& o : rit->second) lst.arrRef().push_back(span(o.first, o.second));
            }
            cv.arrRef().push_back(lst);
            continue;
        }
        auto& p = c.caps[i];
        cv.arrRef().push_back(p.first < 0 ? Value::nil() : span(p.first, p.second));
    }
    while (cv.arr() && !cv.arr()->empty() && cv.arr()->back().t == VT::Nil) cv.arrRef().pop_back();
    for (auto& nm : c.named)
        if (!c.kids || !c.kids->count(nm.first))
            cv.hashRef()[nm.first] = span(nm.second.first, nm.second.second);
    // an alias pair (ParseNode::aliasId) is one Match under two keys
    std::unordered_map<uint64_t, Value> aliasBuilt;
    auto child = [&](const ParseNode& g) -> Value {
        if (!g.aliasId) return sub(g);
        auto hit = aliasBuilt.find(g.aliasId);
        if (hit != aliasBuilt.end()) return hit->second;
        return aliasBuilt.emplace(g.aliasId, sub(g)).first->second;
    };
    if (c.kids) for (auto& ck : *c.kids) {
        if (isPositionalKey(ck.first)) continue;   // a NUMBER — presented above
        bool many = ck.second.size() > 1 || (c.listNames && c.listNames->count(ck.first));
        if (!many) { cv.hashRef()[ck.first] = child(ck.second[0]); continue; }
        Value a2 = Value::array();   // a quantified NAMED capture is an Array, as in Rakudo
        for (auto& g : ck.second) a2.arr()->push_back(child(g));
        cv.hashRef()[ck.first] = a2;
    }
    return cv;
}

// The byte offset of GRAPHEME `chars` (BuiltinsShared.h; a Str position counts
// graphemes: `"q\x[301]ab".contains("a", 2)` starts at the `b`).
// Every `m:c($pos)` and `:pos` asks this, so a tokenizer stepping through a
// string asked it once per token: walking every cluster from the front made the
// loop quadratic with a large constant (476G instructions for 20k tokens). An
// ASCII prefix with no CR is answered by its length; elsewhere an ASCII byte
// that an ASCII byte follows is one grapheme, and only the rest is walked.
Value Interpreter::freshCursor(std::shared_ptr<void> target, long long pos, bool search) {
    Value cur = Value::matchVal("", search ? -1 : (long)pos, (long)pos);
    cur.mdW().fresh = true;
    cur.extM() = target ? std::move(target) : std::make_shared<std::string>();
    return cur;
}

// The match is made in the WHOLE subject, never in the rest of it cut off at
// the cursor: `^`, `<<` and a lookbehind see what stands before the position.
Value Interpreter::callCursor(const Value& rx, const Value& cursor) {
    if (cursor.md() && cursor.md()->failed) return cursor;
    std::shared_ptr<void> subject = cursor.ext() ? cursor.ext() : std::make_shared<std::string>(cursor.s.copyText());
    const std::string& text = *std::static_pointer_cast<std::string>(subject);
    // (a match already made is searched on from its end)
    const bool search = !(cursor.md() && cursor.md()->fresh) || cursor.rFrom() < 0;
    const long long pos = std::max(0LL, methodCall(cursor, "pos", ValueList{}).toInt());
    const long long chars = subjectGraphemeOffset(subject, text.size());
    Value m;
    if (pos <= chars) m = regexMatch(text, (search ? ":c(" : ":p(") + std::to_string(pos) + ") " + std::string(rx.s.str()), &rx);
    // (no match may be a FALSE Match, not Nil: test the truth of it)
    const bool hit = m.t == VT::Match && m.truthy();
    // Rakudo's failed one: .pos is -3, and .from where the search gave up
    Value cur = hit ? Value::matchVal(m.s.copyText(), m.rFrom(), m.rTo())
                    : Value::matchVal("", (long)(search ? std::max(pos, chars) : pos), -3);
    cur.extM() = subject;
    cur.mdW().failed = !hit;
    cur.mdW().rx = std::make_shared<Value>(rx);
    return cur;
}

size_t graphemeToByte(const std::string& s, long long chars) {
    const size_t n = s.size();
    if (chars <= 0 || !n) return 0;
    const size_t want = (size_t)chars;
    const size_t lim = want < n ? want + 1 : n;   // (the byte after: no mark joins it)
    if (asciiRun(s, lim) == lim && !std::memchr(s.data(), '\r', want < n ? want : n)) return want < n ? want : n;
    size_t b = 0;
    for (long long k = 0; k < chars && b < n; k++) {
        const unsigned char c = (unsigned char)s[b];
        if (c < 0x80 && c != '\r' && (b + 1 == n || (unsigned char)s[b + 1] < 0x80)) { b++; continue; }
        b = uniClusterEndUtf8(s, b, n);
    }
    return b;
}

std::string Interpreter::substSelect(const std::string& subj, const std::string& pat,
                                     Value* replArg, ValueList& args, long& nsub, bool literal,
                                     const std::string* tmplRepl, Value* matchResult,
                                     const CowStr* subjCow) {
    nsub = 0;
    // Where the next search starts after a match. Normally past the match
    // (and at least one character on, so a zero-width match cannot spin);
    // under `:ov` one character past where it BEGAN, which is what makes the
    // matches overlap. One CHARACTER, not one byte — stepping into the middle
    // of a UTF-8 sequence would search from half a character.
    bool overlapFlag = false;
    auto advanceAfter = [&](long from, long to) -> long {
        if (!overlapFlag) return to > from ? to : to + 1;
        long base = from + 1;
        while (base < (long)subj.size() && ((unsigned char)subj[(size_t)base] & 0xC0) == 0x80) base++;
        return base;
    };
    bool global = false, samecase = false, samespace = false, samemark = false;
    bool icase = false, sigspace = false, ignoremark = false, p5 = false, ratchet = false;
    bool haveX = false, haveNth = false, haveStart = false, posAnchored = false;
    bool haveAs = false, overlap = false;
    // The REPLACEMENT's case/mark transfer goes word by word under :s and
    // :ss — a different question from whether the MATCH is sigspace. The
    // method form's `:ss` (`.subst-mutate(/c \s+ x/, 'Z P', :ss)`) matches the
    // Regex as it was compiled and only shapes the replacement; ss/// and
    // s:ss/// carry it in the pattern, where it makes the match sigspace too.
    bool wordByWord = false;
    Value xVal, nthVal, asVal; long startPos = 0;
    auto setAdverb = [&](const std::string& k, const Value& pv, bool inPattern) {
        // ordinal / count adverbs written as one token: :1st :2nd :3rd :5th, :2x
        if (k.size() >= 2 && ascii::isdigit((unsigned char)k[0])) {
            size_t d = 0; while (d < k.size() && ascii::isdigit((unsigned char)k[d])) d++;
            std::string suf = k.substr(d);
            long num = std::stol(k.substr(0, d));
            if (suf == "st" || suf == "nd" || suf == "rd" || suf == "th") { haveNth = true; nthVal = Value::integer(num); return; }
            if (suf == "x") { haveX = true; xVal = Value::integer(num); return; }
        }
        if ((k == "g" || k == "global") && pv.truthy()) global = true;
        else if (k == "x") { haveX = true; xVal = pv; }
        else if (k == "nth" || k == "st" || k == "nd" || k == "rd" || k == "th") { haveNth = true; nthVal = pv; }
        else if (k == "p" || k == "pos" || k == "c" || k == "continue") {
            haveStart = true;
            if (k == "p" || k == "pos") posAnchored = true;
            // a bare `:p` / `:c` starts where the `$/` in scope ended
            if (pv.t == VT::Bool) {
                startPos = 0;
                if (Value* mv = tctx().cur ? tctx().cur->findMagical("$/") : nullptr)
                    if (mv->t == VT::Match) startPos = mv->rTo();
            }
            else startPos = pv.toInt();
        }
        else if (k == "i" || k == "ignorecase") icase = true;
        else if (k == "samecase") samecase = true; // implies :i for regex only (applied below)
        else if (k == "ii") { samecase = true; icase = true; } // :ii always implies :i
        else if (k == "s" || k == "sigspace") { sigspace = true; wordByWord = true; }
        else if (k == "samespace" || k == "ss") { samespace = true; wordByWord = true; if (inPattern) sigspace = true; }
        else if (k == "samemark" || k == "mm") { samemark = true; ignoremark = true; } // :mm implies :m
        else if (k == "m" || k == "ignoremark") ignoremark = true;
        else if (k == "P5" || k == "Perl5") p5 = true; // s:P5/// — Perl 5 pattern syntax
        else if (k == "r" || k == "ratchet") ratchet = true; // a `token` or a `rule` given as the regex
        // `:as(Str)` coerces every match to that type — the match objects are
        // what was found, `:as` says what to hand back. Ignoring it silently
        // returned Match objects AND swallowed the `:g`/`:x` that came with
        // it, so `.match(/a/, :g, :as(Str))` answered one Match.
        else if (k == "as") { haveAs = true; asVal = pv; }
        // `:ov` — OVERLAPPING matches: the search resumes one character after
        // each match STARTS, not after it ends, so `/aa/` on "aaa" finds two.
        // It implies :g (there is nothing to overlap in a single match).
        else if ((k == "ov" || k == "overlap") && pv.truthy()) {
            // …on a MATCH only. Overlapping matches cannot be substituted —
            // the second one's text has already been replaced — so `s:ov///`
            // is refused rather than quietly corrupting the string
            // (S05-substitution/subst.t asserts the refusal).
            if (!matchResult)
                throw RakuError{Value::typeObj("X::Syntax::Regex::Adverb"),
                                "Adverb overlap not allowed on substitution"};
            overlap = true; overlapFlag = true; global = true;
        }
        else throw RakuError{Value::typeObj("X::Syntax::Regex::Adverb"), "Unrecognized regex adverb: :" + k};
    };
    for (auto& a : args)
        if (a.t == VT::Pair) setAdverb(a.s.copyText(), a.pairVal() ? *a.pairVal() : Value::boolean(true), false);
    // leading `:name` / `:name(arg)` adverbs baked into the pattern (s///, ss///)
    //
    // A LITERAL needle has none: `.subst(':ver<1.2>')` is asking for that text,
    // and reading its leading colon as an adverb either threw
    // ("Unrecognized regex adverb: :ver" — Identity::Utils' `without-ver`) or,
    // worse, silently consumed it — `.subst(':x')` stripped `:x` as the count
    // adverb, left an empty needle and substituted nothing at all.
    std::string realPat = pat;
    if (!literal) { size_t i = 0;
      while (i < realPat.size() && realPat[i] == ':') {
          size_t j = i + 1; std::string name;
          while (j < realPat.size() && ascii::isalnum((unsigned char)realPat[j])) name += realPat[j++];
          if (name.empty()) break;
          Value argv = Value::boolean(true);
          if (j < realPat.size() && realPat[j] == '(') {
              int d = 0; std::string arg;
              do { char c = realPat[j]; if (c == '(') d++; else if (c == ')') d--; arg += c; j++; } while (j < realPat.size() && d > 0);
              // the value of a match-mode adverb (:i, :m) must be a compile-time constant
              if ((name == "i" || name == "ignorecase" || name == "m" || name == "ignoremark")
                  && arg.find_first_of("$@%") != std::string::npos)
                  throw RakuError{Value::typeObj("X::Value::Dynamic"), "Value of :" + name + " must be known at compile time"};
              try { argv = evalString(arg); } catch (FeatureNotBuilt&) { throw; } catch (...) {}
          }
          while (j < realPat.size() && realPat[j] == ' ') j++;
          setAdverb(name, argv, true);
          i = j;
      }
      realPat = realPat.substr(i);
    }
    // A position counts CHARACTERS (graphemes) and the subject is UTF-8: the
    // searches below take a byte offset. Handing them the count unconverted
    // started the search early after any non-ASCII text, so `:c(N)` could
    // answer with a match beginning before N — and a `:c($m.to)` scan found
    // the same match forever. A position past the end matches nothing.
    // (asked of the string's own tables where the caller gave the string: the
    // walk from byte 0 made a `:pos` loop along a long string quadratic)
    const std::vector<uint32_t>* gi = nullptr;
    if (haveStart && subjCow && cowByteIsGraphemeIndex(*subjCow)) {
        if (startPos < 0) startPos = 0;
        if (startPos > (long)subj.size()) startPos = (long)subj.size() + 1;   // beyond the end: no match
    }
    else if (haveStart && subjCow && (gi = cowGraphemeIndex(*subjCow))) {
        if (startPos < 0) startPos = 0;
        const long chars = (long)gi->size() - 1;     // (the last entry is the end)
        startPos = startPos > chars ? (long)subj.size() + 1 : (long)(*gi)[(size_t)startPos];
    }
    else if (haveStart) {
        if (startPos < 0) startPos = 0;
        const size_t b = graphemeToByte(subj, startPos);
        if (b >= subj.size() && startPos > 0 && graphemeToByte(subj, startPos - 1) >= subj.size())
            startPos = (long)subj.size() + 1;           // beyond the last character: no match
        else startPos = (long)b;
    }
    if (samecase && !literal) icase = true; // :samecase implies :i for a regex, not a Str pattern
    if (!literal && realPat.empty())
        throw RakuError{Value::typeObj("X::Syntax::Regex::NullRegex"), "Null regex not allowed"};
    if (haveX) { // the :x count must be an Int, a Range, or Whatever
        VT t = xVal.t;
        if (!(t == VT::Int || t == VT::Num || t == VT::Rat || t == VT::Range || t == VT::Whatever || t == VT::Bool))
            throwTypedV("X::Str::Match::x", {{"got", xVal}},
                "in Str.match, got invalid value of type " + xVal.typeName() +
                " for :x, must be Int or Range");
        // `Inf` means "all", but NaN and -Inf are not counts at all: neither
        // can be turned into a number of matches to take, so they throw
        // rather than quietly answering the empty list.
        if (t == VT::Num || t == VT::Rat) {
            const double xn = xVal.toNum();
            if (std::isnan(xn) || (std::isinf(xn) && xn < 0))
                throw RakuError{Value::typeObj("X::AdHoc"),
                    "Cannot coerce " + xVal.gist() + " to an Int for :x"};
        }
    }
    if (!literal) {
        // interpolate scalar variables ($foo, $^a) into the regex as literal (quotemeta'd) text
        // A `{ … }` block (`<{ $p }>`, `<?{ $n > 1 }>`, `**{$n}`) is CODE that
        // reads its own variables when it runs, and a '…' span is literal text:
        // neither is pattern for this pass. Pasting the value in turned
        // `<{ $p }>` into `<{ b }>`, a call to a routine named b.
        // A double-quoted span is the exception: there `{ … }` is qq
        // interpolation, evaluated now and spliced in as text, as `~~` does
        // (interpRegexPattern) — `s/"{NAME}"/…/` left the block to an engine
        // that has no one to ask about it here, and replaced nothing.
        std::string ip;
        int braces = 0;
        bool inSq = false, inDq = false;
        for (size_t i = 0; i < realPat.size(); i++) {
            if (size_t sp = Regex::spliceSpan(realPat, i)) { ip += realPat.substr(i, sp); i += sp - 1; continue; }
            if (realPat[i] == '\\' && i + 1 < realPat.size()) { ip += realPat[i]; ip += realPat[i + 1]; i++; continue; }
            // a character class: a `{`, `'` or `"` inside it is a member (rxClassEnd)
            if (size_t e = !p5 && !inSq && !inDq && !braces && realPat[i] == '<' ? rxClassEnd(realPat, i) : 0) {
                ip += realPat.substr(i, e - i); i = e - 1; continue;
            }
            if (!p5) {
                if (realPat[i] == '"' && !inSq && !braces) { inDq = !inDq; ip += realPat[i]; continue; }
                if (inDq && realPat[i] == '{') {
                    if (size_t e = rxCodeBraceEnd(realPat, i)) {
                        rxAppendQqText(ip, evalString(realPat.substr(i + 1, e - i - 2)).toStr());
                        i = e - 1;
                        continue;
                    }
                }
                if (realPat[i] == '{' && !inSq && !inDq) {
                    // a block is CODE, copied whole (its strings may hold a `}`)
                    if (size_t e = rxCodeBraceEnd(realPat, i)) { ip += realPat.substr(i, e - i); i = e - 1; continue; }
                    braces++; ip += realPat[i]; continue;
                }
                if (realPat[i] == '}' && !inSq && !inDq) { if (braces) braces--; ip += realPat[i]; continue; }
                if (realPat[i] == '\'' && !braces && !inDq) { inSq = !inSq; ip += realPat[i]; continue; }
                if (inSq || braces) { ip += realPat[i]; continue; }
                // `$( … )`, an expression matched as its Str (or spliced, a Regex),
                // as `~~` reads it: left as written, s/$($h)/x/ replaced nothing
                if (!inDq && realPat[i] == '$' && i + 1 < realPat.size() && realPat[i + 1] == '(') {
                    int depth = 0; size_t j = i + 1;
                    for (; j < realPat.size(); j++)
                        if (realPat[j] == '(') depth++;
                        else if (realPat[j] == ')' && --depth == 0) { j++; break; }
                    if (depth == 0) {
                        Value v = evalString(realPat.substr(i, j - i));
                        ip += v.t != VT::Regex ? quoteMetaRx(v.toStr()) : spliceRegexValue(closedRegexSource(v));
                        i = j - 1; continue;
                    }
                }
            }
            if (realPat[i] == '$' && i + 1 < realPat.size()) {
                size_t j = i + 1;
                if (realPat[j] == '^' && j + 1 < realPat.size()) j++; // $^a is visible as $a
                const size_t at = j > i + 1 ? j : Regex::varNameStart(realPat, i);   // (`$*x`, `$.x`: the twigil is the name's)
                if (at && uniIdentCharAt(realPat, at, true)) {
                    const size_t e = rxVarNameEnd(realPat, at);
                    std::string nm = realPat.substr(j, e - j);
                    j = e;
                    Value held;
                    if (Value* v = rxFindVar(*this, "$" + nm, held)) {
                        // `<$x>` / `<alias=$x>` CALLS the value as a regex, as `~~`
                        // does (interpRegexPattern). Splicing `[ … ]` after the `<`
                        // made `<[ \d+ ]>`, a class that matched ONE character, so
                        // `s/<$rx>/X/` on "a 12" gave "a X2" (issue #303).
                        size_t cut = std::string::npos;
                        std::string alias;
                        if (!p5 && !inDq && j < realPat.size() && realPat[j] == '>' && !ip.empty()) {
                            if (rxOpensAngle(ip)) cut = ip.size() - 1;
                            else if (ip.back() == '=') {
                                size_t e = ip.size() - 1;
                                while (e > 0 && (ascii::isalnum((unsigned char)ip[e - 1]) || ip[e - 1] == '_' || ip[e - 1] == '-')) e--;
                                if (e > 0 && e < ip.size() - 1 && ip[e - 1] == '<') { alias = ip.substr(e, ip.size() - 1 - e); cut = e - 1; }
                            }
                        }
                        if (cut != std::string::npos) {
                            bool vp5 = false;
                            const bool closed = v->t == VT::Regex && v->ext();
                            std::string vsrc = closed ? closedRegexSource(*v) : rxSourceOf(*v, vp5);
                            if (closed && (vp5 = isP5Pattern(vsrc))) vsrc = vsrc.substr(vsrc.find(' ') + 1);
                            if (v->t == VT::Str && !vp5 && rxRestricted()) rxRestrictedCheck(vsrc);
                            ip.erase(cut);
                            ip += Regex::subSpliceOf(alias, vsrc, vp5);
                            i = j; continue;        // past the '>'
                        }
                        // A variable holding a REGEX is a sub-pattern, not text to
                        // quote: `s/^($token) \: //` (HTTP::Tinyish) matched the
                        // LITERAL "regex Regex" and so found no header name at all.
                        // The match path already spliced it; only this copy did not.
                        if (v->t == VT::Regex) {
                            ip += p5 ? spliceRegexValueP5(v->s.copyText()) : spliceRegexValue(v->s.copyText());
                            i = j - 1; continue;
                        }
                        // P5 pattern: Perl interpolates a variable as regex SOURCE,
                        // not as quoted literal text — splice it raw
                        if (p5) { ip += v->toStr(); i = j - 1; continue; }
                        // quoted as `~~` quotes it: whitespace (`s/ $W ** 2 /-/`
                        // matched EMPTY) and every ASCII punct — a `"` or `'`
                        // spliced bare opened a quote span (issue #237)
                        ip += quoteMetaRx(v->toStr());
                        i = j - 1; continue;
                    }
                }
            }
            ip += realPat[i];
        }
        realPat = ip;
        if (!p5) realPat = rxInterpArrays(realPat); // `/@alpha/` — element alternation (comb path)
    }
    // the pattern's own code runs as under `~~`
    std::shared_ptr<std::string> origStr;
    if (subjCow) origStr = sharedSubject(*subjCow);
    GrammarHooks ssHooks;
    RxCodeRun codeRun{subj, origStr, -1, {}};
    unsigned codeWants = literal ? 0 : rxCodeWants(realPat);
    if (!literal) for (auto& nr : namedRegex_) codeWants |= rxCodeWants(nr.second);
    if (codeWants) rxCodeHooks(ssHooks, codeWants, codeRun);
    const bool wantSsHooks = codeWants != 0;
    std::vector<RxMatch> matches;
    auto found = [&](const RxMatch& m) { matches.push_back(m); };
    // Only `:g`, `:x`, `:nth` (and `:ov`, which sets :g) select past the
    // first match. Without them the search stops there: collecting every
    // later match first made `.match(/…/, :pos($p))` cost the rest of the
    // string at each call, and a tokenizer built on it quadratic.
    const bool firstOnly = !global && !haveX && !haveNth;
    if (literal) {
        // plain string pattern: exact byte search (control chars, no regex metachars)
        std::string needle = realPat;
        if (icase) for (auto& c : needle) c = ascii::tolower((unsigned char)c);
        std::string hay = subj;
        if (icase) for (auto& c : hay) c = ascii::tolower((unsigned char)c);
        long pos = haveStart ? startPos : 0;
        // an EMPTY needle matches, zero-width, at every grapheme boundary —
        // the start and the end included (`"abc".match('', :g)` has four)
        if (needle.empty()) {
            const long n = (long)subj.size();
            for (long p = pos; p <= n; ) {
                RxMatch mm; mm.matched = true; mm.from = mm.to = p;
                matches.push_back(mm);
                if (p >= n || firstOnly) break;
                const long e = (long)uniClusterEndUtf8(subj, (size_t)p, (size_t)n);
                p = e > p ? e : p + 1;
            }
        }
        while (needle.size() && pos <= (long)hay.size()) {
            size_t f = graphemeFind(hay, needle, (size_t)pos);
            if (f == std::string::npos) break;
            RxMatch mm; mm.matched = true; mm.from = (long)f; mm.to = (long)f + (long)needle.size();
            matches.push_back(mm);
            if (firstOnly) break;
            pos = advanceAfter(mm.from, mm.to);
        }
    } else if (ignoremark) {
        // :m/:mm — fold subject & pattern to base characters (drop combining marks),
        // match on the folded text, then map matched ranges back to original coordinates.
        using namespace rakupp;
        auto nextGrapheme = [](const std::vector<uint32_t>& cps, size_t& i) {
            std::vector<uint32_t> g; g.push_back(cps[i++]);
            while (i < cps.size() && uniCombiningClass(cps[i]) != 0) g.push_back(cps[i++]);
            return g;
        };
        auto baseOf = [](const std::vector<uint32_t>& g) {
            std::string b; for (uint32_t cp : uniNormalize(g, 0)) if (uniCombiningClass(cp) == 0) b += smEncode(cp); return b;
        };
        std::vector<uint32_t> scps = smDecode(subj);
        std::string folded; std::vector<long> foldStart, origStart; long ob = 0;
        for (size_t i = 0; i < scps.size();) {
            foldStart.push_back((long)folded.size()); origStart.push_back(ob);
            std::string gtext; { auto g = nextGrapheme(scps, i);
                for (uint32_t cp : g) gtext += smEncode(cp); folded += baseOf(g); }
            ob += (long)gtext.size();
        }
        foldStart.push_back((long)folded.size()); origStart.push_back(ob);
        std::string fpat; { std::vector<uint32_t> pcps = smDecode(realPat);
            for (size_t i = 0; i < pcps.size();) fpat += baseOf(nextGrapheme(pcps, i)); }
        std::string flags = std::string(icase ? "i" : "") + (sigspace ? "s" : "") + (ratchet ? "r" : "") + (p5 ? "5" : "");
        std::shared_ptr<const Regex> reP = compileRegexCached(fpat, flags);
        const Regex& re = *reP;
        const GrammarHooks* useHooks = wantSsHooks ? &ssHooks : nullptr;
        if (!re.ok()) return subj;
        auto toOrig = [&](long fb) -> long {
            size_t idx = std::lower_bound(foldStart.begin(), foldStart.end(), fb) - foldStart.begin();
            return origStart[std::min(idx, origStart.size() - 1)];
        };
        // :c/:p start where asked: a position in the ORIGINAL text, mapped to
        // the folded one (issue #246: this searched from 0 every time, so a
        // `.match(:c)` walk over a `:m` regex found its last match forever)
        long pos = 0; RxMatch mm;
        if (haveStart) {
            size_t idx = std::lower_bound(origStart.begin(), origStart.end(), startPos) - origStart.begin();
            pos = idx < foldStart.size() ? foldStart[idx] : (long)folded.size() + 1;
        }
        while (pos >= 0 && pos <= (long)folded.size() && re.search(folded, pos, mm, nullptr, nullptr, useHooks)) {
            RxMatch om; om.matched = true; om.from = toOrig(mm.from); om.to = toOrig(mm.to); om.made = mm.made;
            found(om);
            if (firstOnly) break;
            pos = advanceAfter(mm.from, mm.to);
        }
    } else {
        std::string flags = std::string(icase ? "i" : "") + (sigspace ? "s" : "") + (ratchet ? "r" : "") + (p5 ? "5" : "");
        std::shared_ptr<const Regex> reP = compileRegexCached(realPat, flags);
        const Regex& re = *reP;
        const GrammarHooks* useHooks = wantSsHooks ? &ssHooks : nullptr;
        if (!re.ok()) return subj;
        // `<NAME>` in the pattern means a lexical `my regex NAME {…}` here just
        // as it does under `~~`; without the resolver those names compiled to
        // an unknown assertion and matched zero-width, so a pattern built from
        // named pieces matched under `~~` and not under .subst/.comb/.split.
        // Built only when the pattern can actually name one.
        std::set<std::string> lexNames;
        SubResolver resolver;
        if (!namedRegex_.empty() && realPat.find('<') != std::string::npos)
            lexSubResolver(resolver, lexNames, useHooks);
        const LexRegexLookup lexLookup = lexRegexLookup();
        LexRegexScope lexScope(lexNames.empty() ? nullptr : &lexLookup);
        long pos = haveStart ? startPos : 0; RxMatch mm;
        // `:p(n)` alone asks one question, whether the regex matches AT n:
        // a search would look for a match all the way to the end first, and
        // throw it away for starting somewhere else
        if (posAnchored && firstOnly) {
            if (pos >= 0 && pos <= (long)subj.size() &&
                re.matchAt(subj, pos, mm, resolver, lexNames.empty() ? nullptr : &lexNames, useHooks))
                found(mm);
            pos = -1;
        }
        while (pos >= 0 && pos <= (long)subj.size() &&
               re.search(subj, pos, mm, resolver, lexNames.empty() ? nullptr : &lexNames, useHooks)) {
            found(mm);
            if (firstOnly) break;
            pos = advanceAfter(mm.from, mm.to);
        }
    }
    // :p(n) anchors the FIRST match exactly at position n (`:c` merely searches from n).
    if (posAnchored && (matches.empty() || matches[0].from != startPos)) matches.clear();
    long total = (long)matches.size();
    // occurrence selection (1-based). :x count, :nth indices, :g all, else first.
    auto bounds = [&](const Value& v, long& lo, long& hi) {
        // `:x` reads a Range by its ENDPOINTS and ignores exclusivity, so
        // `2^..^4` asks for 2..4 — a quirk, but the one Rakudo has, and a
        // count is the kind of thing nobody writes an exclusive range for
        // on purpose (Str sheet ST-47).
        if (v.t == VT::Range) { lo = v.rFrom(); hi = v.rTo(); }
        else if (v.t == VT::Whatever || std::isinf(v.toNum())) { lo = 1; hi = total; }
        else { lo = hi = v.toInt(); }
    };
    std::set<long> sel;
    if (haveNth) {
        ValueList l;
        // The scalar forms name ONE match: `*` / Inf the last; a WhateverCode
        // counts from the end (`*-1` is the one before the last — the tail
        // index is |code(-1)|); any other Callable is CALLED, with no
        // arguments, for the index (`:st{1;}`), a value below 1 taking the
        // first. Each becomes a one-index list, so :x applies as it does to
        // an Int.
        const bool infNth = nthVal.isNumeric() && std::isinf(nthVal.toNum()) && nthVal.toNum() > 0;
        if (nthVal.t == VT::Whatever || infNth) {
            if (total >= 1) l.push_back(Value::integer(total));
        }
        else if (nthVal.t == VT::Code && nthVal.code()) {
            long idx;
            if (nthVal.code()->ci().isWhateverCode) {
                const long tail = std::labs((long)callCallable(nthVal, ValueList{Value::integer(-1)}).toInt());
                idx = tail >= 1 ? total - tail + 1 : 0;
            } else {
                idx = (long)callCallable(nthVal, ValueList{}).toInt();
                if (idx < 1) idx = 1;
            }
            if (idx >= 1 && idx <= total) l.push_back(Value::integer(idx));
        }
        else {
            // an ENDLESS index list (`:nth(2, 4 ... *)`) is read only as far as it can
            // matter: the indices rise, so no more than `total` of them can select
            Value nthList = endlessLazy(nthVal) ? methodCall(nthVal, "head", ValueList{Value::integer(total + 1)})
                                                : nthVal;
            forceLazy(nthList);
            l = (nthList.t == VT::Array && nthList.arr()) ? *nthList.arr() : nthList.flatten();
        }
        long xcap = total;
        if (haveX) { long lo, hi; bounds(xVal, lo, hi); xcap = hi; if ((long)l.size() < lo) l.clear(); }
        long cnt = 0, prev = 0;
        for (auto& v : l) { long i = v.toInt();
            if (i <= prev) throw RakuError{Value::typeObj("X::AdHoc"), "Attempt to fetch matches out of order with :nth"};
            prev = i;
            if (cnt >= xcap) break; if (i >= 1 && i <= total) { sel.insert(i); cnt++; } }
    } else if (haveX) {
        long lo, hi; bounds(xVal, lo, hi);
        long count = std::min(total, hi);
        if (count >= lo && count >= 1) for (long i = 1; i <= count; i++) sel.insert(i);
    } else if (!global && total >= 1) sel.insert(1);
    const bool every = global && !haveNth && !haveX;   // plain `:g`: all of them, and no list of which
    // Every Match reports the WHOLE subject as its .orig, exactly as the m//
    // path does (`mk`, above): only from/to say which part matched. This path —
    // which is what `.match(:g)`, `.comb(:match)` and every s/// adverb use —
    // built its Matches without it, so `.orig`, `.prematch` and `.postmatch`
    // answered the MATCHED TEXT instead of the subject, and `.from`/`.to` fell
    // through graphemeOff's no-subject branch and reported BYTE offsets. That
    // last one is correct by accident on ASCII and wrong on any string with a
    // multi-byte character, which is why it survived: `"— a — b — c".match(
    // /<[abc]>/, :g)` gives from = 4, 10, 16 where Rakudo gives 2, 6, 10.
    if (!origStr) origStr = std::make_shared<std::string>(subj);
    // (the one builder: a Match of `.match(:g)` has what a Match of `~~` has)
    auto build = [&](const RxMatch& mm) {
        return matchFromSearch(mm, subj, origStr);
    };
    auto interp = [&](const std::string& s, const Value& mv) -> std::string {
        std::string r;
        // `$0.uc()` in a replacement is a METHOD CALL, exactly as in any other
        // interpolating string — and, as there, only WITH parentheses (`$0.uc`
        // stays the capture followed by literal text). Without this the capture
        // interpolated and `.uc()` came out verbatim, so HTTP::Tiny's header
        // capitalisation emitted `h.uc()ost:` on the wire. The captures are
        // already bound in scope by bindCaps(), so the expression is simply
        // evaluated rather than re-implemented here.
        auto methodChain = [&](size_t start, size_t after) -> size_t {
            size_t j = after, last = after;
            while (j + 1 < s.size() && s[j] == '.' &&
                   (ascii::isalpha((unsigned char)s[j + 1]) || s[j + 1] == '_')) {
                size_t k = j + 1;
                while (k < s.size() && (ascii::isalnum((unsigned char)s[k]) || s[k] == '_' || s[k] == '-')) k++;
                if (k >= s.size() || s[k] != '(') break;   // no parens: not a call
                int depth = 0; size_t e = k;
                for (; e < s.size(); e++) {
                    if (s[e] == '(') depth++;
                    else if (s[e] == ')') { if (--depth == 0) { e++; break; } }
                }
                if (depth != 0) break;                     // unbalanced: leave it literal
                j = e; last = e;
            }
            return last > after ? last : start;             // start = "no chain found"
        };
        // where a run of postfix subscripts starting at `j` ends (`[…]`, `<…>`,
        // `{…}`, balanced), or `j` itself when there is none
        auto subscriptsEnd = [&](size_t j) -> size_t {
            while (j < s.size() && (s[j] == '[' || s[j] == '{' ||
                                    (s[j] == '<' && j + 1 < s.size() && s[j + 1] != ' ' && s[j + 1] != '='))) {
                char open = s[j], close = open == '[' ? ']' : open == '{' ? '}' : '>';
                int d = 0; size_t k = j;
                for (; k < s.size(); k++) { if (s[k] == open) d++; else if (s[k] == close && --d == 0) break; }
                if (k >= s.size()) break;
                j = k + 1;
            }
            return j;
        };
        for (size_t i = 0; i < s.size(); i++) {
            if (s[i] == '\\' && i + 1 < s.size()) {
                // the replacement side is qq-ish: decode the standard escapes
                // (s/$/\n/ appends a NEWLINE, not the letter n)
                char c = s[i + 1]; i++;
                // \x41 \x[41,42] hex, \o101 \o[…] octal, \c65 \c[NAME, 65]: one
                // character or a bracketed list, as in "…" (issue #236: the
                // backslash was dropped and `x41` came out as text)
                if (c == 'x' || c == 'o' || (c == 'c' && i + 1 < s.size() &&
                                             (s[i + 1] == '[' || ascii::isdigit((unsigned char)s[i + 1])))) {
                    int base = c == 'x' ? 16 : c == 'o' ? 8 : 10;
                    auto isd = [&](char ch) { return base == 16 ? ascii::isxdigit((unsigned char)ch)
                                                  : base == 8 ? (ch >= '0' && ch <= '7') : ascii::isdigit((unsigned char)ch); };
                    auto one = [&](std::string tok) {
                        size_t a = tok.find_first_not_of(" \t\r\n_"), b = tok.find_last_not_of(" \t\r\n");
                        if (a == std::string::npos) return;
                        tok = tok.substr(a, b - a + 1);
                        if (c != 'c' || ascii::isdigit((unsigned char)tok[0])) { r += cpToUtf8((uint32_t)strtol(tok.c_str(), nullptr, base)); return; }
                        int32_t cp = uniCharByName(tok);
                        if (cp < 0) { std::string up = tok; for (auto& ch : up) ch = (char)ascii::toupper((unsigned char)ch); cp = uniCharByName(up); }
                        if (cp >= 0) r += cpToUtf8((uint32_t)cp); else r += uniSeqByName(tok);
                    };
                    size_t j = i + 1;
                    if (j < s.size() && s[j] == '[') {
                        size_t close = s.find(']', j);
                        if (close != std::string::npos) {
                            std::string body = s.substr(j + 1, close - j - 1);
                            for (size_t p = 0;;) { size_t comma = body.find(',', p); one(body.substr(p, comma == std::string::npos ? std::string::npos : comma - p)); if (comma == std::string::npos) break; p = comma + 1; }
                            i = close; continue;
                        }
                    } else if (j < s.size() && isd(s[j])) {
                        size_t e = j; while (e < s.size() && isd(s[e])) e++;
                        one(s.substr(j, e - j)); i = e - 1; continue;
                    }
                }
                switch (c) {
                    case 'n': r += '\n'; break;
                    case 't': r += '\t'; break;
                    case 'r': r += '\r'; break;
                    case '0': r += '\0'; break;
                    case 'e': r += '\x1b'; break;
                    case 'a': r += '\a'; break;
                    case 'f': r += '\f'; break;
                    case 'b': r += '\b'; break;
                    default:  r += c;    break;
                }
                continue;
            }
            // `$0`, `$<name>` and `$/`: the match and its captures, each with the
            // subscripts and the `.method()` any interpolated variable takes
            // (`$0[1]`, `$<x><y>`, `$/[0].uc()`). Bare ones are read off the Match.
            if (s[i] == '$' && i + 1 < s.size()) {
                size_t j = i + 1;   // past the capture's name; i + 1: not a capture
                if (s[j] == '/') j++;
                else if (s[j] == '<') { const size_t c = s.find('>', j + 1); if (c != std::string::npos) j = c + 1; }
                else while (j < s.size() && ascii::isdigit((unsigned char)s[j])) j++;
                if (j > i + 1) {
                    const size_t k = subscriptsEnd(j), chain = methodChain(i, k), e = chain != i ? chain : k;
                    if (e > j) {
                        Value* slot = tctx().cur ? tctx().cur->find("$/") : nullptr;   // (a method's own `$/` too: it is this match for now)
                        Value saved; if (slot) { saved = *slot; *slot = mv; }
                        try { r += evalString(s.substr(i, e - i)).toStr(); }
                        catch (...) { if (slot) *slot = saved; throw; }
                        if (slot) *slot = saved;
                        i = e - 1; continue;
                    }
                    if (s[i + 1] == '/') r += mv.toStr();
                    else if (s[i + 1] == '<') {
                        const std::string nm = s.substr(i + 2, j - i - 3);
                        if (mv.hash()) { auto it = mv.hash()->find(nm); if (it != mv.hash()->end()) r += it->second.toStr(); }
                    }
                    else {
                        const size_t idx = (size_t)std::stol(s.substr(i + 1, j - i - 1));
                        if (mv.arr() && idx < mv.arr()->size()) r += (*mv.arr())[idx].toStr();
                    }
                    i = j - 1; continue;
                }
            }
            if (s[i] == '$' && i + 2 < s.size() && s[i + 1] == '^' && uniIdentCharAt(s, i + 2, true)) {
                size_t j = uniIdentEnd(s, i + 2, false); std::string nm = s.substr(i + 2, j - i - 2);
                if (Value* v = tctx().cur->find("$" + nm)) r += v->toStr(); // $^a placeholder (also visible as $a)
                i = j - 1; continue;
            }
            // `$.attr` / `$!attr` — an attribute, as in any interpolating string:
            // Air's Tabs fills its CSS with `s:g/'%ALIGN-MENU%'/$.align-menu/`,
            // which came out as the literal text `$.align-menu`
            if (s[i] == '$' && i + 2 < s.size() && (s[i + 1] == '.' || s[i + 1] == '!') &&
                uniIdentCharAt(s, i + 2, true)) {
                size_t j = uniIdentEnd(s, i + 2);
                size_t k = subscriptsEnd(j);
                size_t chainEnd = methodChain(i, k);
                size_t e = chainEnd != i ? chainEnd : k;
                r += evalString(s.substr(i, e - i)).toStr();
                i = e - 1; continue;
            }
            if (s[i] == '$' && i + 1 < s.size() && uniIdentCharAt(s, i + 1, true)) {
                // A hyphen or apostrophe CONTINUES an identifier when a letter
                // follows it, exactly as it does everywhere else in Raku.
                // Stopping at the hyphen made `s/$sep\n/$commit-sep/` interpolate
                // an undeclared `$commit` — the empty string — and leave `-sep` as
                // literal text, so Git::Log's record separator became the four
                // characters `-sep` and two commits came back glued into one.
                // A name beyond ASCII is one name too (`s/x/$ч/`).
                size_t j = rxVarNameEnd(s, i + 1); std::string nm = s.substr(i + 1, j - i - 1);   // (`$M::s` too)
                // …with its postfix subscripts, as in any interpolating string:
                // `s/.*/$t[1]/`, `$h<key>`, `$h{$k}`, chained, then `.method()`
                size_t k = subscriptsEnd(j);
                size_t chainEnd = methodChain(i, k);
                if (k > j || chainEnd != i) {
                    size_t e = chainEnd != i ? chainEnd : k;
                    try { r += evalString(s.substr(i, e - i)).toStr(); i = e - 1; continue; }
                    catch (FeatureNotBuilt&) { throw; }
                    catch (...) { }   // fall back to the bare variable
                }
                Value held;
                if (Value* v = rxFindVar(*this, "$" + nm, held)) r += v->toStr();
                i = j - 1; continue; // interpolate a scalar variable in the replacement
            }
            // `%h<key>` / `%h{$k}` — a hash interpolates only when subscripted
            if (s[i] == '%' && i + 1 < s.size() && uniIdentCharAt(s, i + 1, true)) {
                size_t j = rxVarNameEnd(s, i + 1);
                size_t k = subscriptsEnd(j);
                if (k > j) {
                    try { r += evalString(s.substr(i, k - i)).toStr(); i = k - 1; continue; }
                    catch (FeatureNotBuilt&) { throw; }
                    catch (...) { }
                }
            }
            if (s[i] == '@' && i + 1 < s.size() && uniIdentCharAt(s, i + 1, true)) {
                // the same name rule as `$name` above
                size_t j = rxVarNameEnd(s, i + 1); std::string nm = s.substr(i + 1, j - i - 1);
                Value held;
                Value* av = rxFindVar(*this, "@" + nm, held);
                // `@a.join(",")`, `@a[1].uc()`: a `.method()` after it, as the
                // `$name` arm above takes one (the array was joined, the call left as text)
                if (const size_t ch = methodChain(i, subscriptsEnd(j)); ch != i) {
                    try { r += evalString(s.substr(i, ch - i)).toStr(); i = ch - 1; continue; }
                    catch (FeatureNotBuilt&) { throw; }
                    catch (...) { }
                }
                // …and with neither nor a subscript it is text, as in any
                // interpolating string: `s/a/@b/` gives "@b", `s/a/@b[]/` the array
                if (!(j < s.size() && s[j] == '[')) { r += s.substr(i, j - i); i = j - 1; continue; }
                // `@arr[expr]` — a non-empty subscript indexes one element (captures
                // are already bound, so the subscript may use $0/$<name>).
                if (j < s.size() && s[j] == '[') {
                    int depth = 0; size_t k = j;
                    for (; k < s.size(); k++) { if (s[k] == '[') depth++; else if (s[k] == ']' && --depth == 0) break; }
                    std::string subx = s.substr(j + 1, k - j - 1);
                    size_t ws = subx.find_first_not_of(" \t");
                    if (k < s.size() && ws != std::string::npos) { // non-empty subscript
                        long idx = 0; try { idx = evalString(subx).toInt(); } catch (FeatureNotBuilt&) { throw; } catch (...) {}
                        if (Value* v = av) {
                            ValueList fl = v->flatten();
                            if (idx < 0) negIndexThrow(idx); // an interpolated Failure would die anyway
                            if (idx < (long)fl.size()) r += fl[idx].toStr();
                        }
                        i = k; continue;
                    }
                    if (k + 1 <= s.size()) j = k + 1; // empty `[]` zen slice → whole array
                }
                if (Value* v = av) { // interpolate an array (space-joined)
                    ValueList fl = v->flatten();
                    for (size_t k = 0; k < fl.size(); k++) { if (k) r += ' '; r += fl[k].toStr(); }
                }
                i = j - 1; continue;
            }
            r += s[i];
        }
        return r;
    };
    auto replFor = [&](const RxMatch& mm, const Value& matchV) -> std::string {
        std::string orig = subj.substr(mm.from, mm.to - mm.from);
        std::string r;
        auto bindCaps = [&]() { setMatchVar(matchV); };   // (`$0` is `$/[0]`: evalVarExpr)
        if (replArg && replArg->t == VT::Code) {
            bindCaps();
            // $_ may live in an OUTER scope: the restore ERASES our local shadow
            // rather than leave a stray `$_ = Any` (same rule as the `~~` path)
            TopicHold hold(*tctx().cur, matchV);
            r = callCallable(*replArg, ValueList{matchV}).toStr();
        } else if (tmplRepl) {
            // s/// replacement TEMPLATE: `{ code }` evaluated per match, else $N/$<name> interpolation
            std::string rt = *tmplRepl;
            size_t a = rt.find_first_not_of(" \t\n"), b = rt.find_last_not_of(" \t\n");
            std::string t = a == std::string::npos ? "" : rt.substr(a, b - a + 1);
            bindCaps();
            if (t.size() >= 2 && t.front() == '{' && t.back() == '}') {
                // a code replacement re-parsed here can't see caller-local custom infixes
                // (`s[…] fromplus= …`); on failure keep the original so it can't abort.
                // a PARSE failure keeps the text (caller-local custom infixes are
                // not visible to the re-parse — the original motive); anything
                // else — a `die`, a typed exception, control flow — propagates
                try { r = evalString(t.substr(1, t.size() - 2)).toStr(); }
                catch (RakuError& e) {
                    if (e.message.rfind("EVAL parse error", 0) == 0) r = orig; else throw;
                }
            } else r = interp(*tmplRepl, matchV);
        } else if (replArg) {
            r = replArg->toStr();
        }
        if (samespace) {
            // replace each whitespace run in r with the corresponding run in the match
            // (done first so grapheme positions line up for :samecase / :samemark)
            std::vector<std::string> ws;
            for (size_t i = 0; i < orig.size(); ) {
                if (ascii::isspace((unsigned char)orig[i])) { std::string w; while (i < orig.size() && ascii::isspace((unsigned char)orig[i])) w += orig[i++]; ws.push_back(w); }
                else i++;
            }
            std::string a; size_t wi = 0;
            for (size_t i = 0; i < r.size(); ) {
                if (ascii::isspace((unsigned char)r[i])) { while (i < r.size() && ascii::isspace((unsigned char)r[i])) i++; a += wi < ws.size() ? ws[wi++] : std::string(" "); }
                else a += r[i++];
            }
            r = a;
        }
        if (ignoremark) r = wordByWord ? applyCaseMarkWords(orig, r, samecase, true)
                                     : applyCaseMark(orig, r, samecase, true); // :m/:mm transfer marks (and case if :ii)
        else if (samecase) r = wordByWord ? applySamecaseWords(orig, r) : applySamecase(orig, r);
        return r;
    };
    std::string out; long last = 0, occ = 0;
    ValueList selMatches;
    // A caller that asked for the Matches and gave no replacement wants no
    // text back: `.match` was handed a copy of its subject and dropped it.
    const bool wantOut = !matchResult || replArg || tmplRepl;
    for (auto& mm : matches) {
        occ++;
        const bool chosen = every || sel.count(occ);
        if (!wantOut) { if (chosen) { nsub++; selMatches.push_back(build(mm)); } continue; }
        out.append(subj, (size_t)last, (size_t)(mm.from - last));
        // (one Match each: what a block `make`s on its `$/` is there in the caller's)
        if (chosen) {
            Value mv = build(mm); out += replFor(mm, mv); nsub++;
            if (replArg || tmplRepl)   // (`make` gave its value to the copy in `$/`, if that is still this match)
                if (const Value* now = matchVarSlot(); now && now->t == VT::Match && now->pairVal() && now->ext() == mv.ext() &&
                                                       now->rFrom() == mm.from && now->rTo() == mm.to) mv = *now;
            selMatches.push_back(std::move(mv));
        }
        else out.append(subj, (size_t)mm.from, (size_t)(mm.to - mm.from));
        last = mm.to;
    }
    if (wantOut) out.append(subj, (size_t)last, std::string::npos);
    // $/ / the s/// return value: no match → falsey Nil; :g/:nth-list → a List of
    // Matches; a SINGLE ordinal (:2nd, :nth(2)) yields the one Match even with :g.
    // (`.Str` = matched text, `+` of the :g List = count.)
    bool nthScalar = haveNth && !(nthVal.t == VT::Array || nthVal.t == VT::Range);
    Value result;
    // No match at all: a plain m// is Nil, but the MULTI-match adverbs answer with
    // an EMPTY LIST — `("abc" ~~ m:g/z/).elems` is 0 in Rakudo, and it was 1 here
    // because Nil was answering for every shape. Both are falsy, so only code that
    // counts or iterates the result could tell — which `.elems` does.
    if (haveAs && !selMatches.empty()) {
        const std::string want = asVal.t == VT::Type ? asVal.s.copyText() : asVal.typeName();
        for (auto& mv : selMatches) mv = coerceToType(mv, want);
    }
    if (selMatches.empty())
        result = (global || haveNth || haveX) ? Value::list(ValueList{}) : Value::nil();
    else if (nthScalar && selMatches.size() == 1) result = selMatches.back();
    else if (global || haveNth || haveX) { result = Value::list(std::move(selMatches)); } // multi-match adverbs → List
    else result = selMatches.back();
    if (!literal) setMatchVar(result); // a literal (string) .subst leaves $/ untouched
    if (matchResult) *matchResult = result;
    return out;
}

// The `*`-twigil dynamics live at one rule completion, hung on that rule's
// ParseNode as an opaque `shared_ptr<const void>` (Regex.h cannot see Value).
// Produced by hooks.captureDyn, consumed by `build`; both live in grammarParse
// below, so the cast back is local to this file.
using GrammarDynSnap = std::vector<std::pair<std::string, Value>>;

// While a rule's code runs, hang the match scope off the scope the rule was
// written in (grammarParse's RuleHomes) and put it back after. The match scope
// becomes a routine frame for the duration, with what it hung off before on
// the dynamic stack, so the caller's `$*` variables still reach the block.
struct RuleHomeSwap {
    Env* ms = nullptr;
    std::shared_ptr<Env> oldParent;
    DynStack* ds = nullptr;   // set when we pushed oldParent there
    bool oldRF = false, hadSlash = false;
    void enter(const std::vector<std::shared_ptr<Env>>& eff, int h, Env* matchScope, ExecContext& tc) {
        if (h <= 0 || h >= (int)eff.size() || !eff[h] || !matchScope || tc.cur.get() != matchScope) return;
        ms = matchScope;
        oldParent = ms->parent.sp();
        oldRF = ms->routineFrame;
        hadSlash = ms->localRaw("$/") != nullptr;
        ms->parent = eff[h];
        if (!oldRF) {
            ms->routineFrame = true; ms->madeBy = tc.threadTag;
            tc.dynStack.push_back(oldParent.get());
            ds = &tc.dynStack;
        }
    }
    ~RuleHomeSwap() {
        if (!ms) return;
        if (ds && !ds->empty() && ds->back() == oldParent.get()) ds->pop_back();
        if (!oldRF && !hadSlash) ms->undefine("$/");   // the block's `$/` lived here only while it ran
        ms->routineFrame = oldRF;
        ms->parent = oldParent;
    }
};

// From 6.e a FAILED .parse is a Failure carrying X::Syntax::Confused, not a bare
// Nil — 6.e gives grammars a base class whose parse reports where it stopped.
// .subparse keeps answering with what it managed to match.
Value Interpreter::grammarParseConfused(const std::string& input) {
    Value f = rakuppNewFailure();
    // where it stopped: the parse's high-water mark, as a
    // line, a position, and the text either side of it
    auto& d = grammarParseDiag();
    std::vector<std::string> cps;
    for (size_t i = 0; i < input.size();) {
        unsigned char c0 = (unsigned char)input[i];
        size_t l = c0 < 0x80 ? 1 : (c0 >> 5) == 6 ? 2 : (c0 >> 4) == 14 ? 3 : 4;
        cps.push_back(input.substr(i, l)); i += l;
    }
    long pos = d.valid ? d.pos : 0;
    if (pos > (long)cps.size()) pos = (long)cps.size();
    // a failure at the START of a line is reported at the end of the
    // line before it (the newline was what the grammar could not use)
    if (pos > 0 && pos <= (long)cps.size() && cps[pos - 1] == "\n") pos--;
    long line = 1, ls = 0;
    for (long i = 0; i < pos; i++) if (cps[i] == "\n") { line++; ls = i + 1; }
    std::string pre, post;
    for (long i = ls; i < pos; i++) pre += cps[i];
    for (long i = pos; i < (long)cps.size() && cps[i] != "\n"; i++) post += cps[i];
    if (post.empty()) post = "<EOL>";
    Value ex = makeTypedEx("X::Syntax::Confused",
        {{"line", Value::integer(line)}, {"pos", Value::integer(pos)},
         {"pre", Value::str(pre)}, {"post", Value::str(post)},
         {"reason", Value::str("unknown")}}, "Confused");
    (*f.hash())["exception"] = ex;
    (*f.hash())["message"]   = Value::str("Confused");
    return f;
}

// One level of a grammar Match: the positional and named captures of `pn`
// filed into `mv`, each child made by `build` (a rule's node) or `subMatch`
// (a bare span). grammarParse's build() fills every level as it goes; a lazy
// Match (matchForce, below) fills its own level when first asked.
template <class Sub, class Build>
static void fillMatchLevel(Value& mv, const ParseNode& pn, Sub&& subMatch, Build&& build) {
    // `<v=rule>` is ONE capture filed under two keys (ParseNode::aliasId):
    // build it once, fire its action once, and hand both keys the same Match.
    std::unordered_map<uint64_t, Value> aliasBuilt;
    auto buildRule = [&](const ParseNode& child) -> Value {
        if (!child.aliasId) return build(child);
        auto hit = aliasBuilt.find(child.aliasId);
        if (hit != aliasBuilt.end()) return hit->second;
        return aliasBuilt.emplace(child.aliasId, build(child)).first->second;
    };
    // Names captured INSIDE a positional group belong to that group's Match,
    // not to this one: `rule array { '{' ( <element> ','?)* '}' }` gives
    // `$0[i]<element>`, and `$/<element>` does not exist (Rakudo scopes a
    // capture to the group that encloses it). Publishing them here too put
    // an extra key in `.hash`, so `.values` answered one entry per element
    // PLUS a hoisted one — which is what DBDish::Pg walks to rebuild a
    // Postgres array literal, and it read every array as a single element.
    std::map<std::string, size_t> consumedByGroup;
    // A capture that captured something ITSELF was recorded as a child node,
    // and that record is what `$n` answers — nesting, rather than the span
    // alone, so `$0[0]` and `$0<name>` reach inside the group.
    std::map<int, const std::vector<ParseNode>*> capKids;
    if (pn.kids) for (auto& ck : *pn.kids)
        if (isPositionalKey(ck.first) && !ck.second.empty() && ck.second[0].capLocal >= 0)
            capKids[ck.second[0].capLocal] = &ck.second;
    for (size_t ci = 0; ci < pn.caps.size(); ci++) {
        auto kit = capKids.find((int)ci);
        if (kit != capKids.end()) {
            const std::vector<ParseNode>& occ = *kit->second;
            if (occ.size() > 1 || (pn.listCaps && pn.listCaps->count((int)ci))) {
                Value lst = Value::array(); lst.isList = true;
                for (auto& o : occ) lst.arr()->push_back(build(o));
                mv.arrRef().push_back(std::move(lst));
            } else mv.arrRef().push_back(build(occ[0]));
            continue;
        }
        // a positional capture under a repetition quantifier is an ARRAY of
        // every occurrence (`(...)+` → @$0), as in Rakudo — Cro::Uri's pchars
        // action concatenates `@$0` chunks to rebuild a path segment
        if (pn.listCaps && pn.listCaps->count((int)ci)) {
            Value lst = Value::array(); lst.isList = true;
            if (pn.capReps) {
                auto it = pn.capReps->find((int)ci);
                if (it != pn.capReps->end())
                    for (auto& o : it->second) {
                        Value om = subMatch(o.first, o.second);
                        // each occurrence carries the SUBRULE children whose
                        // spans nest inside it — Cro::Uri's query action reads
                        // `$_<pchars>` per occurrence of `( <pchars> | … )*`
                        if (pn.kids) for (auto& kv : *pn.kids) {
                            if (!kv.first.empty() && kv.first[0] == '\x01') continue; // internal keys
                            Value hits = Value::array(); hits.isList = true;
                            for (auto& child : kv.second)
                                // (an EMPTY capture where the occurrence ends came
                                // after it: `("XX")+ %% $<d>=<[a..z]>*`)
                                if (child.from >= o.first && child.to <= o.second &&
                                    !(child.from == child.to && child.from == o.second && o.second > o.first)) {
                                    consumedByGroup[kv.first]++;
                                    hits.arr()->push_back(child.name.empty()
                                        ? subMatch(child.from, child.to)
                                        : buildRule(child));
                                }
                            if (hits.arr()->size() == 1) om.hashRef()[kv.first] = (*hits.arr())[0];
                            else if (!hits.arr()->empty()) om.hashRef()[kv.first] = hits;
                        }
                        lst.arr()->push_back(std::move(om));
                    }
            }
            mv.arrRef().push_back(std::move(lst));
            continue;
        }
        auto& c = pn.caps[ci];
        if (c.first < 0) mv.arrRef().push_back(Value::nil());
        else mv.arrRef().push_back(subMatch(c.first, c.second));
    }
    for (auto& kv : pn.named)
        if (!pn.kids || !pn.kids->count(kv.first))
            mv.hashRef()[kv.first] = subMatch(kv.second.first, kv.second.second);
    // a leaf with no rule name is a plain $<x>=[…] capture: just its span, no actions
    auto buildChild = [&](const ParseNode& child) -> Value {
        if (child.name.empty())
            return subMatch(child.from, child.to);
        return buildRule(child);
    };
    if (pn.kids) for (auto& kv : *pn.kids) {
        if (isPositionalKey(kv.first)) continue;   // a NUMBER — presented above
        {   // wholly inside a positional group: it is the GROUP's capture, not ours
            auto cg = consumedByGroup.find(kv.first);
            if (cg != consumedByGroup.end() && cg->second >= kv.second.size()) continue;
        }
        // a name captured more than once ($<num> ... $<num>) collates into a list —
        // and a name under a quantifier (<item>+) is a list even with one occurrence
        bool asList = kv.second.size() > 1
                   || (pn.listNames && pn.listNames->count(kv.first));
        if (!asList) mv.hashRef()[kv.first] = buildChild(kv.second[0]);
        else {
            Value arr = Value::array();   // a quantified NAMED capture is an Array, as in Rakudo
            for (auto& child : kv.second) arr.arr()->push_back(buildChild(child));
            mv.hashRef()[kv.first] = arr;
        }
    }
    // a quantified capture that matched zero times is an empty list, not absent
    if (pn.listNames) for (auto& nm : *pn.listNames)
        if ((!pn.kids || !pn.kids->count(nm)) && !mv.hashRef().count(nm) &&
            !consumedByGroup.count(nm)) {
            Value arr = Value::array();   // a quantified NAMED capture is an Array, as in Rakudo
            mv.hashRef()[nm] = arr;
        }
}

// A lazy Match's parse: the finished tree and the subject, kept by every
// match of it that has not built its captures yet.
namespace {
struct MatchLazyCtx {
    ParseNode tree;
    std::shared_ptr<std::string> target;
};
std::mutex& matchForceMutex() { static std::mutex m; return m; }
Value lazySpan(const std::shared_ptr<MatchLazyCtx>& cx, const std::string& grammar, long f, long t) {
    Value m = Value::matchVal(cx->target->substr(f, t - f), f, t);
    m.extM() = cx->target;
    const_cast<MatchData*>(m.md())->grammar = grammar;
    return m;
}
Value lazyMatch(const std::shared_ptr<MatchLazyCtx>& cx, const std::string& grammar, const ParseNode& pn) {
    // nothing to put off: no captures of any kind
    if ((!pn.kids || pn.kids->empty()) && pn.caps.empty() && pn.named.empty() &&
        (!pn.listNames || pn.listNames->empty()))
        return lazySpan(cx, grammar, pn.from, pn.to);
    Value v; v.t = VT::Match; v.s = cx->target->substr(pn.from, pn.to - pn.from);
    ValueExt& x = v.xw(); x.rFrom = pn.from; x.rTo = pn.to;
    auto m = makePayload<MatchData>();
    m->grammar = grammar;
    m->lazyCtx = cx; m->lazyNode = &pn;
    m->pending.v.store(true, std::memory_order_release);
    v.setMatch(std::move(m));
    v.extM() = cx->target;
    return v;
}
}
void matchForce(MatchData& m) {
    std::lock_guard<std::mutex> lk(matchForceMutex());
    if (!m.pending.v.load(std::memory_order_acquire)) return;
    if (!m.lazyNode) {   // a bare span (grammarParse's subMatch): nothing to build, only to have
        m.pos = makePayload<ValueList>();
        m.named = makePayload<ValueMap>();
        m.pending.v.store(false, std::memory_order_release);
        return;
    }
    auto cx = std::static_pointer_cast<MatchLazyCtx>(m.lazyCtx);
    const ParseNode& pn = *static_cast<const ParseNode*>(m.lazyNode);
    const std::string grammar = m.grammar;   // as stamped by now, or not at all
    Value mv = Value::matchVal("", pn.from, pn.to);
    fillMatchLevel(mv, pn,
        [&](long f, long t) { return lazySpan(cx, grammar, f, t); },
        [&](const ParseNode& child) { return lazyMatch(cx, grammar, child); });
    m.pos = mv.md()->pos;
    m.named = mv.md()->named;
    m.pending.v.store(false, std::memory_order_release);
    m.lazyCtx.reset(); m.lazyNode = nullptr;
}

Value Interpreter::grammarParse(ClassInfo* g, const std::string& input, bool subparse,
                                const std::string& startRule, Value actions,
                                const ValueList* ruleArgs, long startPos, long* consumedEnd) {
    bool haveActions = (actions.t == VT::Object || actions.t == VT::Type);
    ClassInfo* actCls = nullptr;
    if (actions.t == VT::Object && actions.obj()) actCls = actions.obj()->cls.get();
    else if (actions.t == VT::Type) { auto it = classes_.find(actions.s); if (it != classes_.end()) actCls = it->second.get(); }

    // Resolve the action method for a rule name ONCE per parse: build() asks
    // for every node of the tree (twice, for actualRule + name), and the class
    // chain walk plus the guillemet normalisation showed up in the grammar-json
    // profile. The grammar and actions object are fixed for the parse, so a
    // per-parse cache (negative entries included) is exact.
    auto actMethodCache = std::make_shared<std::unordered_map<std::string, Value*>>();
    auto resolveAction = [actCls, actMethodCache](const std::string& name) -> Value* {
        auto hit = actMethodCache->find(name);
        if (hit != actMethodCache->end()) return hit->second;
        Value* method = actCls ? actCls->findMethod(name) : nullptr;
        if (!method && actCls) {
            // A `:sym«baz»` candidate is acted on by `method X:sym<baz>` — normalise the
            // guillemet sym to the canonical angle form and retry.
            auto g = name.find(":sym\xC2\xAB");
            if (g != std::string::npos) { auto e = name.find("\xC2\xBB", g + 6);
                if (e != std::string::npos) method = actCls->findMethod(name.substr(0, g) + ":sym<" + name.substr(g + 6, e - (g + 6)) + ">" + name.substr(e + 2)); }
        }
        (*actMethodCache)[name] = method;
        return method;
    };

    // run the actions method for `name` (if any) on a freshly built Match, setting .made
    // An actions class with a FALLBACK has an action for every rule: FALLBACK(name, $/),
    // as Rakudo calls it (rakudo#2059)
    Value* fallbackAct = actCls ? actCls->findMethod("FALLBACK") : nullptr;
    auto runAction = [&](const std::string& name, Value& mv) -> bool {
        if (!haveActions || !actCls) return false;
        Value* method = resolveAction(name);
        if (!method && !fallbackAct) return false;
        if (g) stampMatchGrammar(mv, g->name);   // an action's $/ is a G too
        tctx().makeTargets.push_back(&mv);
        try { if (method) invokeMethod(*method, actions, {mv}); else invokeMethod(*fallbackAct, actions, {Value::str(name), mv}); }
        catch (RakuError& e) { if (std::getenv("RAKUPP_ACTTRACE")) std::cerr << "[ACT] " << name << " threw: " << e.message << "\n"; tctx().makeTargets.pop_back(); throw; }
        catch (...) { tctx().makeTargets.pop_back(); throw; }
        tctx().makeTargets.pop_back();
        return true;
    };

    // Gather every rule (walking the inheritance chain; child overrides parent)
    // into a backtrackable GrammarMatcher.
    // The rules are the grammar's, shared with its other parses and const;
    // everything below this line belongs to this parse alone.
    const std::shared_ptr<const GrammarTable> table = grammarTableFor(g, namedRegex_, namedRegexKind_);
    GrammarMatcher gm(table);
    // A token composed in from a role runs its code in the role's scope
    // (GrammarTable::homes): `<?{ is-fuzzy-match(…) }>` names a sub the role's
    // FILE imported, which the grammar's file may never have seen (DSL::Shared's
    // roles). `eff` is what the match scope hangs off while such a rule's code
    // runs, filled in once the parse's own home is known; null where nothing
    // has to change.
    struct RuleHomes {
        std::vector<std::shared_ptr<Env>> eff;
        Env* matchScope = nullptr;
        bool any = false; // some rule needs a swap
    };
    auto homes = std::make_shared<RuleHomes>();

    // Wire the match-time interpreter hooks. Embedded Raku (`<?{…}>` assertions,
    // `:my`/`{…}` side-effects, `$var` atoms, `** {…}` bounds) is parsed once (cached)
    // and evaluated against the live interpreter scope, with $/ bound to input[from..to].
    // (kept from parse to parse, when it can be: keptRuleCode)
    struct RuleCode { std::shared_ptr<Program> prog; CodeFacts facts; };
    auto codeCache = std::make_shared<std::map<std::string, RuleCode>>();
    auto states = std::make_shared<RxStates>();
    auto parseCode = [this, codeCache](const std::string& code) -> RuleCode {
        RuleCode rc;
        if ((rc.prog = keptRuleCode(code, rc.facts))) return rc;
        // (it sees the program's operators: `{ make 1 + 2 avg 4 }`)
        const std::string ops = ruleOpsKey(code), key = ops.empty() ? code : code + '\0' + ops;
        auto it = codeCache->find(key);
        if (it != codeCache->end()) return it->second;
        auto prog = std::make_shared<Program>();
        // FeatureNotBuilt must escape: under --slim=-eval the Lexer IS the
        // stub, and caching nullptr here would turn every code block into a
        // silent permanent no-op (measured). Ordinary parse trouble stays
        // lenient, as before.
        try {
            Lexer lx(code);
            if (!ops.empty()) noteScopeOps(*this, lx);
            Parser ps(lx.tokenize());
            if (!ops.empty()) seedScopeOps(*this, ps, /*routines=*/false);
            *prog = ps.parseProgram();
        }
        catch (FeatureNotBuilt&) { throw; }
        catch (...) { (*codeCache)[key] = rc; return rc; }
        { std::unique_lock<std::mutex> kl(sharedMut_, std::defer_lock); if (parallelMode_) kl.lock(); keptPrograms_.push_back(prog); }
        keepRuleCode(code, rc.facts, prog);
        rc.prog = prog;
        (*codeCache)[key] = rc;
        return rc;
    };
    // Every Match this parse hands out — the finished tree, the `$/` a code
    // block sees mid-match, a subrule's Cursor — shares ONE copy of the whole
    // subject, so a submatch's `.orig`/`.target`/`.prematch`/`.postmatch`
    // read the string being parsed, not just its own span (issue #99: an
    // action computing a line number from `$/.orig.substr(0, $/.from)` got
    // it relative to the enclosing match).
    auto targetStr = std::make_shared<std::string>(input);
    // Its capture list and map are made when first asked for (matchForce): most
    // nodes of a parse are leaves — a string's characters, a number — and two
    // allocations each, never read, were a good part of what a Match cost.
    auto subMatch = [&input, targetStr](long f, long t) {
        Value v; v.t = VT::Match; v.s = input.substr(f, t - f);
        ValueExt& x = v.xw(); x.rFrom = f; x.rTo = t;
        auto m = makePayload<MatchData>();
        m->pending.v.store(true, std::memory_order_release);
        v.setMatch(std::move(m));
        v.extM() = targetStr;
        return v;
    };
    // Inline `{ make … }` blocks in a token run during matching; their made value is
    // recorded here by span and applied to the node in build().
    auto pendingMakes = std::make_shared<std::map<std::pair<long, long>, Value>>();
    // A block containing `make` is DEFERRED: it runs in build() with $/ = the fully-built
    // match (so `{ make $/.values[0].ast }` sees children's .made). A queue per span
    // disambiguates a parent and child that happen to share the same span (innermost-first).
    auto pendingMakeCode = std::make_shared<std::map<std::pair<long, long>, std::vector<std::string>>>();
    // Actions fire DURING the match, as Rakudo's do: a completed subrule that
    // has an action method is built and fired then and there (gm.hooks.onRule
    // below), so the rest of the parse sees what it did — `$<tag>.made` in the
    // `<?{ … }>` right after the call, and any dynamic variable it set
    // (Template::Mustache's hunk action changes `$*LEFT`/`$*RIGHT`, the
    // delimiters its tokens match, on reading `{{=<% %>=}}`). Every node built
    // is kept by rule, span and frozen child map (held, so the address cannot
    // be reused), and the parent's build, a code block's `$/` and the finished
    // tree all take that same Match: each node is built, and fired, once.
    // (Hashed, not a tree of string keys: one probe per node, no name copied
    // to ask — a string-keyed std::map cost a JSON grammar's parse a third.
    // Only a node whose action ran mid-parse is kept: one without an action is
    // built inside its parent's build, which is kept, and nothing asks for a
    // node the final build makes.)
    struct FiredNode {
        const std::string* name; long from, to;   // (interned in firedNames)
        std::shared_ptr<const void> hold;   // the child map: its address is part of the key
        std::vector<std::pair<long, long>> caps;
        Value v;
    };
    auto fired = std::make_shared<std::unordered_multimap<size_t, FiredNode>>();
    auto firedNames = std::make_shared<std::unordered_set<std::string>>();
    bool parsing = false;   // true while gm.parse runs: what is built then is kept
    auto firedName = [](const ParseNode& n) -> const std::string& { return n.actualRule.empty() ? n.name : n.actualRule; };
    auto firedHash = [firedName](const ParseNode& n) -> size_t {
        size_t h = std::hash<std::string_view>{}(firedName(n));
        h ^= (size_t)n.from * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull + (h << 6) + (h >> 2);
        h ^= (size_t)n.to * 0xC2B2AE3D27D4EB4Full + (h << 6) + (h >> 2);
        h ^= (size_t)(uintptr_t)n.kids.get() + (h << 6) + (h >> 2);
        return h;
    };
    // (the hash is handed in by a caller that has it: build() asks, then files
    // the node under the same one — a rule name hashed once per node, not three times)
    auto firedFind = [fired, firedName](const ParseNode& n, size_t h) -> const Value* {
        auto [it, end] = fired->equal_range(h);
        for (; it != end; ++it) {
            const FiredNode& f = it->second;
            if (f.from == n.from && f.to == n.to && f.hold.get() == (const void*)n.kids.get() &&
                *f.name == firedName(n) && f.caps == n.caps) return &f.v;
        }
        return nullptr;
    };
    auto firedLookup = std::make_shared<std::function<const Value*(const ParseNode&)>>(
        [fired, firedName, firedHash](const ParseNode& n) -> const Value* {
            if (fired->empty() || n.name.empty()) return nullptr;
            auto [it, end] = fired->equal_range(firedHash(n));
            for (; it != end; ++it) {
                const FiredNode& f = it->second;
                if (f.from == n.from && f.to == n.to && f.hold.get() == (const void*)n.kids.get() &&
                    *f.name == firedName(n) && f.caps == n.caps) return &f.v;
            }
            return nullptr;
        });
    // Execute `code` with an overlay of the current rule params (as Str) and $/ (carrying
    // the named captures so far) temporarily bound; `:my`/assignments persist in tctx().cur.
    using NamedMap = GrammarHooks::NamedMap; using ParamMap = GrammarHooks::ParamMap;
    // The captures a block sees are built once per parse: a block after a
    // repeated subrule (`[ <stmt> { … } ]+`) sees every earlier `<stmt>` again.
    auto blockMemo = std::make_shared<MatchMemo>();
    // the objects rule arguments carry (rxArgEncode's V tag), for this parse
    auto argTab = std::make_shared<RxArgTable>();
    // `self` in a grammar's code, and in a method called as a subrule: a cursor
    // of the grammar at `pos`. It answers the grammar's methods and rules, then
    // Match's own (`.pos`, `.orig`). `call` is the matcher its rules run in,
    // null when none is running.
    auto cursorAt = [g, targetStr](long pos, RxCursorCall* call) -> Value {
        auto cur = std::make_shared<GrammarCursor>();
        cur->grammar = g; cur->input = targetStr;
        cur->live = std::make_shared<RxCursorCall*>(call);
        Value self = Value::matchVal("", pos, pos);
        self.extM() = targetStr;
        MatchData& md = self.mdW();
        md.cursor = cur;
        if (g) md.grammar = g->name;
        return self;
    };
    // Binds `self` to a cursor for one block's run, whatever `self` the scope
    // had: a rule is a method of the grammar, so the caller's `self` is never
    // its own. By pointer, not by name: a rule the block calls may put the
    // scope's variables back (restoreState) while the block still runs.
    struct CursorSelf {
        Value self; Env* e; Value* prev;
        CursorSelf(Value s, Env* env) : self(std::move(s)), e(env), prev(env->selfSlot) { e->selfSlot = &self; }
        ~CursorSelf() {
            e->selfSlot = prev;
            *std::static_pointer_cast<GrammarCursor>(self.md()->cursor)->live = nullptr;
        }
        CursorSelf(const CursorSelf&) = delete;
        CursorSelf& operator=(const CursorSelf&) = delete;
    };
    // (as in any block, all but the last statement are sunk: `{ @p.map({ … }); … }` runs its map)
    auto runStmts = [this](const RuleCode& rc) -> Value {
        Value last = Value::any();
        const auto& stmts = rc.prog->stmts;
        for (size_t i = 0; i < stmts.size(); i++) last = exec(stmts[i].get(), i + 1 != stmts.size());
        return last;
    };
    auto runCode = [this, runStmts, &input, &gm, cursorAt, homes, argTab, parseCode, states, pendingMakes, subMatch, targetStr, blockMemo, firedLookup](const std::string& code, long from, long to,
                                             const NamedMap& frameNamed, const ParamMap& params,
                                             const std::vector<std::pair<long, long>>* caps = nullptr,
                                             const RxCursorCaps* cc = nullptr, bool* parses = nullptr) -> Value {
        // the rule running this code was written somewhere else (a role's
        // file): its names resolve there for the block's duration
        RuleHomeSwap homeSwap;
        if (homes->any) homeSwap.enter(homes->eff, gm.currentHome(), homes->matchScope, tctx());
        const RuleCode rc = parseCode(code);   // (there too: the operators it is written with are that file's)
        if (!rc.prog) { if (parses) *parses = false; return Value::any(); }
        // code that comes with no capture records of its own reads the engine's
        const RxCursor* at = !cc && rxReadsMatch(code) ? rxCursor() : nullptr;
        const NamedMap& named = at ? *at->named : frameNamed;
        if (at) { from = at->from; to = at->to; caps = at->caps; cc = &at->cc; }
        // build $/ over [from..to] with the named sub-captures attached
        Value m;
        if (cc && cc->children) {
            // With the cursor's capture records, `$/` is built the way the
            // finished match will be — by matchFromNode, from a node standing for
            // the cursor — so each capture carries its OWN captures. Built from
            // spans alone, `<al> <?{ $<al><s>.elems == 3 }>` read `$<al><s>` as
            // Nil (issue #139), and so did `$0<s>` and `$<item>[0]<w>`; it is
            // also how a repeated name or a quantified `(\w)+` reads as the list
            // it will be (`<n> '+' <n> { $<n>.elems }` is 2, not 0). The records
            // are borrowed, not copied: the node lives only for this build.
            ParseNode cur;
            cur.from = from; cur.to = to;
            cur.named = named;
            if (caps) cur.caps = *caps;
            cur.kids = std::shared_ptr<const ChildMap>(std::shared_ptr<const void>(), cc->children);
            if (cc->capReps)
                cur.capReps = std::shared_ptr<const std::map<int, std::vector<std::pair<long, long>>>>(
                    std::shared_ptr<const void>(), cc->capReps);
            cur.listCaps = cc->listCaps;
            cur.listNames = cc->listNames;
            m = matchFromNode(cur, input, targetStr, blockMemo.get(), firedLookup.get());
        }
        else {
            m = subMatch(from, to);
            for (auto& nm : named)
                m.hashRef()[nm.first] = subMatch(nm.second.first, nm.second.second);
            // …and the POSITIONAL ones, when the caller has them. A code assertion in
            // a GRAMMAR rule saw only the named captures, so `([\w]+) <?{ f($0.Str) }>`
            // — the shape a grammar uses to gate a token on a lookup — asked about an
            // empty string and never matched (Lingua::NumericWordForms::Koremutake).
            if (caps) {
                for (size_t ci = 0; ci < caps->size(); ci++) {
                    long cb = (*caps)[ci].first, ce = (*caps)[ci].second;
                    Value cv = cb >= 0 && ce >= cb ? subMatch(cb, ce)
                                                   : Value::any();
                    m.arrRef().push_back(cv);
                }
            }
        }
        // save & overlay $/ + params; restore them after (but let :my vars persist)
        // A name with no binding of its own in this scope is UNDEFINED again on the
        // way out: restoring it as Nil left a Nil shadow that the next block's
        // empty-param skip below then kept (`<t('')>` read Nil from its second block).
        std::vector<std::pair<std::string, std::optional<Value>>> restore;
        auto overlay = [&](const std::string& name, const Value& v) {
            Value* own = tctx().cur->localRaw(name);
            restore.push_back({name, own ? std::optional<Value>(*own) : std::nullopt});
            tctx().cur->define(name, v);
        };
        // the block's `$/` (so its `$0`) is the cursor, a `$/` parameter's too
        Value* slash = matchVarSlot(); Value savedSlash = slash ? *slash : Value::nil();
        setMatchVar(m, true);
        // `self` is the cursor the rule was called with: its `.pos` is where
        // the rule began, not where the block stands
        struct FrameKeep {
            GrammarMatcher& gm; const GrammarMatcher::CodeFrame f;
            ~FrameKeep() { gm.codeFrame = f; }
        } frame{gm, gm.codeFrame};
        RxCursorCall call{&gm, frame.f.st, frame.f.fast};
        CursorSelf cursorSelf(cursorAt(frame.f.start, frame.f.st || frame.f.fast ? &call : nullptr), tctx().cur.get());
        for (auto& p : params) {
            // A rule parameter with NO textual value (the entry rule's, when the
            // caller passed `args => (…)` instead of a `<rule($x)>` argument
            // string) must not shadow the real value grammarParse bound into the
            // match scope — overlaying "" there made `<?{ $*extended }>` read an
            // empty string for a Bool the caller had supplied.
            if (p.second.empty() && tctx().cur->find(p.first)) continue;
            if (p.first == "%_" && !p.second.empty() && p.second[0] == '\x03') {   // (GrammarMatcher::compiledFor)
                Value h = Value::makeHash();
                for (size_t q = 1; q < p.second.size();) {
                    size_t ks = p.second.find('\x1d', q), ve = p.second.find('\x1e', q);
                    if (ks == std::string::npos || ve == std::string::npos) break;
                    const std::string k = p.second.substr(q, ks - q), v = p.second.substr(ks + 1, ve - ks - 1);
                    (*h.hash())[k] = rxArgTagged(v) ? rxArgDecode(v, argTab.get())
                                   : v == "True" ? Value::boolean(true) : v == "False" ? Value::boolean(false)
                                   : !v.empty() && v.find_first_not_of("-0123456789") == std::string::npos
                                       ? Value::integer(std::stoll(v)) : Value::str(v);
                    q = ve + 1;
                }
                overlay(p.first, h);
                continue;
            }
            overlay(p.first, rxArgDecode(p.second, argTab.get()));
        }
        Value makeTarget; tctx().makeTargets.push_back(&makeTarget); // capture an inline `make`
        Value last = Value::any();
        try { RxCodeScope scope(*this, code, rc.facts, cc && cc->block, states.get()); last = runStmts(rc); }
        catch (FeatureNotBuilt&) { tctx().makeTargets.pop_back(); throw; } // a stub fired INSIDE the block: loud
        catch (RakuError& e) { if (!regexBlockErrorStaysQuiet(e)) { tctx().makeTargets.pop_back(); throw; } } // a `die` in a grammar block LEAVES the parse (Rakudo); a quiet one falls to the pop below
        catch (ExitEx&) { tctx().makeTargets.pop_back(); throw; }          // (an `exit` in a rule's block leaves too: it was swallowed below, and the parse went on)
        catch (WorkerAbortEx&) { tctx().makeTargets.pop_back(); throw; }
        catch (...) {}
        tctx().makeTargets.pop_back();
        if (makeTarget.pairVal()) (*pendingMakes)[{from, to}] = *makeTarget.pairVal(); // record the inline make
        for (auto it = restore.rbegin(); it != restore.rend(); ++it) {
            if (it->second) tctx().cur->define(it->first, *it->second);
            else tctx().cur->undefine(it->first);
        }
        if (Value* s2 = matchVarSlot()) *s2 = savedSlash;
        return last;
    };
    gm.hooks.assertPass = [runCode](const std::string& code, long from, long to, const NamedMap& nm, const ParamMap& pm) -> bool {
        bool parses = true;   // unparseable assertion → lenient pass
        const Value v = runCode(code, from, to, nm, pm, nullptr, nullptr, &parses);
        return !parses || v.truthy();
    };
    gm.hooks.assertPassCaps = [runCode](const std::string& code, long from, long to, const NamedMap& nm,
                                                   const std::vector<std::pair<long, long>>& caps,
                                                   const ParamMap& pm) -> bool {
        bool parses = true;   // unparseable assertion → lenient pass
        const Value v = runCode(code, from, to, nm, pm, &caps, nullptr, &parses);
        return !parses || v.truthy();
    };
    // …and with the cursor's capture records, so the assertion's `$<al>` is the
    // whole capture — `$<al><s>` included — as a block's is (issue #139).
    gm.hooks.assertPassCursor = [runCode](const std::string& code, long from, long to, const NamedMap& nm,
                                                     const std::vector<std::pair<long, long>>& caps,
                                                     const RxCursorCaps& cc, const ParamMap& pm) -> bool {
        bool parses = true;   // unparseable assertion → lenient pass
        const Value v = runCode(code, from, to, nm, pm, &caps, &cc, &parses);
        return !parses || v.truthy();
    };
    gm.hooks.run = [runCode, pendingMakeCode](const std::string& code, long from, long to, const NamedMap& nm, const ParamMap& pm) {
        // a `make` block is deferred to build() (it may reference children's .made);
        // other blocks (`:my`, indentation assignments) run now for their side effects.
        if (code.find("make") != std::string::npos) (*pendingMakeCode)[{from, to}].push_back(code);
        else runCode(code, from, to, nm, pm);
    };
    // The same, with the cursor's capture lists — preferred by the engine when set,
    // and the only way a mid-match `$<n>` sees a repeated name as the list it is.
    gm.hooks.runCursor = [runCode, pendingMakeCode](const std::string& code, long from, long to,
                                                    const NamedMap& nm,
                                                    const std::vector<std::pair<long, long>>& caps,
                                                    const RxCursorCaps& cc, const ParamMap& pm) {
        if (code.find("make") != std::string::npos) (*pendingMakeCode)[{from, to}].push_back(code);
        else runCode(code, from, to, nm, pm, &caps, &cc);
    };
    gm.hooks.str = [this, runCode](const std::string& expr, const NamedMap& nm, const ParamMap& pm) -> std::string {
        // Fast path: a bare `$param` atom (e.g. `$indent`) is by far the most common
        // VarMatch in real grammars and is matched constantly. Resolve it straight from
        // the rule's param bindings, skipping parse/Match-build/overlay/exec entirely.
        auto it = pm.find(expr);
        if (it != pm.end()) return rxArgStr(it->second);
        Value r = runCode(expr, 0, 0, nm, pm);
        // a `$*name` nothing declares reads as a Failure, and interpolating it
        // into the pattern throws its X::Dynamic::NotFound (it matched nothing)
        if (r.t == VT::Hash && r.hashKind == "Failure" && expr.size() > 2 && expr[1] == '*')
            methodCall(r, "throw", {});
        return r.toStr();
    };
    gm.hooks.argVal = [this, runCode, argTab](const std::string& expr, const ParamMap& pm) -> std::string {
        auto it = pm.find(expr);
        // (an entry rule's parameter has no text when `.parse(args => …)` bound
        // it: the value grammarParse put in the match scope is the argument)
        if (it != pm.end() && !(it->second.empty() && tctx().cur->find(expr))) return it->second;
        Value r = runCode(expr, 0, 0, NamedMap{}, pm);
        if (r.t == VT::Hash && r.hashKind == "Failure" && expr.size() > 2 && expr[1] == '*')
            methodCall(r, "throw", {});
        return rxArgEncode(r, argTab.get(),
                           [this](const Value& a, const Value& b) { return applyArith("===", a, b).truthy(); });
    };
    // `<{ … }>` — the block's value is the pattern, read with the cursor's
    // captures beside it (a token may well write `(\w) <{ $0 }>`).
    gm.hooks.dynRule = [this, runCode](const std::string& code, long from, long to, const NamedMap& nm,
                                       const std::vector<std::pair<long, long>>& caps, const ParamMap& pm,
                                       const std::string& flags) -> const Regex* {
        if (code.size() > 2 && code[0] == '\x01' && code[1] == 'L')   // grammarArrayAtoms' mark
            return dynRegexFor(rxLiteralAlternatives(runCode(code.substr(2), from, to, nm, pm, &caps)), flags);
        if (isRxSelfCall(code)) return dynRegexFor(rxSelfCallee(code), flags);   // a regex value naming itself
        return dynRegexFor(runCode(code, from, to, nm, pm, &caps), flags);
    };
    gm.hooks.range = [this, runCode](const std::string& code, const NamedMap& nm, const ParamMap& pm) -> std::pair<long, long> {
        // `** { N..* }` / `..Inf` / `..∞` is an unbounded quantifier — detect it from the
        // source (a Whatever endpoint numifies to 0, which would wrongly mean "exactly N").
        bool unbounded = code.find("..*") != std::string::npos || code.find("..Inf") != std::string::npos ||
                         code.find("..\xE2\x88\x9E") != std::string::npos;
        return dynQuantLimits(runCode(code, 0, 0, nm, pm), unbounded);
    };
    // Snapshot/restore the interpreter side-effects an LTM probe may touch. We roll back
    // `:my` vars (a probe branch may set e.g. $new-indent that the committed branch must
    // re-derive), but NOT the deferred-make queues: those are keyed by span and consumed
    // in build() strictly by the FINAL tree's spans, so entries left by a probed-but-
    // rejected branch are inert. Copying the whole (O(input)-sized) make queues on every
    // `|` — and `|` is hit O(input) times — was quadratic; skipping it keeps probes O(1).
    struct GState { VarMap vars; };
    // Shared sentinel meaning "scope was empty at snapshot time" — restoring it just
    // clears whatever the probe added, with no per-probe allocation or map copy. Most
    // LTM `|` probes happen before any `:my` var exists, so this is the common path.
    auto emptySentinel = std::make_shared<int>(0);
    gm.hooks.saveState = [this, emptySentinel]() -> std::shared_ptr<void> {
        if (tctx().cur->vars.empty()) return emptySentinel;
        auto s = std::make_shared<GState>();
        s->vars = tctx().cur->vars.map();
        return s;
    };
    gm.hooks.restoreState = [this, emptySentinel](std::shared_ptr<void> v) {
        if (v == emptySentinel) { tctx().cur->vars.clear(); return; }
        auto s = std::static_pointer_cast<GState>(v);
        tctx().cur->vars = s->vars;
    };
    // …and the reason a rule's `:my %*FOO` has to be carried on the NODE rather
    // than simply left in the scope: the restore above wipes it when the rule
    // exits, while that rule's ACTION does not run until the whole parse is over
    // (actions replay bottom-up from the recorded tree — see `build`). Only a
    // `:my` in TOP used to survive, because TOP is not entered through the
    // subrule path and so nothing rolls it back; an action could read a dynamic
    // declared in TOP and in no other rule. Rakudo runs the action inside the
    // rule's own frame, where every enclosing `:my` is visible, so a node
    // snapshots the `*`-twigil dynamics live at its completion and `build` puts
    // them back for that node's whole subtree.
    //
    // Only nodes beneath a `:my` SUBRULE get here at all: the matcher keeps a
    // depth count (dynScopeDepth_) and does not call this when it is zero, so a
    // grammar that declares no dynamics — and most nodes of one that does —
    // pays one integer test per completion, not a call. When it is called the
    // scan is over matchScope, the small isolated map the comment below
    // describes, which holds a handful of entries.
    gm.hooks.captureDyn = [this]() -> std::shared_ptr<const void> {
        if (!tctx().cur) return nullptr;
        std::shared_ptr<GrammarDynSnap> snap;
        for (auto& kv : tctx().cur->vars) {
            if (kv.first.size() < 2 || kv.first[1] != '*') continue;
            if (!snap) snap = std::make_shared<GrammarDynSnap>();
            snap->push_back({kv.first, kv.second});
        }
        return snap;
    };

    // `<.name>` where `name` is an ordinary METHOD of the grammar (issue #64):
    // Rakudo dispatches every subrule call as a method call on the cursor, so
    // `[ 'c' || <.panic("expected c")> ]` reaches `method panic` — which dies
    // with a line number, the standard way a grammar reports a parse error.
    // The engine asks once per name whether a method exists; the call hands
    // the method a cursor as `self` (a Match at the call position carrying the
    // whole subject, so `self.pos` / `self.target` read as in Rakudo) and takes
    // a returned Match as the subrule's match. Its `.orig` is the parse's
    // shared subject.
    // `<Other::Grammar::rule>` — a QUALIFIED call into another grammar's rule,
    // run there as a subparse at the cursor (the plain-regex resolver does
    // the same). Answers the grammar, and the rule's short name in `rname`.
    auto qualGrammar = [this](const std::string& nm, std::string& rname) -> ClassInfo* {
        auto qs = nm.rfind("::");
        if (qs == std::string::npos || qs == 0) return nullptr;
        std::string gname = nm.substr(0, qs);
        rname = nm.substr(qs + 2);
        auto cit = classes_.find(gname);
        if (cit == classes_.end()) cit = classes_.find(resolveClassAlias(gname));
        return cit != classes_.end() && cit->second && cit->second->findRule(rname) ? cit->second.get() : nullptr;
    };
    gm.hooks.hasMethod = [g, qualGrammar](const std::string& nm) -> bool {
        std::string rn;
        return g->findMethodForCall(nm) != nullptr || qualGrammar(nm, rn) != nullptr;
    };
    // A metaclass that overrides find_method (`grammar G {…}` under an
    // `EXPORTHOW.WHO.<grammar>` supersede — a profiler): every call the
    // grammar's own rules and methods answer is resolved through it
    // (GrammarHooks::viaHow).
    Value* howMeta = nullptr;
    const bool howFind = classFindsByHow(g, howMeta);
    gm.hooks.viaHow = howFind;
    gm.hooks.callMethod = [this, g, runCode, cursorAt, targetStr, qualGrammar, howFind, howMeta](
            const std::string& name, const std::string& args, long pos,
            const NamedMap& named, const std::vector<std::pair<long, long>>& caps,
            const ParamMap& params, RxCursorCall& call, long& endOut, ParseNode& nodeOut) -> int {
        ClassInfo* owner = nullptr;
        Value* method = g->findMethodForCall(name, langRev_ < 2, &owner);
        // Ask the metaclass for the code to run; `callsame` inside its
        // find_method answers what the engine would have found (the rule or
        // method itself). Whatever it hands back runs with the cursor as its
        // first argument — a wrapper then calls the original on that cursor.
        Value howCode;
        if (howFind && (method || g->findRule(name))) {
            Value own;
            howCode = askFindMethod(g, howMeta, name, own);
            if (howCode.t != VT::Code || !howCode.code()) return 0;
        }
        if (!method && howCode.t != VT::Code) {
            std::string rname;
            ClassInfo* og = qualGrammar(name, rname);
            if (!og) return 0;
            Value m = grammarParse(og, targetStr->substr((size_t)pos), /*subparse=*/true, rname, Value());
            if (!isDefined(m)) return 0;
            endOut = pos + (long)m.s.size();
            nodeOut = ParseNode{};
            matchValueToNode(m, pos, nodeOut);
            return 1;
        }
        // the call's arguments are Raku source, evaluated where a rule's own
        // code blocks are: rule params and the match so far in scope
        ValueList av;
        if (!args.empty()) {
            Value lst = runCode("(" + args + ",)", pos, pos, named, params, &caps);
            if (lst.t == VT::Array && lst.arr()) for (auto& e : *lst.arr()) av.push_back(e);
            else if (lst.t != VT::Any) av.push_back(lst);
        }
        Value self = cursorAt(pos, &call);
        auto cur = std::static_pointer_cast<GrammarCursor>(self.md()->cursor);
        Value r;
        try {
            if (howCode.t == VT::Code) {
                // a METHOD handed back as it was runs as one; anything else —
                // a wrapper block, the rule itself — is called with the cursor
                if (howCode.code()->ci().isMethod && !howCode.code()->ci().isRegexRoutine && !howCode.code()->ci().builtin)
                    r = invokeMethod(howCode, self, std::move(av));
                else {
                    av.insert(av.begin(), self);
                    r = callCallable(howCode, std::move(av));
                }
            }
            else r = invokeMethodChain(name, g, self, std::move(av), nullptr, method, owner);
        }
        catch (...) { *cur->live = nullptr; throw; }
        *cur->live = nullptr; // the engine's re-entry point dies with the call
        if (r.t == VT::Match) {
            if (r.rTo() < pos) return 0;   // a failed rule call, handed back as-is
            endOut = r.rTo();
            nodeOut = ParseNode{};
            matchValueToNode(r, 0, nodeOut);
            // a Match that IS a rule's answers to that rule's name, so the tree
            // fires the rule's action, not one named after the method
            if (r.md() && r.md()->cursor) {
                auto rc = std::static_pointer_cast<GrammarCursor>(r.md()->cursor);
                if (!rc->rule.empty()) nodeOut.name = rc->rule;
            }
            return 1;
        }
        if (!rtIsDefined(r)) return 0;
        throw RakuError{Value::typeObj("X::AdHoc"),
            "Method '" + name + "' was called as a subrule and must return a Match, not " + r.typeName()};
    };

    // Turn a recorded node into its Match, running actions bottom-up so
    // `$<child>.made` is available to a parent's action: at the node's
    // completion when it has an action (gm.hooks.onRule), and over what is
    // left of the tree once the parse is done. A kid with no action of its own
    // — one the matcher inlined, such as `space` — is built (and its `{ make }`
    // run) inside its parent's build, so YAMLish's `<single-key>` action, fired
    // on `'a b'` before a list entry wins, reads its kids' `.made` (issue #100).
    const bool fireDuring = haveActions && actCls;   // (see `fired` above)
    std::function<Value(const ParseNode&)> build = [&](const ParseNode& pn) -> Value {
        // built (and fired) already, when it completed
        const size_t pnHash = fireDuring && !pn.name.empty() ? firedHash(pn) : 0;
        if (fireDuring && !pn.name.empty() && !fired->empty())
            if (const Value* done = firedFind(pn, pnHash)) return *done;
        // Put this node's dynamic scope back for the whole subtree. It has to
        // go on BEFORE the children are built, not just around this node's own
        // make and action: the rule that DECLARES `:my %*FOO` is an ancestor of
        // the rules whose actions read it, and those actions fire on the way
        // back up from here. A nested declaration simply overlays again and
        // restores to this one, so the nesting comes out as it was at match
        // time. Restored when this frame leaves, so a sibling inherits nothing.
        struct DynOverlay {
            std::shared_ptr<Env> env;
            std::vector<std::pair<std::string, Value>> prev;  // names we shadowed
            std::vector<std::string> added;                   // …and names we introduced
            ~DynOverlay() {
                if (!env) return;
                for (auto& kv : prev)  env->vars[kv.first] = kv.second;
                for (auto& n  : added) env->vars.erase(n);
            }
        } dynOverlay;
        if (pn.dynScope && tctx().cur) {
            auto snap = std::static_pointer_cast<const GrammarDynSnap>(pn.dynScope);
            dynOverlay.env = tctx().cur;
            for (auto& kv : *snap) {
                auto it = tctx().cur->vars.find(kv.first);
                if (it != tctx().cur->vars.end()) dynOverlay.prev.push_back({kv.first, it->second});
                else                             dynOverlay.added.push_back(kv.first);
                tctx().cur->vars[kv.first] = kv.second;
            }
        }
        Value mv = subMatch(pn.from, pn.to);
        fillMatchLevel(mv, pn, subMatch, build);
        // a deferred inline `{ make … }` runs now, with $/ = this fully-built match
        // (so it can read `$/.values[0].ast` etc.) and this node as the make target.
        // Pop the innermost queued make for this span — but only when THIS rule's
        // body actually contains the block: a parent and its only child share the
        // span (`token TOP { <number> {make …} }`), and the make is the parent's.
        auto mc = pendingMakeCode->find({pn.from, pn.to});
        static const bool debugMake = std::getenv("RAKUPP_DEBUG_MAKE") != nullptr; // per NODE otherwise (profiled)
        if (debugMake)
            fprintf(stderr, "[make] node=%s span=%ld..%ld queued=%s\n", pn.name.c_str(), pn.from, pn.to,
                    mc != pendingMakeCode->end() && !mc->second.empty() ? mc->second.front().c_str() : "(none)");
        size_t makePick = 0;
        if (mc != pendingMakeCode->end() && !mc->second.empty()) {
            const std::string* rulePat = g ? g->findRule(
                pn.actualRule.empty() ? pn.name : pn.actualRule) : nullptr;
            // Pick the queued block that belongs to THIS rule. Several rules can
            // share one span — a parent and its only child, and (under LTM) every
            // protoregex candidate that matched, not just the winner. A blind FIFO
            // pop then hands a node a loser's block and drops the node's own:
            // YAMLish's `element:<int>`/`<float>` both match "42", so TOP's
            // `make $/.values[0].ast` was discarded and every number came out Nil.
            auto ownedBy = [&](const std::string& code) {
                if (rulePat && rulePat->find(code) != std::string::npos) return true;
                // a proto's tree node keeps the PROTO name while the make block
                // lives in the winning `name:sym<…>` candidate — accept it if
                // any candidate's pattern contains the code
                std::string prefix = pn.name + ":";
                for (const ClassInfo* ci = g; ci; ci = ci->parent.get())
                    for (auto& rk : ci->rules)
                        if (rk.first.rfind(prefix, 0) == 0 &&
                            rk.second.find(code) != std::string::npos) return true;
                return false;
            };
            // Is this block the body of some rule the grammar actually declares?
            auto ownedBySomeRule = [&](const std::string& code) {
                for (const ClassInfo* ci = g; ci; ci = ci->parent.get())
                    for (auto& rk : ci->rules)
                        if (rk.second.find(code) != std::string::npos) return true;
                return false;
            };
            if (!rulePat) {
                // No pattern to compare against: this node is a BUILT-IN assertion
                // (`<sym>`, a char class), not a declared rule. Keep FIFO order
                // only for a block no declared rule claims — otherwise `<sym>`
                // inside `token match:sym<*> { <sym> { make … } }` swallowed the
                // candidate's own block, and `$<match>.made` came out empty.
                if (ownedBySomeRule(mc->second.front())) mc = pendingMakeCode->end();
                else makePick = 0;
            }
            else {
                makePick = (size_t)-1;
                for (size_t i = 0; i < mc->second.size(); i++)
                    if (ownedBy(mc->second[i])) { makePick = i; break; }
                if (makePick == (size_t)-1) mc = pendingMakeCode->end();
            }
        }
        if (mc != pendingMakeCode->end() && !mc->second.empty()) {
            std::string code = mc->second[makePick];
            mc->second.erase(mc->second.begin() + makePick);
            // the block runs where its rule was written (RuleHomes)
            RuleHomeSwap homeSwap;
            if (homes->any) {
                int mh = 0;
                auto ri = gm.rules.find(pn.actualRule.empty() ? pn.name : pn.actualRule);
                if (ri != gm.rules.end() && ri->second.pattern.find(code) != std::string::npos) mh = ri->second.home;
                else
                    for (auto& r : gm.rules)
                        if (r.second.pattern.find(code) != std::string::npos) { mh = r.second.home; break; }
                homeSwap.enter(homes->eff, mh, homes->matchScope, tctx());
            }
            if (const RuleCode rc = parseCode(code); rc.prog) {
                Value* slot = matchVarSlot(); Value saved = slot ? *slot : Value::nil();
                setMatchVar(mv);
                CursorSelf cursorSelf(cursorAt(pn.from, nullptr), tctx().cur.get());
                tctx().makeTargets.push_back(&mv);
                try { RxCodeScope scope(*this, code, rc.facts, true, states.get()); runStmts(rc); }
                catch (const RakuError& e) {
                    if (std::getenv("RAKUPP_DEBUG_MAKE"))
                        fprintf(stderr, "[make] threw: %s\n", e.message.c_str());
                }
                catch (...) {
                    if (std::getenv("RAKUPP_DEBUG_MAKE")) fprintf(stderr, "[make] threw (non-Raku)\n");
                }
                tctx().makeTargets.pop_back();
                if (Value* s2 = matchVarSlot()) *s2 = saved;
            }
        }
        auto pm = pendingMakes->find({pn.from, pn.to});
        if (pm != pendingMakes->end() && !mv.pairVal()) mv.setPairVal(makePayload<Value>(pm->second));
        // an action-class method (if any) can still override; a proto node
        // dispatches to the winning candidate's method (`x:sym<y>`), falling
        // back to a method named after the proto itself.
        // A proto used as the parse ENTRY POINT (`.parse(:rule<string>)`)
        // records the winning candidate in actualRule and the PROTO in name.
        // Fire the candidate — and NOT the proto as well: an explicit `proto
        // method string {*}` in the actions class, invoked directly with just
        // `$/`, cannot pick a `:sym<…>` candidate and dies "No matching multi
        // candidate" (CSS::Grammar parses `string` as its entry rule). Rakudo
        // fires the candidate once; the proto merely redispatches. actualRule
        // is set ONLY on this proto-entry path, so this never drops a wanted
        // firing elsewhere.
        const bool acted = !pn.actualRule.empty() && pn.actualRule != pn.name
                         ? runAction(pn.actualRule, mv) : runAction(pn.name, mv);
        if (acted && fireDuring && parsing) {
            // (the interned name: asked for before it is added, so the usual
            // case — a name seen already — copies no string)
            const std::string& fn = firedName(pn);
            auto ni = firedNames->find(fn);
            if (ni == firedNames->end()) ni = firedNames->insert(fn).first;
            fired->emplace(pn.name.empty() ? firedHash(pn) : pnHash,
                           FiredNode{&*ni, pn.from, pn.to, pn.kids, pn.caps, mv});
        }
        return mv;
    };

    // A completed subrule that HAS an action method is built, and fired, at
    // once (see `fired` above).
    if (haveActions && actCls) {
        gm.hooks.hasAction = [resolveAction, fallbackAct](const std::string& nm) -> bool {
            if (fallbackAct || resolveAction(nm)) return true; // cached; guillemet form included
            size_t c = nm.find(':'); // proto candidate falls back to the base name
            if (c != std::string::npos && c > 0 && resolveAction(nm.substr(0, c))) return true;
            return false;
        };
        gm.hooks.onRule = [&build](ParseNode pn) { build(pn); };
    }

    // Match against a dedicated child scope so match-time `:my` vars land in a small,
    // isolated map — the LTM `|` snapshot (saveState) then copies O(:my vars) per probe,
    // not the whole enclosing scope (which for a module-level parse holds every sub/var).
    ParseNode tree; long endPos = -1;
    bool matched;
    bool lazyBuild = false;   // the compiled matcher took the parse: see where the tree is built
    {
        auto matchScope = makeSlabShared<Env>();
        matchScope->parent = tctx().cur;
        // A rule's code is LEXICAL to the grammar: `<?{ h($/) }>` calls the
        // `my sub h` beside the grammar's declaration. When that scope is not
        // on the caller's chain — a grammar from a module, or a slang's role
        // mixed in there — the match scope hangs off the declaration instead,
        // and the caller's scope becomes a DYNAMIC frame, so its `$*` variables
        // still reach the rules. (Slang::Nogil's `check-keywords`.)
        // (The grammar's own declaration first, then its parents' and the
        // roles it composed — a `^mixin` class made at run time has its home
        // in the caller's world, and the tokens' home is the role's.)
        Env* callerDyn = nullptr;
        if (g && tctx().cur) {
            auto onChain = [&](const Env* d) {
                for (Env* w = tctx().cur.get(); w; w = w->parent.get()) if (w == d) return true;
                return false;
            };
            std::shared_ptr<Env> home;
            std::set<const ClassInfo*> seen;
            std::function<void(const ClassInfo*)> look = [&](const ClassInfo* c) {
                if (!c || home || !seen.insert(c).second) return;
                if (c->declEnv && !onChain(c->declEnv.get())) { home = c->declEnv; return; }
                for (auto& r : c->composedRoles) look(r.get());
                look(c->parent.get());
                for (auto& p : c->extraParents) look(p.get());
            };
            look(g);
            if (home) {
                matchScope->parent = home;
                // …and the match is a ROUTINE frame (a rule is a method): a `$*`
                // lookup stops here and goes on to the caller, instead of walking
                // the declaration's chain out to the unit's own top level
                matchScope->routineFrame = true; matchScope->madeBy = tctx().threadTag;
                callerDyn = tctx().cur.get();
            }
        }
        // …and each rule whose home is not that one (see RuleHomes): a role's
        // tokens hang the match scope off the role's declaration while their
        // code runs. A home already on the caller's chain needs nothing when
        // the match scope hangs off the caller.
        homes->matchScope = matchScope.get();
        homes->eff.assign(table->homes.size(), nullptr);
        for (size_t i = 1; i < table->homes.size(); i++) {
            Env* e = table->homes[i].get();
            if (e == matchScope->parent.get()) continue;
            if (!callerDyn) {
                bool on = false;
                for (Env* w = matchScope->parent.get(); w && !on; w = w->parent.get()) on = (w == e);
                if (on) continue;
            }
            homes->eff[i] = table->homes[i];
            homes->any = true;
        }
        struct CallerDynG {
            DynStack& st; Env* e;
            ~CallerDynG() { if (e && !st.empty() && st.back() == e) st.pop_back(); }
        } callerDynG{tctx().dynStack, callerDyn};
        if (callerDyn) tctx().dynStack.push_back(callerDyn);
        // `.parse($s, :rule<TOP>, args => (…))` binds the START RULE's parameters.
        // They land in the match scope as real VALUES rather than as the textual
        // params a `<rule($x)>` call passes, so a `$*`-sigil one is a genuine
        // dynamic every nested rule can read and a Bool stays a Bool — the
        // stringified form made `<?{ $*extended }>` true for `False`.
        // (DateTime::Grammar gates its whole extended-format branch on it.)
        if (ruleArgs && !ruleArgs->empty())
            if (const std::vector<std::string>* pn = g->findRuleParams(startRule)) {
                // a Pair is a NAMED argument: it binds the parameter of its name
                // (`rule r(:$arg)` with `:args(\(:arg(42)))`); the rest bind in order
                size_t pi = 0;
                for (auto& ra : *ruleArgs) {
                    if (ra.t == VT::Pair && ra.namedArg) {
                        for (auto& nm : *pn) {
                            std::string bare = nm;
                            while (!bare.empty() && (bare[0] == ':' || bare[0] == '*')) bare.erase(0, 1);
                            if (bare.size() > 1 && bare.substr(1) == ra.s.str()) {
                                matchScope->define(bare, ra.pairVal() ? *ra.pairVal() : Value::boolean(true));
                                break;
                            }
                        }
                        continue;
                    }
                    // (a `:$name` parameter — marked by its leading ':' — is named only)
                    while (pi < pn->size() && ((*pn)[pi].empty() || (*pn)[pi][0] == ':')) pi++;
                    if (pi < pn->size()) matchScope->define((*pn)[pi++], ra);
                }
            }
        auto savedScope = tctx().cur;
        tctx().cur = matchScope;
        // a grammar method may `die` mid-parse (issue #64): the exception is the
        // caller's, the match scope is not
        parsing = true;
        try {
            // A parse goes through the compiled matcher first (GrammarFast.inc;
            // RAKUPP_GRAMMAR_FAST=0 turns it off), which hands back the same
            // tree and the actions to fire, in order. What it cannot take it
            // declines, and a text that does not match, having done nothing;
            // then this is the parse it always was.
            const int fastMode = (ruleArgs && !ruleArgs->empty()) ? 0 : grammarFastMode();
            bool fastDone = false;
            lazyBuild = fastMode == 1;
            if (fastMode) gm.adoptImage();
            struct ImageKeep {
                GrammarMatcher& gm; bool on;
                ~ImageKeep() { if (on && !std::uncaught_exceptions()) gm.stashImage(); }
            } imageKeep{gm, fastMode != 0};
            if (fastMode) {
                ParseNode ftree; long fend = -1;
                std::vector<ParseNode> ffires;
                if (gm.fastParse(input, startRule, subparse, ftree, fend, startPos, ffires)) {
                    if (fastMode == 1 && fend < 0) {
                        // the grammar's own code ran and the text did not
                        // match: that was the parse, it is not run again
                        matched = false; fastDone = true;
                    }
                    else if (fastMode == 1) {
                        for (auto& f : ffires) gm.hooks.onRule(std::move(f));
                        tree = std::move(ftree); endPos = fend; matched = true;
                        fastDone = true;
                    }
                    else {
                        // check: the old matcher decides; say where the two differ
                        std::vector<ParseNode> sfires;
                        auto origOnRule = gm.hooks.onRule;
                        if (origOnRule)
                            gm.hooks.onRule = [&sfires, origOnRule](ParseNode pn) { sfires.push_back(pn); origOnRule(std::move(pn)); };
                        matched = gm.parse(input, startRule, subparse, tree, endPos, startPos);
                        gm.hooks.onRule = origOnRule;
                        fastDone = true;
                        std::string why;
                        if (!matched) why = "the compiled matcher matched and parse() did not";
                        else if (fend != endPos) why = "end " + std::to_string(fend) + " / " + std::to_string(endPos);
                        else if (!parseNodeSame(ftree, tree, why)) {}
                        else if (ffires.size() != sfires.size())
                            why = "fired " + std::to_string(ffires.size()) + " / " + std::to_string(sfires.size());
                        else
                            for (size_t i = 0; i < ffires.size() && why.empty(); i++)
                                if (!parseNodeSame(ffires[i], sfires[i], why)) why = "firing " + std::to_string(i) + ": " + why;
                        static std::atomic<long> checked{0};
                        ++checked;
                        if (!why.empty())
                            std::cerr << "[grammar-fast] MISMATCH " << (g ? g->name : std::string("?")) << "." << startRule
                                      << " on " << input.size() << " bytes: " << why << "\n";
                        else if (std::getenv("RAKUPP_GRAMMAR_FAST_TRACE"))
                            std::cerr << "[grammar-fast] same (" << ffires.size() << " fired)\n";
                    }
                }
            }
            if (!fastDone) {
                static const bool fastTrace = std::getenv("RAKUPP_GRAMMAR_FAST_TRACE") != nullptr;
                const auto t0 = std::chrono::steady_clock::now();
                matched = gm.parse(input, startRule, subparse, tree, endPos, startPos);
                if (fastTrace)
                    std::cerr << "[grammar-fast] parse(): "
                              << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() << " ms\n";
            }
        }
        catch (...) { parsing = false; tctx().cur = savedScope; throw; }
        parsing = false;
        if (consumedEnd) *consumedEnd = matched ? endPos : -1;
        // G1: publish the highwater for rakupp-parse-diagnosis — byte offset
        // to CHARACTER position here, where the input is at hand. A success
        // clears it; a stale diagnosis must not outlive the parse it names.
        if (!matched && gm.hwPos >= 0) {
            long cp = 0;
            for (long b = 0; b < gm.hwPos && b < (long)input.size(); b++)
                if (((unsigned char)input[b] & 0xC0) != 0x80) cp++;
            grammarParseDiag() = {true, cp, gm.hwRule};
        }
        else grammarParseDiag() = {};
        if (!matched) {
            // the parse FAILED, but the subrules that completed have fired their
            // actions already, during the match, and a later failure does not
            // unfire them (HTTP::Header relies on the side effects of exactly
            // such a parse)
            tctx().cur = savedScope;
            setMatchVar(Value::nil()); return Value::nil();
        }
        // Success. A rule reached only through a non-capturing call (`<.ws>` →
        // `<.comment>` → `<unclosed-comment>`, CSS::Grammar's unterminated-
        // comment warning) leaves no node in the tree, and Rakudo fires its
        // action all the same: it fired when it completed. The build below
        // fires what is left, and takes the rest as the parse built it.
        // build with the match scope still current: a deferred `{ make … }`
        // may read the rule's `:my` vars (Cro's route matcher makes `$cap`)
        Value mv;
        // Without actions, nothing happens at a node but the filing of its
        // captures, so that can wait until somebody reads them.
        if (lazyBuild && !haveActions && pendingMakes->empty() && pendingMakeCode->empty()) {
            auto cx = std::make_shared<MatchLazyCtx>();
            cx->tree = std::move(tree); cx->target = targetStr;
            mv = lazyMatch(cx, std::string(), cx->tree);
        }
        else
        try { mv = build(tree); }
        catch (...) { tctx().cur = savedScope; throw; }
        tctx().cur = savedScope;
        setMatchVar(mv);
        return mv;
    }
}

// Shared hyper-operator core for every spelling (`>>op<<`, `»op«`, and the
// bracketed `>>[&op]<<` form). A `>>` on the left / `<<` on the right marks
// that side STRICT — it dictates the shape; a dwimmy side is CYCLED to the
// strict length (truncating when longer), but a strict SCALAR facing a list
// dies, as does a dwimmy side that is known-infinite in a position where no
// finite side dictates the length. Hash keysets follow Rakudo: both strict →
// union, one strict → that side's keys, both dwimmy → intersection.
// the infix a hyper is applying, for X::HyperOp::NonDWIM's `operator`
thread_local const std::string* g_hyperOpName = nullptr;

Value Interpreter::hyperCore(Value& l, Value& r, bool strictL, bool strictR,
        const std::function<Value(const Value&, const Value&, Value*, Value*)>& apply,
        Value* lroot, Value* rroot, bool wantSlots) {
    // A shaped operand distributes over its LEAVES, and the result is the flat
    // list of them: `@a[3;2] >>+>> 1` is (2, 3, 4, 5, 6, 7), not three rows.
    // Done once here rather than in deepApply, which recurses on plain rows.
    Value lflat, rflat;
    if (isMultiDimShaped(l)) { lflat = Value::array(shapedLeaves(l)); lflat.isList = true; l = lflat; }
    if (isMultiDimShaped(r)) { rflat = Value::array(shapedLeaves(r)); rflat.isList = true; r = rflat; }
    // a Hash to walk, and not an engine object kept in one: a Failure or a
    // DateTime is a single item (its slots were operated on as if values)
    const auto keyed = [](const Value& v) { return v.t == VT::Hash && v.hash() && !opaqueHashKind(v.hashKind); };
    // element-level distribution: a Pair keeps its key and ops its value; a
    // nested array/hash element recurses with the same marker rules — so
    // ([1,2],[3,[4,5]]) »+« ([6,7],[8,[9,10]]) distributes deeply, and a hash
    // sitting in an array ops its VALUES against the other side's element.
    std::function<Value(const Value&, const Value&, Value*, Value*)> deepApply =
        [&](const Value& x, const Value& y, Value* xs, Value* ys) -> Value {
        bool xP = x.t == VT::Pair, yP = y.t == VT::Pair;
        if (xP || yP) {
            const std::string_view key = xP ? x.s : y.s;
            const Value& xv = xP && x.pairVal() ? *x.pairVal() : x;
            const Value& yv = yP && y.pairVal() ? *y.pairVal() : y;
            return Value::pair(std::string(key), deepApply(xv, yv, nullptr, nullptr));
        }
        bool xC = (x.t == VT::Array && x.arr()) || x.t == VT::Range || keyed(x);
        bool yC = (y.t == VT::Array && y.arr()) || y.t == VT::Range || keyed(y);
        if (xC || yC) {
            Value x2 = x, y2 = y;
            Value res = hyperCore(x2, y2, strictL, strictR, apply);
            // an itemized [..] operand yields an itemized (mutable) Array result
            if (res.t == VT::Array && ((x.t == VT::Array && !x.isList) ||
                                       (y.t == VT::Array && !y.isList)))
                res.isList = false;
            return res;
        }
        return apply(x, y, xs, ys);
    };
    auto dwimDie = [&](size_t le = 0, size_t re = 0) -> RakuError {
        const std::string opn = g_hyperOpName ? *g_hyperOpName : std::string();
        Value opv = Value::any();
        if (!opn.empty()) {
            if (Value* f = tctx().cur->find("&infix:<" + opn + ">")) opv = *f;
            else {   // a built-in infix: a routine value that answers its name
                opv = Value::closure([](ValueList&) { return Value::nil(); });
                opv.code()->ciM().name = "infix:<" + opn + ">";
            }
        }
        const std::string msg = "Lists on either side of non-dwimmy hyperop of infix:<" + opn +
            "> are not of the same length\nleft: " + std::to_string(le) + " elements, right: " +
            std::to_string(re) + " elements";
        return RakuError{makeTypedEx("X::HyperOp::NonDWIM",
            {{"left-elems", Value::integer((long long)le)}, {"right-elems", Value::integer((long long)re)},
             {"operator", opv}, {"recursing", Value::boolean(false)}}, msg), msg};
    };
    static const std::set<std::string> settyKinds = {
        "Set", "SetHash", "Bag", "BagHash", "Mix", "MixHash"};
    // rebuild a per-key result with the source hash's kind (SetHash/BagHash/…
    // re-coerce their counts exactly like `%h is Kind = pairs` does)
    auto hashOut = [&](const std::vector<std::pair<std::string, Value>>& pairs,
                       const Value& src) -> Value {
        if (src.t == VT::Hash && settyKinds.count(src.hashKind)) {
            ValueList pl;
            for (auto& kv : pairs) {   // (the key is the element, which either side may hold)
                pl.push_back(Value::pair(kv.first, kv.second));
                const Value& at = src.hash()->count(kv.first) ? src : r;
                if (at.t == VT::Hash && at.hash()) {
                    auto it = at.hash()->find(kv.first);
                    if (it != at.hash()->end() && quantValueType(at.hashKind.str()))
                        pl.back().pairKeyRawM() = quantElem(*at.hash(), kv.first, it->second);
                    else if (const Value* ok = at.hash()->objKey(kv.first)) pl.back().pairKeyRawM() = std::make_shared<Value>(*ok);
                }
            }
            return makeBaggy(pl, src.hashKind);
        }
        Value out = Value::makeHash();
        if (src.t == VT::Hash) out.hashKind = src.hashKind; else out.hashKind.clear();
        // A hyper over a TYPED or OBJECT-KEYED hash answers the same flavour:
        // `my Cool %a; %a >>~<< %b` is a Hash[Cool] and `my %a{Any}` stays
        // Hash[Any,Any]. Only hashKind travelled, so every result came back a
        // plain Hash.
        if (src.t == VT::Hash) { out.ofTypeM() = src.ofType(); out.objKeyed = src.objKeyed; }
        for (auto& kv : pairs) {
            (*out.hash())[kv.first] = kv.second;
            const Value* ok = src.t == VT::Hash ? src.hash()->objKey(kv.first) : nullptr;
            if (!ok && r.t == VT::Hash && r.hash()) ok = r.hash()->objKey(kv.first);
            if (ok) out.hash()->setObjKey(kv.first, *ok);
        }
        return out;
    };
    bool lHash = keyed(l);
    bool rHash = keyed(r);
    if (lHash && rHash) {
        std::vector<std::pair<std::string, Value>> pairs;
        auto lval = [&](const std::string& k) { auto it = l.hash()->find(k); return it != l.hash()->end() ? it->second : Value::any(); };
        auto rval = [&](const std::string& k) { auto it = r.hash()->find(k); return it != r.hash()->end() ? it->second : Value::any(); };
        auto lslot = [&](const std::string& k) -> Value* { auto it = l.hash()->find(k); return it != l.hash()->end() ? &it->second : nullptr; };
        auto rslot = [&](const std::string& k) -> Value* { auto it = r.hash()->find(k); return it != r.hash()->end() ? &it->second : nullptr; };
        auto applyK = [&](const std::string& k) {
            pairs.push_back({k, deepApply(lval(k), rval(k), lslot(k), rslot(k))});
        };
        if (strictL && strictR) { // union — a strict side may not be shrunk
            for (auto& kv : *l.hash()) applyK(kv.first);
            for (auto& kv : *r.hash()) if (!l.hash()->count(kv.first)) applyK(kv.first);
        }
        else if (strictL) for (auto& kv : *l.hash()) applyK(kv.first);
        else if (strictR) for (auto& kv : *r.hash()) applyK(kv.first);
        else { // both dwimmy → intersection
            for (auto& kv : *l.hash()) if (r.hash()->count(kv.first)) applyK(kv.first);
        }
        return hashOut(pairs, l);
    }
    if (lHash || rHash) {
        // hash ⨯ scalar / scalar ⨯ hash: the scalar side must be dwimmy
        // (it's "extended" over every key); a strict scalar side dies.
        Value& h = lHash ? l : r;
        if (lHash ? strictR : strictL) throw dwimDie();
        std::vector<std::pair<std::string, Value>> pairs;
        for (auto& kv : *h.hash())
            pairs.push_back({kv.first, lHash ? deepApply(kv.second, r, &kv.second, rroot)
                                             : deepApply(l, kv.second, lroot, &kv.second)});
        return hashOut(pairs, h);
    }
    // a CArray operand hypers over its DECODED elements (`@vector <<*>> @vector`
    // is the pure norm in Math::DistanceFunctions) — as one item it reached
    // applyArith, which tried to numify the raw byte string
    auto carrayList = [](Value& v) {
        if (v.t == VT::Str && v.hashKind == "CArray") {
            Value out = Value::array(); out.isList = true;
            std::string et = v.enumName().empty() ? std::string("int64") : v.enumName().str();
            int w = Interpreter::ncElemSize(et);
            long long n = w > 0 ? (long long)(v.s.size() / (size_t)w) : 0;
            for (long long i = 0; i < n; i++)
                out.arr()->push_back(Interpreter::ncReadElem((long long)(uintptr_t)v.s.data(), et, i));
            v = out;
        }
    };
    carrayList(l); carrayList(r);
    // an object that IS an array (`class Vector is Array`) hypers over the
    // elements it boxes
    auto unboxList = [](Value& v) {
        if (v.t == VT::Object && v.obj() && v.obj()->hasBoxed && v.obj()->boxed().t == VT::Array)
            { Value unboxed = v.obj()->boxed(); v = std::move(unboxed); }
    };
    unboxList(l); unboxList(r);
    forceLazy(l); forceLazy(r);   // a gather operand: its elements
    bool lIter = l.t == VT::Array || l.t == VT::Range;
    bool rIter = r.t == VT::Array || r.t == VT::Range;
    auto isInf = [](const Value& v) {
        if (v.t == VT::Range && v.rTo() >= 9000000000000000000LL) return true;
        if (v.t == VT::Array && v.ext())
            return std::static_pointer_cast<LazySeqState>(v.ext())->infinite;
        return false;
    };
    bool lInf = isInf(l), rInf = isInf(r);
    if (lInf || rInf) {
        // an infinite side is fine only where a finite STRICT side dictates n
        bool ok = (lInf && !rInf && !strictL && strictR && rIter) ||
                  (rInf && !lInf && strictL && !strictR && lIter);
        if (!ok) {
            const std::string side = lInf && rInf ? "both" : lInf ? "left" : "right";
            throwTypedV("X::HyperOp::Infinite", {{"side", Value::str(side)}},
                std::string("Lists on ") + (lInf && rInf ? "both sides" : lInf ? "left side" : "right side") +
                " of hyperop are known to be infinite");
        }
    }
    // ONE level of elements — nested arrays stay whole so deepApply distributes
    // into them (flatten() would destroy the shape)
    ValueList la, ra;
    if (!lInf) la = l.t == VT::Array && l.arr() ? *l.arr() : lIter ? l.flatten() : ValueList{l};
    if (!rInf) ra = r.t == VT::Array && r.arr() ? *r.arr() : rIter ? r.flatten() : ValueList{r};
    // An EMPTY side annihilates: `True »+» ()` and `() «+« True` are both (),
    // never a length complaint. Only the doubly-strict `»+«` still objects to
    // the mismatch, which is the one shape Rakudo throws on.
    if (!lInf && !rInf && (la.empty() || ra.empty()) && !(strictL && strictR)) {
        Value empty = Value::array();
        const Value& sh = lIter ? l : r;
        empty.isList = !(sh.t == VT::Array && !sh.isList);
        return empty;
    }
    // `(1, 2, 3, *)` — a trailing Whatever extends the list by repeating its
    // last element to whatever length the other side needs
    bool lStar = !lInf && la.size() >= 2 && la.back().t == VT::Whatever;
    bool rStar = !rInf && ra.size() >= 2 && ra.back().t == VT::Whatever;
    if (lStar || rStar) {
        if (lStar) la.pop_back();
        if (rStar) ra.pop_back();
        size_t want = lStar && rStar ? std::max(la.size(), ra.size())
                    : lStar ? ra.size() : la.size();
        if (lStar) while (la.size() < want) la.push_back(la.back());
        if (rStar) while (ra.size() < want) ra.push_back(ra.back());
        if (!lStar && la.size() < want && !strictL) { size_t k = la.size(); for (size_t i = 0; la.size() < want; i++) la.push_back(la[i % k]); }
        if (!rStar && ra.size() < want && !strictR) { size_t k = ra.size(); for (size_t i = 0; ra.size() < want; i++) ra.push_back(ra[i % k]); }
    }
    size_t n;
    if (lInf) n = ra.size();
    else if (rInf) n = la.size();
    else if (lStar || rStar) n = std::min(la.size(), ra.size());
    else if (strictL && strictR) {
        if (la.size() != ra.size()) throw dwimDie(la.size(), ra.size());
        n = la.size();
    }
    else if (strictL) { if (!lIter && rIter) throw dwimDie(la.size(), ra.size()); n = la.size(); }
    else if (strictR) { if (!rIter && lIter) throw dwimDie(la.size(), ra.size()); n = ra.size(); }
    else n = std::max(la.size(), ra.size());
    // materialize the first n elements of an infinite side (cycle unit / count-up)
    auto fill = [&](const Value& v, ValueList& out) {
        if (v.t == VT::Range) {
            long long lo = v.rFrom() + (v.rExFrom() ? 1 : 0);
            for (size_t i = out.size(); i < n; i++) out.push_back(Value::integer(lo + (long long)i));
        }
        else if (v.arr()) {
            out = *v.arr();
            auto st = std::static_pointer_cast<LazySeqState>(v.ext());
            while (out.size() < n && st->appendNext(out)) {}
        }
    };
    if (lInf) fill(l, la);
    if (rInf) fill(r, ra);
    // element slots line up only when flatten() mirrored the raw array
    bool lSlot = wantSlots && l.t == VT::Array && l.arr() && l.arr()->size() == la.size();
    bool rSlot = wantSlots && r.t == VT::Array && r.arr() && r.arr()->size() == ra.size();
    // The result MIRRORS the left operand's shape, as Rakudo does: an Array in
    // gives an Array out (`@a >>+>> @b` gists `[8 10]`), a List in gives a List
    // (`(6,8) >>+>> @b` gists `(8 10)`). rakupp always answered a List.
    // …but only a side that IS a collection can dictate a shape: with a scalar
    // on the left (`3 <<~>> @a`) the RIGHT operand does, so that is an Array —
    // which is 1000 assertions of S03-metaops/infix.t on its own, and was
    // invisible while is-deeply compared an Array and a List as equal.
    const Value& shaper = lIter ? l : r;
    Value out = Value::array();
    out.isList = !(shaper.t == VT::Array && !shaper.isList);
    for (size_t i = 0; i < n && !la.empty() && !ra.empty(); i++) {
        const Value& x = la[i % la.size()];
        const Value& y = ra[i % ra.size()];
        Value* xs = lSlot ? &(*l.arr())[i % la.size()] : (!lIter ? lroot : nullptr);
        Value* ys = rSlot ? &(*r.arr())[i % ra.size()] : (!rIter ? rroot : nullptr);
        out.arr()->push_back(deepApply(x, y, xs, ys));
    }
    return (!lIter && !rIter && out.arr()->size() == 1) ? (*out.arr())[0] : out;
}

// ---------------------------------------------------------------------------
// Native kernels for the hyper operators (hyperNumericInfix and
// hyperNumericMethod in the header).
//
// `@a »*« @b` over a million Nums is a million trips down hyperCore's element
// walk, each through two std::function layers into the generic operator
// ladder; over machine numbers the same work is a tight loop. A kernel runs
// only where nothing it meets can change the answer: every element a plain
// machine Int or Num (the value alone — no BigInt, native tag, enum,
// allomorph or mixin), the operator or method a built-in one that nothing
// lexical shadows and no `augment` extends, and every result the one the
// generic path gives, bit for bit. Anything else — an Int overflow, a division
// by zero, an Int/Int division (a Rat), a nested list, a Junction — and the
// kernel declines, having changed nothing, and the generic path runs.
//
// No user code runs in them, so a long operand is split over threads without
// changing anything a program can observe.
//
// RAKUPP_NO_KERNELS=1 turns them off with the other kernels (A/B and gates);
// RAKUPP_HYPER_THREADS=N caps their threads (1: serial). RAKUPP_GIL=1, the
// threading escape hatch, keeps them serial too.
// ---------------------------------------------------------------------------
namespace {

const bool g_hyperKernelsOff = [] {
    const char* e = std::getenv("RAKUPP_NO_KERNELS");
    return e && *e && *e != '0';
}();
// RAKUPP_KERNEL_TRACE=1: each hyper kernel that runs or declines (stderr), as
// for the routine and loop kernels
const bool g_hyperKernelTrace = [] {
    const char* e = std::getenv("RAKUPP_KERNEL_TRACE");
    return e && *e && *e != '0';
}();

// N-1 resident threads and the caller. One job at a time: a second caller (a
// worker doing a long hyper of its own) runs its job serially rather than wait
// for the first. Never destroyed: its threads sleep on a condition variable
// until the process ends.
class HyperPool {
public:
    static HyperPool& get() {
        static HyperPool* p = new HyperPool();
        return *p;
    }
    size_t width() const { return width_.load(std::memory_order_relaxed); }
    // body(c) for every c in [0, chunks), spread over the pool and this thread;
    // false when it all ran here instead
    bool run(size_t chunks, const std::function<void(size_t)>& body) {
        if (chunks > 1 && width() > 1 && (long long)::getpid() == pid_ && busy_.try_lock()) {
            std::lock_guard<std::mutex> job(busy_, std::adopt_lock);
            if (start()) {
                {
                    std::lock_guard<std::mutex> lk(m_);
                    job_ = &body;
                    chunks_ = chunks;
                    next_.store(0);
                    active_ = spawned_;
                    gen_++;
                }
                cv_.notify_all();
                for (size_t c; (c = next_.fetch_add(1)) < chunks;) body(c);
                std::unique_lock<std::mutex> lk(m_);
                done_.wait(lk, [&] { return active_ == 0; });
                job_ = nullptr;
                return true;
            }
        }
        for (size_t c = 0; c < chunks; c++) body(c);
        return false;
    }
private:
    HyperPool() : pid_((long long)::getpid()) {
        size_t w = std::thread::hardware_concurrency();
        if (const char* e = std::getenv("RAKUPP_HYPER_THREADS")) {
            long v = std::atol(e);
            if (v > 0) w = (size_t)v;
        }
        const char* g = std::getenv("RAKUPP_GIL");
        const char* p = std::getenv("RAKUPP_PARALLEL");
        if ((g && *g && std::string(g) != "0") || (p && std::string(p) == "0")) w = 1;
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
        w = 1;   // (std::thread's constructor throws there)
#endif
        width_.store(std::max<size_t>(1, std::min<size_t>(w, 64)));
    }
    // the threads, on first use (busy_ held); false — serial from then on —
    // when none would start
    bool start() {
        if (!started_) {
            started_ = true;
            for (size_t k = 1; k < width(); k++) {
                try { std::thread([this] { loop(); }).detach(); spawned_++; }
                catch (const std::system_error&) { break; }
            }
            width_.store(spawned_ + 1);
        }
        return spawned_ > 0;
    }
    void loop() {
        uint64_t seen = 0;
        std::unique_lock<std::mutex> lk(m_);
        for (;;) {
            cv_.wait(lk, [&] { return gen_ != seen; });
            seen = gen_;
            const std::function<void(size_t)>* job = job_;
            const size_t chunks = chunks_;
            lk.unlock();
            for (size_t c; (c = next_.fetch_add(1)) < chunks;) (*job)(c);
            lk.lock();
            if (--active_ == 0) done_.notify_one();
        }
    }
    std::atomic<size_t> width_{1};
    size_t spawned_ = 0;
    bool started_ = false;
    long long pid_;   // a forked child has none of the threads: it runs serially
    std::mutex busy_, m_;
    std::condition_variable cv_, done_;
    uint64_t gen_ = 0;
    const std::function<void(size_t)>* job_ = nullptr;
    size_t chunks_ = 0, active_ = 0;
    std::atomic<size_t> next_{0};
};

// body(begin, end) over [0, n), in equal chunks over the pool once n is long
// enough to pay for waking it; answers how many threads it ran on
constexpr size_t kHyperGrain = 16384;
size_t hyperFor(size_t n, const std::function<void(size_t, size_t)>& body) {
    const size_t chunks = std::min(HyperPool::get().width(), n / kHyperGrain);
    if (chunks <= 1) { body(0, n); return 1; }
    return HyperPool::get().run(chunks, [&](size_t c) { body(n * c / chunks, n * (c + 1) / chunks); })
               ? chunks : 1;
}

// A number a kernel computes on, read off one element
struct KNum { bool isInt; long long i; double d; };

// a plain machine Int or Num: the value alone
inline bool kLeaf(const Value& v, KNum& k) {
    if (v.x_ || v.pk_ != PK::None || v.natBits() || v.natSigned || v.natFloat || v.b || v.isList ||
        !v.enumName().empty() || !v.enumType().empty() || !v.hashKind.empty() || !v.s.empty())
        return false;
    if (v.t == VT::Int) { k.isInt = true; k.i = v.i; return true; }
    if (v.t == VT::Num) { k.isInt = false; k.d = v.n; return true; }
    return false;
}

// One operand of a kernel: a list of numbers, or one number the other side's
// length extends
struct KSide {
    const Value* one = nullptr;         // a single number
    const Value* elems = nullptr;       // a list's elements
    const PackedArr* packed = nullptr;  // a native array still in its words
    long long lo = 0;                   // an integer Range: lo, lo+1, …
    size_t n = 1;
    bool iter = false;
    bool at(size_t i, KNum& k) const {
        if (elems) return kLeaf(elems[i], k);
        if (one) return kLeaf(*one, k);
        if (packed) {
            if (packed->isNum) { k.isInt = false; std::memcpy(&k.d, &packed->w[i], 8); }
            else { k.isInt = true; k.i = packed->w[i]; }
            return true;
        }
        k.isInt = true; k.i = lo + (long long)i;
        return true;
    }
};

bool kSide(const Value& v, KSide& s) {
    if (v.t == VT::Array) {
        // (a Junction is a tagged Array; a lazy, shaped or packed-but-unpacked
        // list has rules of its own)
        if (!v.enumName().empty() || v.ext() || isMultiDimShaped(v)) return false;
        if (v.packedLive()) {
            s.packed = v.packed();
            s.n = s.packed->w.size();
        }
        else if (v.pk_ == PK::List) {
            const ValueList* a = v.arr();
            s.elems = a->data();
            s.n = a->size();
        }
        else return false;
        s.iter = true;
        return true;
    }
    if (v.t == VT::Range) {
        if (v.rNum() || v.ext() || v.big() || v.ofType() == "Str" || v.rTo() >= 9000000000000000000LL)
            return false;
        const long long lo = v.rFrom() + (v.rExFrom() ? 1 : 0), hi = v.rTo() - (v.rExTo() ? 1 : 0);
        if (hi < lo || (unsigned long long)hi - (unsigned long long)lo >= (1ULL << 32)) return false;
        s.lo = lo;
        s.n = (size_t)((unsigned long long)hi - (unsigned long long)lo) + 1;
        s.iter = true;
        return true;
    }
    KNum k;
    if (!kLeaf(v, k)) return false;
    s.one = &v;
    return true;
}

enum class HOp : unsigned char { Add, Sub, Mul, Div, Lt, Le, Gt, Ge, Eq, Ne, None };

HOp hyperOpCode(const std::string& op) {
    if (op.size() == 1)
        switch (op[0]) {
            case '+': return HOp::Add;
            case '-': return HOp::Sub;
            case '*': return HOp::Mul;
            case '/': return HOp::Div;
            case '<': return HOp::Lt;
            case '>': return HOp::Gt;
        }
    if (op.size() == 2 && op[1] == '=')
        switch (op[0]) {
            case '<': return HOp::Le;
            case '>': return HOp::Ge;
            case '=': return HOp::Eq;
            case '!': return HOp::Ne;
        }
    return HOp::None;
}

// One element's answer, constructed at `dst` — or false, with nothing
// constructed, for one the generic path has to give
inline bool hyperApply(HOp op, const KNum& a, const KNum& b, Value* dst) {
    auto put = [dst](Value v) { ::new (static_cast<void*>(dst)) Value(std::move(v)); return true; };
    if (a.isInt && b.isInt) {
        long long z;
        switch (op) {
            case HOp::Add: return !rakupp::add_ovf(a.i, b.i, &z) && put(Value::integer(z));
            case HOp::Sub: return !rakupp::sub_ovf(a.i, b.i, &z) && put(Value::integer(z));
            case HOp::Mul: return !rakupp::mul_ovf(a.i, b.i, &z) && put(Value::integer(z));
            case HOp::Div: return false;   // a Rat
            case HOp::Lt: return put(Value::boolean(a.i < b.i));
            case HOp::Le: return put(Value::boolean(a.i <= b.i));
            case HOp::Gt: return put(Value::boolean(a.i > b.i));
            case HOp::Ge: return put(Value::boolean(a.i >= b.i));
            case HOp::Eq: return put(Value::boolean(a.i == b.i));
            case HOp::Ne: return put(Value::boolean(a.i != b.i));
            case HOp::None: return false;
        }
        return false;
    }
    // an Int against a Num compares exactly in the generic path, past 2**53 too
    if (a.isInt != b.isInt && op >= HOp::Lt) return false;
    const double x = a.isInt ? (double)a.i : a.d, y = b.isInt ? (double)b.i : b.d;
    switch (op) {
        case HOp::Add: return put(Value::number(x + y));
        case HOp::Sub: return put(Value::number(x - y));
        case HOp::Mul: return put(Value::number(x * y));
        case HOp::Div: return y != 0 && put(Value::number(x / y));   // (÷0 is a Failure)
        case HOp::Lt: return put(Value::boolean(x < y));
        case HOp::Le: return put(Value::boolean(x <= y));
        case HOp::Gt: return put(Value::boolean(x > y));
        case HOp::Ge: return put(Value::boolean(x >= y));
        case HOp::Eq: return put(Value::boolean(x == y));
        case HOp::Ne: return put(Value::boolean(x != y));
        case HOp::None: return false;
    }
    return false;
}

// Fill `n` answers in place, over threads when long (`ways`: how many); false
// when any element declined (every slot is constructed either way, as
// appendConstructed needs)
template <class F>
bool hyperFill(ValueList& dst, size_t n, size_t& ways, F&& one) {
    std::atomic<bool> bail{false};
    dst.appendConstructed(n, [&](Value* first, size_t cnt) {
        ways = hyperFor(cnt, [&](size_t b, size_t e) {
            for (size_t i = b; i < e; i++)
                if (bail.load(std::memory_order_relaxed) || !one(i, first + i)) {
                    bail.store(true, std::memory_order_relaxed);
                    for (; i < e; i++) ::new (static_cast<void*>(first + i)) Value();
                    break;
                }
        });
    });
    return !bail.load();
}

enum class HMeth : unsigned char { Sqrt, Abs, Exp, Sin, Cos, Tan, Asin, Acos, Atan, Sinh, Cosh, Tanh,
                                   Log, Log2, Log10, Floor, Ceiling, Round, Truncate, Sign, None };

HMeth hyperMethCode(const std::string& m) {
    static const std::unordered_map<std::string, HMeth> kMeth = {
        {"sqrt", HMeth::Sqrt}, {"abs", HMeth::Abs}, {"exp", HMeth::Exp},
        {"sin", HMeth::Sin}, {"cos", HMeth::Cos}, {"tan", HMeth::Tan},
        {"asin", HMeth::Asin}, {"acos", HMeth::Acos}, {"atan", HMeth::Atan},
        {"sinh", HMeth::Sinh}, {"cosh", HMeth::Cosh}, {"tanh", HMeth::Tanh},
        {"log", HMeth::Log}, {"log2", HMeth::Log2}, {"log10", HMeth::Log10},
        {"floor", HMeth::Floor}, {"ceiling", HMeth::Ceiling}, {"round", HMeth::Round},
        {"truncate", HMeth::Truncate}, {"sign", HMeth::Sign}};
    auto it = kMeth.find(m);
    return it == kMeth.end() ? HMeth::None : it->second;
}

// The logarithms, the roundings and `.sign`. (Apart from the others, whose
// loop a longer switch slowed by a quarter.)
RAKUPP_NOINLINE bool hyperMethApply2(HMeth m, const KNum& a, Value* dst) {
    auto put = [dst](Value v) { ::new (static_cast<void*>(dst)) Value(std::move(v)); return true; };
    const double x = a.isInt ? (double)a.i : a.d;
    // an Int is whole already, and Inf and NaN round to themselves
    if (m >= HMeth::Floor && m <= HMeth::Truncate && (a.isInt || !std::isfinite(x)))
        return put(a.isInt ? Value::integer(a.i) : Value::number(x));
    // (past a machine word the answer is a BigInt, which no kernel makes)
    const auto whole = [&](double r) { return std::fabs(r) < 9.2e18 && put(Value::integer((long long)r)); };
    switch (m) {
        case HMeth::Floor:    return whole(std::floor(x));
        case HMeth::Ceiling:  return whole(std::ceil(x));
        case HMeth::Round:    return whole(std::floor(x + 0.5));
        case HMeth::Truncate: return whole(std::trunc(x));
        case HMeth::Sign:     return put(std::isnan(x) ? Value::number(NAN) : Value::integer((x > 0) - (x < 0)));
        // (a negative's logarithm is NaN or, under 6.e, a Complex; as rtLogReal)
        case HMeth::Log:   return !(x < 0) && put(Value::number(std::log(x)));
        case HMeth::Log2:  return !(x < 0) && put(Value::number(std::log(x) / std::log(2.0)));
        case HMeth::Log10: return !(x < 0) && put(Value::number(std::log(x) / std::log(10.0)));
        default: return false;
    }
}

inline bool hyperMethApply(HMeth m, const KNum& a, Value* dst) {
    auto put = [dst](Value v) { ::new (static_cast<void*>(dst)) Value(std::move(v)); return true; };
    if (m >= HMeth::Log) return hyperMethApply2(m, a, dst);
    if (m == HMeth::Abs && a.isInt)   // (|LLONG_MIN| is a BigInt)
        return a.i != std::numeric_limits<long long>::min() && put(Value::integer(std::llabs(a.i)));
    const double x = a.isInt ? (double)a.i : a.d;
    switch (m) {
        // a negative square root is NaN or, under 6.e, a Complex
        case HMeth::Sqrt: return !(x < 0) && put(Value::number(std::sqrt(x)));
        case HMeth::Abs:  return put(Value::number(std::fabs(x)));
        case HMeth::Exp:  return put(Value::number(std::exp(x)));
        case HMeth::Sin:  return put(Value::number(std::sin(x)));
        case HMeth::Cos:  return put(Value::number(std::cos(x)));
        case HMeth::Tan:  return put(Value::number(std::tan(x)));
        case HMeth::Asin: return put(Value::number(std::asin(x)));
        case HMeth::Acos: return put(Value::number(std::acos(x)));
        case HMeth::Atan: return put(Value::number(std::atan(x)));
        case HMeth::Sinh: return put(Value::number(std::sinh(x)));
        case HMeth::Cosh: return put(Value::number(std::cosh(x)));
        case HMeth::Tanh: return put(Value::number(std::tanh(x)));
        default: return false;
    }
    return false;
}

}   // namespace

bool Interpreter::hyperNumericInfix(const std::string& op, const Value& l, const Value& r,
                                    bool strictL, bool strictR, Value& out) {
    if (g_hyperKernelsOff) return false;
    const HOp k = hyperOpCode(op);
    if (k == HOp::None) return false;
    KSide L, R;
    if (!kSide(l, L) || !kSide(r, R) || (!L.iter && !R.iter) || L.n == 0 || R.n == 0) return false;
    // The shapes hyperCore gives without cycling or complaint: two lists of one
    // length, or a list and a number on the DWIMMY side. (An empty side, a
    // shorter list, a strict number facing a list: hyperCore's own rules.)
    size_t n;
    if (L.iter && R.iter) {
        if (L.n != R.n) return false;
        n = L.n;
    }
    else if (L.iter) { if (strictR) return false; n = L.n; }
    else { if (strictL) return false; n = R.n; }
    auto declined = [&] {
        if (g_hyperKernelTrace)
            std::fprintf(stderr, "kernel: hyper infix:<%s> over %zu element(s) declined\n", op.c_str(), n);
        return false;
    };
    // Element 0 settles most declines — a Rat or a Str in the list, an Int/Int
    // quotient — before the scope lookup and the allocation below, so a short
    // list the kernel cannot take costs what it did with no kernel at all
    {
        KNum x, y;
        if (!L.at(0, x) || !R.at(0, y)) return declined();
        alignas(Value) unsigned char probe[sizeof(Value)];
        if (!hyperApply(k, x, y, reinterpret_cast<Value*>(probe))) return declined();
        reinterpret_cast<Value*>(probe)->~Value();
    }
    // a lexical &infix:<op> answers element by element in the generic path
    if (lexShadowedInfix(op, l, r)) return false;
    Value res = Value::array();
    size_t ways = 1;
    const bool done = hyperFill(*res.arr(), n, ways, [&](size_t i, Value* dst) {
        KNum x, y;
        return L.at(i, x) && R.at(i, y) && hyperApply(k, x, y, dst);
    });
    if (!done) return declined();
    if (g_hyperKernelTrace)
        std::fprintf(stderr, "kernel: hyper infix:<%s> over %zu element(s) on %zu thread%s\n",
                     op.c_str(), n, ways, ways > 1 ? "s" : "");
    // (the result mirrors the shape of the side that is a list, as hyperCore's)
    const Value& shaper = L.iter ? l : r;
    res.isList = !(shaper.t == VT::Array && !shaper.isList);
    out = std::move(res);
    return true;
}

bool Interpreter::hyperNumericMethod(const Value& inv, const std::string& m, const ValueList& args,
                                     Value& out) {
    if (g_hyperKernelsOff || !args.empty() || !pristineBut(Touch::PlainValue)) return false;
    const HMeth k = hyperMethCode(m);
    if (k == HMeth::None) return false;
    KSide S;
    if (!kSide(inv, S) || !S.iter || S.n == 0) return false;
    auto declined = [&] {
        if (g_hyperKernelTrace)
            std::fprintf(stderr, "kernel: hyper .%s over %zu element(s) declined\n", m.c_str(), S.n);
        return false;
    };
    // (element 0 first, before the allocation: see hyperNumericInfix)
    {
        KNum x;
        if (!S.at(0, x)) return declined();
        alignas(Value) unsigned char probe[sizeof(Value)];
        if (!hyperMethApply(k, x, reinterpret_cast<Value*>(probe))) return declined();
        reinterpret_cast<Value*>(probe)->~Value();
    }
    Value res = Value::array();
    size_t ways = 1;
    const bool done = hyperFill(*res.arr(), S.n, ways, [&](size_t i, Value* dst) {
        KNum x;
        return S.at(i, x) && hyperMethApply(k, x, dst);
    });
    if (!done) return declined();
    if (g_hyperKernelTrace)
        std::fprintf(stderr, "kernel: hyper .%s over %zu element(s) on %zu thread%s\n",
                     m.c_str(), S.n, ways, ways > 1 ? "s" : "");
    // (as hyperMethodEach: an Array in gives an Array out)
    res.isList = isNodalMethod(m) || !(inv.t == VT::Array && !inv.isList);
    out = std::move(res);
    return true;
}

// The CONTAINER an expression denotes, as a proxy — for the two places that bind
// rather than read: `@path.BIND-POS($i, $node)` stores the container, not its
// value, and BinaryHeap's sift-down walks a heap by building exactly such a path
// of aliases. Falls back to the plain value for anything with no container
// behind it, which is what Rakudo's `is raw` binding does too.
Value Interpreter::containerOfExpr(Expr* e) {
    if (!e) return Value::any();
    // an expression that ALREADY holds an alias hands that same alias on, rather
    // than wrapping a second proxy around the slot that holds it
    if (e->kind == NK::NameTerm || e->kind == NK::VarExpr) {
        const std::string& n = e->kind == NK::NameTerm
            ? static_cast<NameTerm*>(e)->name : static_cast<VarExpr*>(e)->name;
        if (tctx().cur)
            if (Value* p = tctx().cur->find(n)) {
                if (p->t == VT::Hash && p->hashKind == "Proxy" && p->hash()) return *p;
                if (e->kind == NK::VarExpr) {
                    // the variable's own container, shared as `:=` shares it: a
                    // cell both names reach. A readonly parameter has none, so
                    // its value gets a cell of its own: the slot still needs a
                    // container, because an element alias taken from it later
                    // (`my \p = @a[i]`) hands the container on rather than
                    // following the position. The env-slot alias is left for
                    // what has no cell (`$_`, an `is rw` link, a slot workers
                    // may be reading): it keeps the frame alive and finds the
                    // name again on every read, through a FETCH call.
                    bool toValue = false;
                    if (PRef<Value> cell = exprVarCell(e, &toValue)) return makeSharedCellProxy(cell);
                    if (toValue) {
                        Value v = *p;
                        v.readonly = v.immutableBind = false;
                        return makeSharedCellProxy(makePayload<Value>(std::move(v)));
                    }
                    for (std::shared_ptr<Env> en = tctx().cur; en; en = en->parent)
                        if (en->local(n)) return makeEnvSlotProxy(en, n);
                }
            }
    }
    if (e->kind == NK::Index) {
        auto* ix = static_cast<Index*>(e);
        if (ix->index && !ix->multiDim) {
            Value* base = nullptr;
            try { base = lvalue(ix->base.get(), /*asInvocant=*/true); } catch (RakuError&) { base = nullptr; }
            if (base && !ix->isHash && base->t == VT::Array && base->arr() && !base->shape()) {
                if (PRef<ValueList> arr = base->arrS()) {
                    Value kv = eval(ix->index.get());
                    if (kv.t == VT::Code && kv.code() && kv.code()->ci().isWhateverCode)
                        kv = callCallable(kv, ValueList{Value::integer((long long)arr->size())});
                    long long i = kv.toInt();
                    if (i < 0) negIndexThrow(i);
                    if (i >= 0) {
                        if (i >= (1LL << 20)) growToIndexCheck(i);   // (an index past the machine's memory)
                        while ((long long)arr->size() <= i) arr->push_back(Value::any());
                        size_t at = (size_t)i;
                        // the slot may itself hold an alias — pass that one along
                        if ((*arr)[at].t == VT::Hash && (*arr)[at].hashKind == "Proxy" && (*arr)[at].hash())
                            return (*arr)[at];
                        return makeArraySlotProxy(arr, at);
                    }
                }
            }
        }
    }
    return eval(e);
}

// The lexical `&infix:<op>` that shadows a built-in of the same spelling, or
// null. Only reached when the filter admits the spelling, so the key is
// built in a reused buffer rather than a fresh string per operator.
// The name half of the lookup, with no operands to judge — what the WhateverCode
// curry needs, because it must resolve the shadow where `* cmp *` was WRITTEN.
Value* Interpreter::lexInfixLookup(const std::string& op) {
    if (!tctx().cur || !lexShadowPossible(op)) return nullptr;
    static thread_local std::string key;
    key.assign("&infix:<").append(op).append(">");
    Value* f = tctx().cur->find(key);
    // Only an anonymous binding is a lexical shadow; a declared `sub infix:<op>`
    // carries its own name and belongs to the multi-dispatch path (see the
    // g_lexShadowMask note in Interpreter.h).
    if (f && f->t == VT::Code && f->code() && !f->code()->ci().name.empty() &&
        (f->code()->ci().isMultiDispatcher || f->code()->ci().isMultiCandidate || f->code()->ci().isProto))
        return nullptr;
    // (`op` is the name the operator was WRITTEN with — Binary::written() — so
    // a `sub infix:<×>` is found for `×` and never for `*`, and its own body's
    // `$a * $b` is the built-in without asking where it is running.)
    return f;
}

Value* Interpreter::lexShadowedInfix(const std::string& op, const Value& l, const Value& r) {
    if (!tctx().cur || !g_lexShadowMask.load(std::memory_order_relaxed)) return nullptr;
    // `* cmp *` still CURRIES into a WhateverCode (applyArith builds it) — the
    // shadowing lexical applies when that closure RUNS, and the run comes back
    // through here with real operands. Intercepting the curry itself would call
    // the user's block once, eagerly, with two Whatevers.
    auto wish = [](const Value& v) {
        return v.t == VT::Whatever || (v.t == VT::Code && v.code() && v.code()->ci().isWhateverCode);
    };
    if (wish(l) || wish(r)) return nullptr;
    return lexInfixLookup(op);
}

// `l ~~ r` (or `!~~`) where l is a VALUE already in hand — a `when` topic, a
// bound argument a `where` clause checks, an element a matcher tests, what a
// variable holds — and never the literal `*` term that Whatever-curries. Rakudo
// decides currying syntactically, so such a value is an ordinary object there:
// `Pair.ACCEPTS(*)` is False and `given * { when Pair {…} }` passes the arm
// over. applyArith cannot see the syntax; the one-shot flag tells it. Raised
// only when it would change anything — a Whatever(Code) on the left — and
// dropped again in case applyBinOp answered without reaching applyArith.
// `$topic ~~ $pair` — Pair.ACCEPTS, in its three shapes (sheet HM-20):
//
//   * a PAIR topic matches when the key ACCEPTS the key and the value the value,
//     so `(a => 1) ~~ (a => Int)` holds and `(a => Int) ~~ (a => 1)` does not;
//   * an ASSOCIATIVE topic looks the key up and matches the value against what
//     it finds — `%(a => 1, b => 2) ~~ (a => 1)` is True, the other keys unread;
//   * anything else calls the key AS A METHOD on the topic and compares the
//     Bools of the answer and the value, so `"abc" ~~ (chars => 3)` is True
//     because both are truthy. A key that names no method is an ERROR, not a
//     False — Rakudo says so in a message that names the mistake, and a `.grep`
//     over a misspelt pair used to come back quietly empty.
bool Interpreter::pairAccepts(const Value& topic, const Value& pair) {
    Value want = pair.pairVal() ? *pair.pairVal() : Value::boolean(true);
    Value key = pair.pairKeyV();
    if (topic.t == VT::Pair) {
        Value tk = topic.pairKeyV();
        Value tv = topic.pairVal() ? *topic.pairVal() : Value::any();
        return matcherAccepts(*this, tk, key) && matcherAccepts(*this, tv, want);
    }
    if (topic.t == VT::Hash && (topic.hashKind.empty() || topic.hashKind == "Map" ||
                                topic.hashKind == "Stash")) {
        Value got = topic.hash() && topic.hash()->count(pair.s) ? topic.hash()->at(pair.s)
                                                               : Value::any();
        return matcherAccepts(*this, got, want);
    }
    // a QuantHash is Associative too: the key's weight (a Set's True) is matched
    if (topic.t == VT::Hash && topic.hash() &&
        (topic.hashKind == "Set" || topic.hashKind == "SetHash" || topic.hashKind == "Bag" ||
         topic.hashKind == "BagHash" || topic.hashKind == "Mix" || topic.hashKind == "MixHash")) {
        const bool setty = topic.hashKind == "Set" || topic.hashKind == "SetHash";
        auto it = topic.hash()->find(hashSubKey(key, &topic));
        Value got = it != topic.hash()->end() ? (setty ? Value::boolean(true) : it->second)
                                               : (setty ? Value::boolean(false) : Value::integer(0));
        if (got.t == VT::Pair && got.pairVal()) got = *got.pairVal();
        return matcherAccepts(*this, got, want);
    }
    try { return methodCall(topic, pair.s.copyText(), {}).truthy() == want.truthy(); }
    catch (RakuError& e) {
        if (e.payload.t == VT::Type && e.payload.s == "X::Method::NotFound")
            throwTypedV("X::Method::NotFound",
                {{"method", Value::str(pair.s)}, {"typename", Value::str(topic.typeName())}},
                "No such method '" + pair.s + "' for invocant of type '" + topic.typeName() +
                "'. Or did you try to smartmatch against a Pair specifically? If so, "
                "then the key of the Pair should be a valid method name, not '" + pair.s + "'.");
        throw;
    }
}
// Smartmatch on two VALUES — what the native backend emits for `~~`/`!~~` and
// for every `when`, so that a compiled match runs the interpreter's rules.
//
// A CALLABLE matcher is invoked with the topic. That arm lives in evalBinary,
// which emitted code never reaches, so compiled `$x ~~ $matcher` fell through to
// applyArith and compared a Code object with a number: `200 ~~ (* > 100)`
// answered False. Everything else goes to smartmatchValue, the value-level entry
// the junction and `where` paths already use — it knows Regex values, Str/object
// ACCEPTS, Pair patterns, junctions, and that a Whatever which ARRIVED as a
// value is a value rather than a curry.
//
// That last point is what issue #96 was: `when * < 1` evaluates to a
// WhateverCode, and handing one to applyArith curried it a SECOND time. The
// result was a Code object — truthy whatever the topic — so the first `when` arm
// always won, and a compiled `given @a[$i] - @a[$i-1] { when * < 1 … }` printed
// the opposite of what the interpreter printed.
// Callable.ACCEPTS calls a ZERO-arity routine with no arguments: `$x ~~ &always`
// where `sub always { True }` asks only the sub (S03-smartmatch/any-callable.t),
// and so is a pointy block of no parameters: `1 ~~ -> { True }` (Rakudo's
// `self.count ?? self($topic) !! self()`). A bare block has its `$_`.
ValueList smartmatchCallArgs(const Value& r, const Value& topic) {
    const Callable* c = r.code();
    // (a compiled routine is a `builtin` whose signature rtSig gave it)
    if (c && !c->ci().isWhateverCode && c->ci().placeholders.empty() && !c->ci().isMethod) {
        if (!c->ci().builtin && !c->ci().isBlock && !c->ci().hadSig && !c->ci().usesArgs && !c->ci().name.empty())
            return {};
        if (c->ci().hadSig && c->ci().params) {
            bool any = false;
            for (auto& p : *c->ci().params) if (!p.named) { any = true; break; }
            if (!any) return {};
        }
    }
    return ValueList{topic};
}

Value Interpreter::smartmatchValue(const std::string& op, const Value& l, const Value& r) {
    if (Value m; r.t == VT::Type && typeMatchMemo(op, l, r, m)) return m;
    if (l.t == VT::Array) l.seqTouch();   // `$s ~~ …` caches a Seq (SeqToken)
    if (!(l.t == VT::Whatever || (l.t == VT::Code && l.code() && l.code()->ci().isWhateverCode) ||
          r.t == VT::Whatever))
        return applyBinOp(op, l, r);
    struct Drop { ~Drop() { Interpreter::valueSmartmatch_ = false; } } drop;
    Interpreter::valueSmartmatch_ = true;
    return applyBinOp(op, l, r);
}
// The value-level smartmatch hooks, out of line on purpose: applyArith's Int/Int
// fast path and the junction collapse above it are hot enough that carrying
// these ~50 lines in the same body cost 3% per eigenstate on the width
// benchmark — the checks never even run there (Int ~~ Int returns earlier),
// so it was pure code layout. Gated by a cheap type test at the call site.
bool valueSmartmatchHook(const std::string& op, const Value& l, const Value& r, Value& out) {
    // `(1, 2) X~~ -> $ { True }`, `[~~]`, `»~~»`, `infix:<~~>(1, &c)`: a
    // Callable matcher is CALLED with the topic, as evalBinary's own arm calls
    // it, since every form that holds VALUES reaches this bottom (rakudo#6793).
    // A Whatever topic is left to curry.
    if (r.t == VT::Code && g_cbInterp && (op == "~~" || op == "!~~")) {
        if (l.t == VT::Whatever || (l.t == VT::Code && l.code() && l.code()->ci().isWhateverCode)) return false;
        Value m = g_cbInterp->callCallable(r, r.code() ? smartmatchCallArgs(r, l) : ValueList{l},
                                           nullptr, false, /*arityCheck=*/true);
        if (op == "~~" && m.t == VT::Match) { out = m; return true; }
        const bool ok = g_cbInterp->boolify(m);
        out = Value::boolean(op == "~~" ? ok : !ok);
        return true;
    }
    // `$x ~~ $obj` where $obj's class defines ACCEPTS — the general hook every
    // matcher type in Raku is built on. It lives HERE, at the bottom that every
    // smartmatch path converges on, and not in evalBinary or applyBinOp: the
    // junction eigenstate loops and the `where`-constraint sites hold VALUES and
    // reach applyArith directly, so a hook any higher was invisible to them.
    // `5 ~~ ($matcher | $other)` and `sub f($x where $matcher)` both answered
    // False without ever calling ACCEPTS, while the same match written out
    // (`5 ~~ $matcher`) and `.grep($matcher)` called it — the hook was in
    // evalBinary, which only the written-out form goes through.
    // The call site places this AFTER applyArith's junction arms, because a
    // junction TOPIC threads first: `any(1, 2) ~~ $matcher` asks the matcher
    // about each eigenstate rather than handing it the junction whole. Only a
    // DEFINED instance takes this road; `$x ~~ SomeClass` stays a type check.
    // Each arm re-tests what the gate already checked: cheap here (this is only
    // reached when the gate passed) and it keeps the helper correct on its own.
    if (r.t == VT::Object && r.obj() && r.obj()->cls && g_cbInterp &&
        (op == "~~" || op == "!~~")) {
        bool hasAccepts = false;
        for (ClassInfo* ci = r.obj()->cls.get(); ci && !hasAccepts; ci = ci->parent.get())
            if (ci->methods.count("ACCEPTS")) hasAccepts = true;
        if (hasAccepts) {
            ValueList one{l};
            // A user's ACCEPTS is usually a MULTI constrained to the types it
            // knows how to match. When the topic is none of them, Rakudo falls
            // back to Mu.ACCEPTS — the ordinary type/identity check — rather
            // than failing to dispatch. Tinky's State accepts only a State, and
            // `$object ~~ $state` (an Object against it) has to answer False,
            // not "No matching multi candidate for method ACCEPTS".
            try {
                Value m = g_cbInterp->methodCall(r, "ACCEPTS", one);
                if (op == "~~" && m.t == VT::Match) { out = m; return true; }
                bool ok = g_cbInterp->boolify(m);
                out = Value::boolean(op == "~~" ? ok : !ok); return true;
            }
            catch (RakuError& e) {
                if (e.message.find("No matching multi candidate for method ACCEPTS") == std::string::npos &&
                    e.message.rfind("Cannot resolve caller ACCEPTS", 0) != 0)
                    throw;
                // fall through to the generic smartmatch below
            }
        }
    }
    // `\(…) ~~ :(…)` — a Signature matches by BINDING the capture to it, which
    // is Signature.ACCEPTS's job. Here for the same reason as the arm above: a
    // signature reached as a VALUE (a junction eigenstate, a `where :(…)`) never
    // passes through evalBinary, and answered False for every capture.
    if (r.t == VT::Hash && r.hashKind == "Signature" && g_cbInterp &&
        (op == "~~" || op == "!~~")) {
        ValueList one{l};
        bool ok = g_cbInterp->boolify(g_cbInterp->methodCall(r, "ACCEPTS", one));
        out = Value::boolean(op == "~~" ? ok : !ok); return true;
    }
    // A NUMERIC matcher smartmatches with `==` — that is Rakudo's
    // `Numeric.ACCEPTS(Any:D \a) { self == a }` — and `==` NUMIFIES the topic, so
    // an object with its own (or a delegated) `method Numeric` matches by the
    // number it answers. Lumberjack tests a log message against a level exactly
    // this way: `$message ~~ $level`, where Message.Numeric hands back the
    // message's own level. Here rather than in evalBinary for the same reason as
    // the two arms above — `$obj ~~ (42 | 99)` and `sub f($x where 42)` were both
    // False because they reach applyArith without passing through evalBinary.
    if (l.t == VT::Object && l.obj() && l.obj()->cls && g_cbInterp &&
        (r.t == VT::Int || r.t == VT::Num || r.t == VT::Rat || r.t == VT::Complex) &&
        (op == "~~" || op == "!~~")) {
        Value nb = bridgeReal(*g_cbInterp, l);
        if (!(nb.t == VT::Object)) {
            bool ok = g_cbInterp->boolify(applyArith("==", nb, r));
            out = Value::boolean(op == "~~" ? ok : !ok); return true;
        }
    }
    return false;
}
// Real-role bridge: a user object that defines .Bridge (or .Numeric) numifies
// through it, so numeric operators work on `class F does Real` instances.
Value bridgeReal(Interpreter& I, const Value& v) {
    if (v.t == VT::Object && v.obj() && v.obj()->cls) {
        // …declared, or DELEGATED: `has FatRat $.fatrat handles <Numeric …>` gives
        // the object the method without putting it in the class's table
        // (FatRatStr is written that way).
        for (const char* nm : {"Bridge", "Numeric"}) {
            if (v.obj()->cls->delegates(nm) || (nm[0] == 'N' && v.obj()->cls->delegates("*")))
                return I.methodCall(v, nm, ValueList{});
            if (Value* m = v.obj()->cls->findMethod(nm)) return I.invokeMethod(*m, v, ValueList{});
        }
    }
    return v;
}

bool topicChanged(const Value& now, const Value& orig);   // InterpreterCore.cpp

// The expression whose CONTAINER the value of `e` is, for an andthen-family
// topic to alias: `e` itself, the target of an assignment (`$x += 1 andthen
// …`, `my $x = 1 andthen …`) or of a `.=`, and down a chain the container its
// last step handed on — a step's `$_` is the one ITS left side handed on, and
// `$x andthen $y andthen $_ = 6` assigns $y. `++$x` and `$x++` hand on a
// value (Rakudo: "Cannot assign to an immutable value"). Null: none known.
static Expr* topicContainerExpr(Expr* e) {
    while (e) {
        if (e->kind == NK::Assign) {
            auto* a = static_cast<Assign*>(e);
            if (a->op == ":=" || a->op == "::=") return nullptr;
            e = a->target.get();
            continue;
        }
        if (e->kind == NK::MethodCall && static_cast<MethodCall*>(e)->mutate) {
            e = static_cast<MethodCall*>(e)->inv.get();
            continue;
        }
        if (e->kind == NK::Binary) {
            auto* b = static_cast<Binary*>(e);
            const bool orelse = b->op == "orelse";
            if (!orelse && b->op != "andthen" && b->op != "notandthen") return e;
            Expr* r = topicContainerExpr(b->rhs.get());
            if (!r || r->kind != NK::VarExpr || static_cast<VarExpr*>(r)->declare) return nullptr;
            if (static_cast<VarExpr*>(r)->name == "$_") { e = b->lhs.get(); continue; }
            // (an `orelse` may equally have handed on its LEFT side)
            return orelse ? nullptr : r;
        }
        return e;
    }
    return nullptr;
}

// Can evaluating `e` NOT write the topic's container? Most right sides only
// read it — `$fh andthen .close`, `$x andthen $s += $_` — and they keep the
// plain copy, which costs nothing to set up; the alias (topicAliasedRhs) costs
// a variable lookup or a write-back check on every evaluation. Conservative: an
// assignment to anything but a plain variable, `.=`, `++`/`--`, s///, a
// block, and `$_` handed to a routine (whose parameter may be `is rw`) or put
// in a list all count as writes, as does any node kind not listed.
// (Run on every evaluation, so it compares characters, not std::strings.)
static bool isTopicVar(const Expr* e) {
    if (!e || e->kind != NK::VarExpr) return false;
    const std::string& n = static_cast<const VarExpr*>(e)->name;
    return n.size() == 2 && n[0] == '$' && n[1] == '_';
}
static bool mutatorMethod(const std::string& m) {
    switch (m.size()) {
        case 3:  return m == "pop";
        case 4:  return m == "push";
        case 5:  return m == "shift" || m == "STORE";
        case 6:  return m == "append" || m == "splice" || m == "delete";
        case 7:  return m == "unshift" || m == "prepend";
        case 8:  return m == "BIND-KEY" || m == "BIND-POS";
        case 10: return m == "ASSIGN-KEY" || m == "ASSIGN-POS";
        default: return false;
    }
}
static bool topicWriteFree(const Expr* e) {
    if (!e) return true;
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit: case NK::AllomorphLit:
        case NK::Whatever: case NK::SelfTerm: case NK::NameTerm: case NK::VarExpr: case NK::RegexLit:
            return true;
        case NK::InterpStr:
            for (auto& p : static_cast<const InterpStr*>(e)->parts) if (!topicWriteFree(p.get())) return false;
            return true;
        case NK::ListExpr:
            for (auto& it : static_cast<const ListExpr*>(e)->items)
                if (isTopicVar(it.get()) || !topicWriteFree(it.get())) return false;
            return true;
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(e);
            const std::string& o = u->op;   // not ++, --, nor a `\` capture
            if ((o.size() == 2 && o[0] == o[1] && (o[0] == '+' || o[0] == '-')) || (o.size() == 1 && o[0] == '\\'))
                return false;
            return topicWriteFree(u->operand.get());
        }
        case NK::Binary: {
            auto* b = static_cast<const Binary*>(e);
            if (b->rhs && b->rhs->kind == NK::SubstLit) return false;   // `$_ ~~ s/a/b/`
            return topicWriteFree(b->lhs.get()) && topicWriteFree(b->rhs.get());
        }
        case NK::Ternary: {
            auto* t = static_cast<const Ternary*>(e);
            return topicWriteFree(t->cond.get()) && topicWriteFree(t->then.get()) && topicWriteFree(t->els.get());
        }
        case NK::Index: {
            auto* ix = static_cast<const Index*>(e);
            return topicWriteFree(ix->base.get()) && topicWriteFree(ix->index.get());
        }
        case NK::Assign: {   // (not a bind: `$y := $_` makes $y the topic's container)
            auto* a = static_cast<const Assign*>(e);
            const std::string& o = a->op;   // `:=` and `::=` both end in `:=`
            if (o.size() >= 2 && o[o.size() - 2] == ':' && o.back() == '=') return false;
            return a->target && a->target->kind == NK::VarExpr && !isTopicVar(a->target.get()) &&
                   topicWriteFree(a->value.get());
        }
        case NK::MethodCall: {
            // …and a method that vivifies an undefined invocant writes it:
            // `$x orelse .push(1)` makes $x an Array (as gatherWritesExpr counts them)
            auto* mc = static_cast<const MethodCall*>(e);
            if (mc->mutate || mutatorMethod(mc->method) || !topicWriteFree(mc->methodExpr.get())) return false;
            for (auto& a : mc->args) if (isTopicVar(a.get()) || !topicWriteFree(a.get())) return false;
            return topicWriteFree(mc->inv.get());
        }
        case NK::Call: {
            auto* c = static_cast<const Call*>(e);
            if (c->callee && !topicWriteFree(c->callee.get())) return false;
            for (auto& a : c->args) if (isTopicVar(a.get()) || !topicWriteFree(a.get())) return false;
            return true;
        }
        default: return false;
    }
}

// The right side of andthen/orelse/notandthen when it may WRITE its topic.
// `$_` is then the left side's CONTAINER, as `with` makes it (issue #185):
// `$x andthen $_ = 5` assigns $x, `@a[0] andthen $_ = 2` the element, and
// `$x notandthen .=new` initialises $x. A scalar variable shares its cell, so
// a write lands at once; an element (or a `$` holding an Array) is written
// back as the right side leaves, and only if `$_` changed, so `%h<k> orelse …`
// does not vivify the key just by testing it. A skipped step's Empty is no
// container at all: `$x andthen … orelse $_ = 6`.
//
// Both right-side runners are functions of their own, each making its scope in
// its ENTRY block, and so is definednessOp below. Written inside
// shortCircuitOp, past its run of early returns for the other operators,
// clang's static estimate put those call sites under its cold threshold (45
// against 325, -Rpass-missed=inline): makeSlabShared<Env> and the `op ==`
// tests stayed out of line, and 8M of `$x andthen $s += $_` took 2.00 s
// against 1.70 s before. Split like this it is 1.78 s; the rest is the
// topicWriteFree walk.
[[gnu::noinline]] static Value topicCopyRhs(Interpreter& I, Expr* rhs, const Value& l) {
    auto scope = makeSlabShared<Env>(); scope->parent = Interpreter::tctx().cur; scope->loopFrame = true; // a `my` in the RHS is the enclosing scope's
    scope->define("$_", l);
    auto saved = Interpreter::tctx().cur; Interpreter::tctx().cur = scope;
    Value r; try { r = I.eval(rhs); } catch (...) { Interpreter::tctx().cur = saved; throw; }
    Interpreter::tctx().cur = saved;
    return r;
}
[[gnu::noinline]] static Value topicAliasedRhs(Interpreter& I, Expr* lhs, Expr* rhs, const Value& l) {
    auto scope = makeSlabShared<Env>(); scope->parent = Interpreter::tctx().cur; scope->loopFrame = true; // a `my` in the RHS is the enclosing scope's
    Expr* head = topicContainerExpr(lhs);
    if (head && lhs->kind == NK::Binary && l.t == VT::Array && l.s == "Slip" && l.arr() && l.arr()->empty())
        head = nullptr;
    bool shared = false, boundToValue = false;
    if (head && head->kind == NK::VarExpr && l.t != VT::Array && l.t != VT::Hash) {
        PRef<Value> cell;
        const std::string& hn = static_cast<VarExpr*>(head)->name;
        if (hn != "$_") cell = I.exprVarCell(head, &boundToValue);
        // …and down a chain, the topic before it: `$x orelse .=new andthen
        // .=new: 43` — only when that `$_` already IS a shared cell, since
        // promoting a loop's own `$_` slot would break its copy-back
        else if (Value* raw = Interpreter::tctx().cur->findRaw("$_"); raw && (raw->isCell() || I.keptTyped(*raw))) {
            if (raw->isCell()) cell = raw->cellS();
            else { scope->define("$_", *raw); shared = true; }   // (a typed variable's Proxy, handed on)
        }
        if (cell && hn != "$_") {   // (a TYPED variable's container comes with its type, as `with`'s does: scalarAliasOf)
            Env* own = nullptr;
            Value* traw = Interpreter::tctx().cur->findRaw(hn, &own);
            scope->define("$_", traw && I.keptTyped(*traw) ? *traw : I.scalarAliasOf(own, hn, cell));
            shared = true;
        }
        else if (cell) { scope->define("$_", Value::cellHolder(cell)); shared = true; }
    }
    // a LITERAL has none to give: `1 andthen $_ = 5` dies, as `with 1 { … }`
    // does, and so does a readonly parameter or `my $x := 42` (exprVarCell's boundToValue)
    if (!shared && head && (boundToValue || head->kind == NK::IntLit || head->kind == NK::NumLit ||
                            head->kind == NK::StrLit || head->kind == NK::InterpStr || head->kind == NK::BoolLit)) {
        Value t = l;
        t.readonly = true;
        scope->define("$_", std::move(t));
        head = nullptr;
    }
    else if (!shared) scope->define("$_", l);
    struct TopicWriteBack {   // however the right side exits
        Interpreter& I; Expr* head; Env* sc; const Value& orig;
        ~TopicWriteBack() {
            if (!head) return;
            // a destructor: a Raku error comparing or storing is swallowed (see TopicAlias)
            try {
                auto it = sc->vars.find("$_");
                if (it == sc->vars.end() || !topicChanged(it->second, orig)) return;
                Value v = it->second;
                if (!I.topicWriteThroughObject(head, v))
                    if (Value* s = I.topicAliasSlot(head, /*skip=*/false, /*allowObject=*/true)) *s = v;
            } catch (...) {}
        }
    } writeBack{I, shared ? nullptr : head, scope.get(), l};
    auto saved = Interpreter::tctx().cur; Interpreter::tctx().cur = scope;
    Value r; try { r = I.eval(rhs); } catch (...) { Interpreter::tctx().cur = saved; throw; }
    Interpreter::tctx().cur = saved;
    // A BLOCK on the right is CALLED with the left value: `'x' andthen -> $a {…}`
    // passes 'x', and `Failure.new(…) orelse -> $f {…}` passes the Failure. Only
    // a block written there — a Code that merely came out of an expression is
    // the answer, not something to invoke. (topicWriteFree sends every block here.)
    if (r.t == VT::Code && r.code() && rhs->kind == NK::BlockExpr) {
        Value arg = l;
        // The left side of an `orelse` may be a FAILURE — that is the usual
        // reason the right side runs — and asking about it is what handles it.
        // Passed on unhandled, it detonated inside the block instead.
        if (arg.t == VT::Hash && arg.hashKind == "Failure" && arg.hash())
            (*arg.hash())["handled"] = Value::boolean(true);
        // a BARE block's `$_` is the topic itself: `$x andthen { $_ = 9 }` assigns $x
        auto* be = static_cast<BlockExpr*>(rhs);
        if (shared && be->params.empty() && !be->isPointy && !be->isSub)
            if (Value* raw = scope->localRaw("$_"); raw && (raw->isCell() || I.keptTyped(*raw))) arg = *raw;
        return I.callCallable(r, ValueList{arg});
    }
    return r;
}

// andthen, orelse and notandthen (a function of its own: see topicCopyRhs).
[[gnu::noinline]] static Value definednessOp(Interpreter& I, const std::string& op, Expr* lhs, Expr* rhs) {
    Value l = I.eval(lhs);
    const bool andthen = op == "andthen";
    bool run = andthen ? I.topicDefined(l) : !I.topicDefined(l); // orelse/notandthen fire on undefined
    if (!run) { // skip the RHS: orelse yields the LHS, andthen/notandthen yield Empty
        if (andthen || op == "notandthen") { Value e = Value::array(); e.isList = true; e.s = "Slip"; return e; }
        return l;
    }
    // a right side that only READS its topic gets a copy (see topicWriteFree)
    return topicWriteFree(rhs) ? topicCopyRhs(I, rhs, l) : topicAliasedRhs(I, lhs, rhs, l);
}

// The operators that do NOT evaluate both sides: which one is skipped depends on
// the other's value, so they take AST nodes rather than values. `R&&` and friends
// reuse this with the operands swapped, which is the whole point — `$n++ R&& 0`
// must leave $n alone.
Value Interpreter::shortCircuitOp(const std::string& op, Expr* lhs, Expr* rhs) {
    if (op == "&&" || op == "and") { Value l = eval(lhs); return boolify(l) ? eval(rhs) : l; }
    if (op == "||" || op == "or")  { Value l = eval(lhs); return boolify(l) ? l : eval(rhs); }
    if (op == "//") { Value l = eval(lhs); return topicDefined(l) ? l : eval(rhs); }
    if (op == "^^" || op == "xor") { // the two-operand form; the CHAIN is walked in evalBinary
        Value a = eval(lhs), c = eval(rhs);
        bool ta = boolify(a), tc = boolify(c);
        if (ta && tc) return Value::nil();
        return ta ? a : c;           // …and with neither true, the LAST operand
    }
    return definednessOp(*this, op, lhs, rhs);
}

Value Interpreter::xxRepeat(Expr* item, Expr* count) {
// list repetition THUNKS its left side: `EXPR xx N` re-evaluates EXPR once
    // per copy (so `rand xx 3` / `(…roll…) xx $N` yield independent results).
    Value rv = eval(count);
    // Only `*` and `+Inf` name an endless repetition. `NaN` and `-Inf` name no
    // count at all, so they are a refusal — the same X::Numeric::CannotConvert
    // `x` already gives. Treating every infinity as endless made `'a' xx -Inf`
    // build a list nothing could stop reading (S03-operators/repeat.t hung in
    // throws-like's diagnostic, which prints the value it was handed).
    rtXxCountCheck(rv);
    if (rv.t == VT::Whatever || (rv.t == VT::Num && std::isinf(rv.n))) {
        // `EXPR xx *` — an endlessly repeating lazy list. The left side is a
        // THUNK on this path too, not one value repeated: `[] xx *` owes each
        // element a FRESH array. Repeating one unit made every key of
        // `my %rows = @!column-name Z=> [] xx *` share a single array, so
        // DBDish's allrows(:hash-of-array) pushed every column into all of them.
        Value a = Value::seq();   // `EXPR xx *` is a Seq too (sheet LA-32)
        auto st = std::make_shared<LazySeqState>(); st->infinite = st->dropsRead = true;   // (it only appends: #263)
        st->hasCount = true; st->countVal = Value::number(INFINITY); // `.count-only` is Inf
        Expr* le = item;
        auto env = tctx().cur;   // the thunk keeps the scope it was written in
        st->appendNext = [this, le, env](ValueList& cache) -> bool {
            auto saved = tctx().cur;
            tctx().cur = env;
            size_t before = cache.size();
            try { rtXxAppend(cache, eval(le), true); } // a Slip replicates its ELEMENTS
            catch (...) { tctx().cur = saved; throw; }
            tctx().cur = saved;
            // An EMPTY slip contributes nothing, so a generator that only ever
            // splices would never advance and a demand for five elements would
            // spin for ever. Rakudo's iterator yields one value per repetition
            // and an empty one yields Nil: `(|() xx *)[^5]` is five Nils.
            if (cache.size() == before) cache.push_back(Value::nil());
            return true;
        };
        {   size_t before = a.arr()->size();
            rtXxAppend(*a.arr(), eval(item), true);
            if (a.arr()->size() == before) a.arr()->push_back(Value::nil());
        }
        a.extM() = st;
        return a;
    }
    long long n = strictInt(rv); // a non-numeric count is X::Str::Numeric, not 0
    // A count past the materialisation cap — `42 xx 9999999999`, `42 xx 2**62`,
    // `42 xx 2**99999` — is generated ON DEMAND with its length recorded, the
    // way Rakudo's iterator does. Building it took as long as the count said
    // and S03-operators/repeat.t's `sink cheaply` subtest never returned.
    if (rv.big() || n > kXxEagerMax) {
        Value a = Value::seq();
        auto st = std::make_shared<LazySeqState>();
        st->dropsRead = true;   // never keep what was read (#263)
        xxCountLaziness(*st, rv.big() != nullptr, n);
        st->hasCount = true; st->countVal = rv.big() ? rv : Value::integer(n);
        Expr* le = item;
        auto env = tctx().cur;
        auto left = std::make_shared<long long>(rv.big() ? -1 : n); // -1: effectively unbounded
        st->appendNext = [this, le, env, left](ValueList& cache) -> bool {
            if (*left == 0) return false;
            if (*left > 0) --*left;
            auto saved = tctx().cur;
            tctx().cur = env;
            size_t before = cache.size();
            try { rtXxAppend(cache, eval(le)); }
            catch (...) { tctx().cur = saved; throw; }
            tctx().cur = saved;
            if (cache.size() == before) cache.push_back(Value::nil());
            return true;
        };
        if (n != 0) { --*left; rtXxAppend(*a.arr(), eval(item));
                      if (a.arr()->empty()) a.arr()->push_back(Value::nil()); }
        a.extM() = st;
        return a;
    }
    Value a = Value::array(); a.isList = true; a.s = "Seq"; // `EXPR xx N` is a Seq (Rakudo)
    for (long long k = 0; k < n; k++) rtXxAppend(*a.arr(), eval(item));
    return a;
}

} // namespace rakupp
