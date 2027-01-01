// GrammarFast.inc — the compiled grammar matcher. It takes every parse it can
// unless RAKUPP_GRAMMAR_FAST=0 says not to (the default since 2026-12-10).
// Included at the end of Regex.cpp: it calls that file's static helpers.
//
// A second matcher for the grammars that need no interpreter while they match:
// tokens and rules made of literals, classes, quantifiers, alternations, named
// captures, lookaheads and calls to other such rules. Each rule body is lowered
// once per parse to a small tree (FNode) and matched in DIRECT style: a node
// that can answer only one way returns where it ended, and a continuation is
// threaded only through the nodes that can answer more than once (an
// alternation with something after it, `%%`, a quantifier that gives back).
//
// The contract is "the same answer as GrammarMatcher::parse, or none":
//   - the ParseNode tree it fills is the one parse() would have filled, node
//     for node, so the interpreter's Match building is untouched;
//   - action firings are LOGGED in completion order instead of run, and the
//     caller replays the log through hooks.onRule once the match is in — the
//     grammars taken here run no code while matching, so nothing can tell
//     "during" from "right after";
//   - anything outside the subset throws FastDecline, at lowering time or in
//     the middle of a match. Nothing has run by then, so the caller simply
//     starts over with parse(). A match that FAILS declines too: parse() then
//     fires what a failed parse fires and notes the highwater.
//
// Semantics are taken from matchNode/matchSubMeta, not from Raku: where the
// two differ (an alternation inside a token is re-entered when what follows it
// fails) this matcher does what matchNode does. RAKUPP_GRAMMAR_FAST=check runs
// both and compares the trees and the firing logs.

namespace rakupp {

int grammarFastMode() {
    static const int mode = [] {
        // On unless asked otherwise: 0 (or off) is the way back to parse()
        // alone, for bisecting; check runs both and compares.
        const char* e = std::getenv("RAKUPP_GRAMMAR_FAST");
        if (!e || !*e) return 1;
        std::string v(e);
        if (v == "check") return 2;
        return v == "0" || v == "off" ? 0 : 1;
    }();
    return mode;
}

namespace {
struct FastDecline { const char* why; };
[[noreturn]] void fastDecline(const char* why) { throw FastDecline{why}; }
// A decline after the program's code has run: parse() cannot be asked instead.
[[noreturn]] void gaveUpAfterCode(const char* why) {
    throw RakuError{Value::typeObj("X::AdHoc"), std::string("the compiled grammar matcher gave up after running code (")
                    + why + "); run with RAKUPP_GRAMMAR_FAST=0 and please report it"};
}
}

struct GrammarFast {
    using Node = Regex::Node;
    using K = Regex::K;
    using NameMeta = GrammarRuleMeta;

    enum class FK : uint8_t { Lit, Class, Any, Leaf, Seq, Alt, Rep, Group, NGroup, Sub, Look, Code, Var, Trim };
    struct FRule;
    // The ASCII bytes a node's match can START with, and whether it can match
    // nothing. Always a superset: it is only ever used to rule a branch OUT.
    struct First {
        uint64_t b[2] = {0, 0};
        bool nullable = false;
        void all() { b[0] = b[1] = ~(uint64_t)0; }
        void add(const First& o) { b[0] |= o.b[0]; b[1] |= o.b[1]; }
        bool has(unsigned char c) const { return (b[c >> 6] >> (c & 63)) & 1; }
    };
    // by[c]: the one branch that can start with the byte c, NONE, or MANY.
    // usable = no branch can match nothing, so a byte really does decide.
    struct Dispatch {
        enum : uint8_t { NONE = 0xFE, MANY = 0xFF };
        bool usable = false;
        uint8_t by[128];
    };
    struct FNode {
        FK k = FK::Leaf;
        bool det = true;            // answers one way only: first() is the whole story
        bool fastClass = false;     // Class: `tbl` decides a one-byte character
        bool possessive = false;    // Rep: grab and never give back
        bool hasSep = false;        // Rep: kids[1] is the separator
        bool bracketAlias = false;  // NGroup: `$<x>=[ … ]` — always a plain span
        bool alsoBare = false;      // Sub: `<a=rule>` records under `rule` too
        bool argCall = false;       // Sub: arguments, or a rule with parameters (callArgs)
        bool method = false;        // Sub: an ordinary method of the grammar (callMethod)
        bool inl = false;           // Sub: `<$var>` / `<{ code }>`, a pattern that is called (callInline)
        bool backref = false;       // Var: `$<name>` / `$0`, read off the frame (no interpreter)
        const Node* n = nullptr;
        std::vector<FNode> kids;
        uint64_t tbl[2] = {0, 0};
        std::string capKey;         // Sub: where the call records ("" = `<.name>`)
        mutable const NameMeta* meta = nullptr;   // Sub: resolved on first call
        mutable FRule* target = nullptr;          // …and the rule's lowered body
        mutable std::unique_ptr<Dispatch> disp;   // Alt: which branch a first byte allows (null = not worked out)
        mutable int8_t fx = -1;                   // Alt: can a branch run code? (-1 = not worked out)
        mutable bool gap = false;                 // Alt: the automaton does not cover it: ranked by probing (probeOrder)
    };
    struct FRule {
        const Regex* re = nullptr;
        std::string name;
        const NameMeta* meta = nullptr;
        FNode root;
        std::string sym;      // `name:sym<…>`: what `<sym>` matches in the body
        bool hasSym = false;
        bool fire = false;    // the actions class acts on it
        bool trims = false;   // `<(` / `)>` in the body: the node's span is not where the rule began and ended
        bool effects = false; // code runs somewhere under it: every answer is memoised, as parse() does
        bool inl = false;     // an interpolated pattern's body, not a rule of the grammar
        int firstState = 0;   // 0 not worked out, 1 being worked out, 2 in `firstSet`
        First firstSet;
    };
    // A capture of the frame being matched. key = the name it is filed under;
    // key null = a positional capture's flat slot `ci` (only from/to are used);
    // ci TRIM_FROM / TRIM_TO = a `<(` / `)>` mark at pn.from. A mark is a
    // capture like any other here, so leaving a path takes it back.
    enum : int { TRIM_FROM = -2, TRIM_TO = -3 };
    struct Ent { const std::string* key; ParseNode pn; int ci = -1; bool listCap = false; bool synth = false; };
    struct Fire { ParseNode fp; uint64_t key; long end; bool memoable; bool memoised; };
    struct Mark { size_t stk, fire; };

    GrammarMatcher& gm;
    const std::string& s;
    const long len;
    const GrammarHooks* hooks;
    const bool canFire;
    std::vector<Ent> stk;            // captures of the frames being matched, in order
    size_t frameBase = 0;            // where the current rule's own captures start
    const std::string* curSym = nullptr;
    const Regex* curRe = nullptr;    // the regex whose nodes are being matched
    std::vector<Fire>& fires;
    // A completion that was fired and then left behind (its branch failed, or
    // it sat in a lookahead) answers for the same rule at the same place if it
    // is asked again: the packrat memo of matchSubMeta, kept only for these.
    std::unordered_map<uint64_t, size_t> memo;
    size_t memLo = 0, memHi = 0;     // fires[memLo..memHi) are all in the memo already
    // a proto's candidates, resolved once: their metas and lowered bodies
    struct Cand { const NameMeta* meta; FRule* rule; };
    struct ProtoInfo { std::vector<Cand> cands; Dispatch disp; bool fx = false; };
    const FRule* curRule = nullptr;  // the rule whose body is being matched
    // What lowering produced, kept with the matcher's image between parses.
    struct State {
        std::unordered_map<const NameMeta*, std::unique_ptr<FRule>> rules;
        std::unordered_map<const NameMeta*, ProtoInfo> protoInfo;
        bool canFire = false;
        // entry rules whose whole reach was lowered ahead of the match (see prepareTop)
        std::unordered_map<std::string, bool> tops;
        // a rule body compiled for one call's argument values (GrammarMatcher::compiledFor)
        std::unordered_map<const Regex*, std::unique_ptr<FRule>> byRe;
        // an interpolated pattern's body, for the rule that calls it (null =
        // it has something this matcher does not lower: matchNode matches it)
        std::map<std::pair<const Regex*, const NameMeta*>, std::unique_ptr<FRule>> inl;
        std::unordered_map<const void*, std::shared_ptr<LtmNfa>> guestNfa;
        bool usesParams = false;   // some rule has parameters: scope_ / homes_ are kept in step
        // a rule calls a method of the grammar: a parse must be prepared to
        // take it (needPrep), and then every rule is prepared (hasMethods).
        // So it is when a rule's code names the cursor (cursorNamed).
        bool needPrep = false, hasMethods = false;
        std::unordered_set<std::string> retried;
    };
    // ---- code in a rule ------------------------------------------------------
    // A block or an assertion is the program's own code: it runs once where
    // parse() runs it, and nothing can be taken back afterwards. So a grammar
    // with code is lowered WHOLE before the match (no decline can come later),
    // the actions logged so far fire before each block, and every rule that
    // can reach code is memoised in full, as matchSubMeta memoises it.
    bool prepared = false;           // this entry rule is in State::tops as true
    bool preparing = false;
    int lowerLook = 0;               // lowering inside a lookahead
    bool lowTrims = false;           // the body being lowered has a `<(` or a `)>`
    int trialDepth = 0;              // walking a body the State does not own (a stand-in, or one made mid-match)
    // ---- ranking by probing ----------------------------------------------------
    // Where the automaton has a gap, matchNode ranks an alternation by matching
    // each branch once for its end, firing nothing. While that goes on here
    // (probeDepth > 0) a ratchet rule's end at a place is remembered, as
    // parse()'s memo remembers it, so a nest of such alternations is measured
    // once and not once per level.
    int probeDepth = 0;
    // …and, as in matchNode, the program's code is treated three ways under a
    // probe: a block written in the very rule whose alternation is being
    // ranked (probeHere, MState::probing) is passed over; a method, and an
    // assertion that reads `.made` / `.ast`, is a stand-in that passes and is
    // counted (GrammarMatcher::probeMethodHits_); anything else runs. No
    // action fires meanwhile: what was logged before the probe fires first,
    // and no further (flushCap).
    int probeHere = 0;
    size_t flushCap = (size_t)-1;
    std::unordered_map<uint64_t, long> probeMemo;
    // …with the node it built, where it built one: a rule that can reach code
    // is memoised whole under a probe, and what it captured must be the real thing
    std::unordered_map<uint64_t, ParseNode> probeNodes;
    bool& effectsDone;               // code has run: there is no way back to parse()
    size_t& flushed;                 // fires[0..flushed) have been fired already
    long frameStart = 0;             // where the current rule was called
    std::shared_ptr<const void> made;   // what its own code `make`d so far (MState::made)
    struct FullMemo { bool matched = false; bool fired = true; long end = -1; ParseNode pn; };
    std::unordered_map<uint64_t, FullMemo> memoFull;
    std::shared_ptr<State> state;
    std::unordered_map<const NameMeta*, std::unique_ptr<FRule>>& rules;
    std::unordered_map<const NameMeta*, ProtoInfo>& protoInfo;
    Regex::MState leafSt;

    GrammarFast(GrammarMatcher& g, const std::string& input, std::vector<Fire>& log, bool& fxDone, size_t& fl)
        : gm(g), s(input), len((long)input.size()), hooks(&g.hooks),
          canFire((bool)g.hooks.onRule), fires(log), effectsDone(fxDone), flushed(fl),
          state(stateOf(g, (bool)g.hooks.onRule)), rules(state->rules), protoInfo(state->protoInfo),
          leafSt{input, {}, {}, {}, nullptr, nullptr} {}
    static std::shared_ptr<State> stateOf(GrammarMatcher& g, bool canFire) {
        auto st = std::static_pointer_cast<State>(g.fastState_);
        if (!st || st->canFire != canFire) {
            st = std::make_shared<State>();
            st->canFire = canFire;
            g.fastState_ = st;
        }
        return st;
    }

    // ---- lowering ----------------------------------------------------------
    FNode lower(const Regex* re, const Node* n) {
        FNode f; f.n = n;
        switch (n->k) {
            case K::Lit:
                f.k = (n->icase || n->imark) ? FK::Leaf : FK::Lit;
                break;
            case K::Any: f.k = FK::Any; break;
            case K::Class:
                f.k = FK::Class;
                // (the condition of matchNode's own one-class run)
                f.fastClass = !n->imark && n->uprop.empty() && n->cpRanges.empty() && n->clusterMembers.empty() &&
                              !(n->negate && n->ranges.empty() && n->classFlags.empty() && n->negClassFlags.empty());
                if (f.fastClass)
                    for (int c = 0; c < 128; c++)
                        if (re->classMatch(n, (char)c)) f.tbl[c >> 6] |= (uint64_t)1 << (c & 63);
                break;
            case K::AnchorStart: case K::AnchorEnd: case K::WBLeft: case K::WBRight: case K::Nop:
                f.k = FK::Leaf;
                break;
            case K::Seq:
                f.k = FK::Seq;
                for (auto& kd : n->kids) { f.kids.push_back(lower(re, kd.get())); f.det = f.det && f.kids.back().det; }
                break;
            case K::Alt:
                f.k = FK::Alt;
                for (auto& kd : n->kids) f.kids.push_back(lower(re, kd.get()));
                f.det = false;
                break;
            case K::Rep: {
                if (!n->repCode.empty() && !preparing) fastDecline("** { code }");
                if (n->kids.empty()) fastDecline("empty quantifier");
                f.k = FK::Rep;
                f.kids.push_back(lower(re, n->kids[0].get()));
                if (n->sep) { f.kids.push_back(lower(re, n->sep.get())); f.hasSep = true; }
                f.possessive = n->greedy && !n->forceBack && (re->ratchet_ || n->possessive);
                f.det = f.possessive && !(f.hasSep && n->sepTrail);
                break;
            }
            case K::Group: {
                if (n->kids.empty()) fastDecline("empty group");
                if (n->capName.empty() && n->scopeKey.empty() && n->capIndex < 0) f.k = FK::Group;
                else {
                    f.k = FK::NGroup;
                    const Node* bc = n->kids[0].get();
                    while (bc && (bc->k == K::Rep || bc->k == K::Seq) && bc->kids.size() == 1 &&
                           (bc->k == K::Seq || (bc->min == 1 && bc->max == 1))) bc = bc->kids[0].get();
                    f.bracketAlias = bc && bc->k == K::Group && bc->capIndex < 0 && bc->capName.empty();
                }
                f.kids.push_back(lower(re, n->kids[0].get()));
                f.det = f.kids[0].det;
                break;
            }
            case K::Subrule:
                if (!n->aliasMore.empty()) fastDecline("<a=b=rule>");
                f.k = FK::Sub;
                if (n->inlineRx || !n->dynCode.empty()) {
                    // A pattern known only when it is called, and it may call
                    // any rule: the grammar is lowered whole first, as for a
                    // method, and the pattern itself when it is met (callInline).
                    if (!preparing) { state->needPrep = true; fastDecline("interpolated subrule"); }
                    state->hasMethods = true;
                    f.inl = true; f.det = n->noBack;   // (under :ratchet the first answer is the answer)
                    if (n->ruleCapture) f.capKey = n->ruleName;
                    break;
                }
                // a `regex` rule can be asked for another answer
                if (n->ruleName != "sym") { f.meta = &gm.nameMeta(n->ruleName); f.det = n->noBack || !(backtracks(*f.meta) || protoBacktracks(*f.meta)); }
                // (arguments to a rule that declares none are still evaluated, and its `%_` has them)
                if (f.meta && f.meta->rule && !f.meta->proto && (!f.meta->noArg || !n->ruleArgs.empty())) f.argCall = true;
                if (f.meta && f.meta->isMethod) {
                    // the program's code, as a block is: the grammar is lowered
                    // whole first, and every rule of it, since the method's own
                    // `self.rule` may call any of them
                    if (!preparing) { state->needPrep = true; fastDecline("a grammar method"); }
                    state->hasMethods = true;
                    f.method = true; f.det = true;
                }
                else if (!n->ruleArgs.empty() && !f.argCall) fastDecline("arguments to a rule without parameters");
                if (f.argCall) {
                    // (the arguments are the program's code: see prepareTop)
                    if (!preparing) fastDecline("subrule arguments");
                    state->usesParams = true;   // (the callee's frame has what was bound, `%_` too)
                    if (f.meta->viaHow) fastDecline("a metaclass that overrides find_method");
                }
                if (n->ruleCapture) f.capKey = n->ruleAlias.empty() ? n->ruleName : n->ruleAlias;
                f.alsoBare = n->ruleCapture && !n->ruleAlias.empty() && !n->aliasDotted;
                break;
            case K::Look:
                f.k = FK::Look;
                lowerLook++;
                try { if (!n->kids.empty()) f.kids.push_back(lower(re, n->kids[0].get())); }
                catch (...) { lowerLook--; throw; }
                lowerLook--;
                break;
            case K::Code:
                // an EMPTY `{}` only ends the declarative prefix
                if (n->runOnly && n->lit.find_first_not_of(" \t\n\r") == std::string::npos) { f.k = FK::Leaf; f.n = nopNode(); break; }
                if (!preparing) fastDecline("code in a rule");
                f.k = FK::Code;
                break;
            case K::CapStart: case K::CapEnd:
                f.k = FK::Trim;
                lowTrims = true;
                break;
            case K::VarMatch: {
                const std::string& v = n->lit;
                f.k = FK::Var;
                f.backref = (v.size() > 3 && v[1] == '<' && v.back() == '>') ||
                            (v.size() > 1 && ascii::isdigit((unsigned char)v[1]));
                if (!f.backref && !preparing) fastDecline("variable in a rule");
                break;
            }
            default:
                fastDecline(n->k == K::Code ? "code in a rule" : n->k == K::VarMatch ? "variable in a rule"
                          : n->k == K::Conj ? "conjunction"
                          : n->k == K::CondRef ? "conditional" : "unsupported regex node");
        }
        return f;
    }

    static const Node* nopNode() { static Node* n = [] { Node* x = new Node; x->k = K::Nop; return x; }(); return n; }
    static bool backtracks(const NameMeta& m) {
        return m.rule && !m.proto && !m.ratchet && !m.isMethod && !m.viaHow && !m.isWs;
    }
    // a proto one of whose candidates is a `regex`: the answer it gave can be asked for another
    bool protoBacktracks(const NameMeta& m) {
        if (!m.proto) return false;
        for (auto& c : *m.proto) if (backtracks(gm.nameMeta(c))) return true;
        return false;
    }
    FRule& ruleFor(const NameMeta& meta, const std::string& name) {
        auto it = rules.find(&meta);
        if (it != rules.end()) return *it->second;
        if (!meta.noArg) fastDecline("a rule with parameters");
        return *rules.emplace(&meta, makeRule(meta, name, meta.noArg)).first->second;
    }
    std::unique_ptr<FRule> makeRule(const NameMeta& meta, const std::string& name, const Regex* re) {
        if (!re->ok() || !re->root()) fastDecline("a rule that did not compile");
        if (re->p5_) fastDecline("a Perl 5 regex");
        auto fr = std::make_unique<FRule>();
        fr->re = re; fr->name = name; fr->meta = &meta;
        fr->fire = canFire && meta.hasAct;
        {
            auto sp = name.find(":sym<");
            if (sp != std::string::npos) {
                auto e = name.find('>', sp + 5);
                if (e != std::string::npos) { fr->sym = name.substr(sp + 5, e - (sp + 5)); fr->hasSym = true; }
            }
            else {
                sp = name.find(":sym\xC2\xAB");
                if (sp != std::string::npos) {
                    auto e = name.find("\xC2\xBB", sp + 6);
                    if (e != std::string::npos) { fr->sym = name.substr(sp + 6, e - (sp + 6)); fr->hasSym = true; }
                }
            }
        }
        const bool t0 = lowTrims;
        lowTrims = false;
        try { fr->root = lower(re, re->root()); } catch (...) { lowTrims = t0; throw; }
        fr->trims = lowTrims;
        lowTrims = t0;
        return fr;
    }
    // The body `compiledFor` made for one call's argument values. It is
    // lowered when first met, mid-match — prepareTop lowered a stand-in of the
    // same shape (trialBody), so this does not decline.
    FRule& ruleForRe(const NameMeta& meta, const std::string& name, const Regex* re) {
        auto it = state->byRe.find(re);
        if (it != state->byRe.end()) return *it->second;
        const bool p0 = preparing;
        preparing = true;
        std::unique_ptr<FRule> fr;
        try { fr = makeRule(meta, name, re); } catch (...) { preparing = p0; throw; }
        fr->effects = true;
        FRule& ref = *state->byRe.emplace(re, std::move(fr)).first->second;
        const Regex* re0 = curRe; const FRule* rule0 = curRule;
        curRe = ref.re; curRule = &ref;
        std::unordered_set<const NameMeta*> seen;
        for (auto& kv : rules) seen.insert(kv.first);
        for (auto& kv : protoInfo) seen.insert(kv.first);
        trialDepth++;
        try { prepWalk(ref, ref.root, seen); } catch (...) { trialDepth--; curRe = re0; curRule = rule0; preparing = p0; throw; }
        trialDepth--;
        curRe = re0; curRule = rule0; preparing = p0;
        return ref;
    }

    // ---- first bytes -------------------------------------------------------
    First firstOfName(const std::string& name, const FRule* owner, int depth) {
        First r;
        auto unknown = [&] { r.all(); r.nullable = true; return r; };
        if (depth > 48) return unknown();
        if (name == "sym") {
            if (!owner || !owner->hasSym || owner->sym.empty()) return unknown();
            const unsigned char c = (unsigned char)owner->sym[0];
            if (c < 0x80) r.b[c >> 6] |= (uint64_t)1 << (c & 63);
            return r;
        }
        const NameMeta* meta = nullptr;
        try { meta = &gm.nameMeta(name); } catch (...) { return unknown(); }
        if (meta->proto) {
            for (auto& c : *meta->proto) { First k = firstOfName(c, owner, depth + 1); r.add(k); r.nullable = r.nullable || k.nullable; }
            return r;
        }
        if (meta->isMethod || meta->viaHow || meta->isWs) return unknown();
        if (!meta->rule) {
            if (meta->builtinClass.empty()) return unknown();
            r.all();   // one character of a built-in class
            return r;
        }
        FRule* fr = nullptr;
        try { fr = &ruleFor(*meta, name); } catch (...) { return unknown(); }
        if (fr->firstState == 2) return fr->firstSet;
        if (fr->firstState == 1) return unknown();   // a rule that begins with itself
        fr->firstState = 1;
        First got = firstOf(fr->root, fr, depth + 1);
        fr->firstSet = got; fr->firstState = 2;
        return got;
    }
    First firstOf(const FNode& f, const FRule* owner, int depth) {
        First r;
        switch (f.k) {
            case FK::Lit:
                if (f.n->lit.empty()) r.nullable = true;
                else {
                    const unsigned char c = (unsigned char)f.n->lit[0];
                    if (c < 0x80) r.b[c >> 6] |= (uint64_t)1 << (c & 63);
                }
                break;
            case FK::Class:
                if (f.fastClass) { r.b[0] = f.tbl[0]; r.b[1] = f.tbl[1]; }
                else r.all();
                break;
            case FK::Any: r.all(); break;
            case FK::Leaf:
                // anchors and boundaries take nothing; a literal or class kept as a leaf may take anything
                if (f.n->k == K::Lit) { r.all(); r.nullable = f.n->lit.empty(); }
                else if (f.n->k == K::Class) r.all();
                else r.nullable = true;
                break;
            case FK::Seq:
                r.nullable = true;
                for (auto& kd : f.kids) {
                    First k = firstOf(kd, owner, depth + 1);
                    r.add(k);
                    if (!k.nullable) { r.nullable = false; break; }
                }
                break;
            case FK::Alt:
                for (auto& kd : f.kids) { First k = firstOf(kd, owner, depth + 1); r.add(k); r.nullable = r.nullable || k.nullable; }
                break;
            case FK::Rep: {
                First k = firstOf(f.kids[0], owner, depth + 1);
                r = k;
                if (k.nullable && f.hasSep) { First sp = firstOf(f.kids[1], owner, depth + 1); r.add(sp); }
                if (f.n->min == 0 || !f.n->repCode.empty()) r.nullable = true;
                break;
            }
            case FK::Group: case FK::NGroup: r = firstOf(f.kids[0], owner, depth + 1); break;
            // A call that can complete without moving, and a lookahead, may fire an
            // action whatever byte is next: a branch that begins with one is never
            // ruled out by the byte.
            case FK::Sub:
                if (f.inl) { r.all(); r.nullable = true; break; }
                r = firstOfName(f.n->ruleName, owner, depth + 1); if (r.nullable) r.all(); break;
            case FK::Look: r.all(); r.nullable = true; break;
            case FK::Code: case FK::Trim: r.nullable = true; break;
            case FK::Var: r.all(); r.nullable = true; break;
        }
        return r;
    }
    static void fillDispatch(Dispatch& d, const std::vector<First>& firsts) {
        d.usable = firsts.size() < Dispatch::NONE;
        for (auto& fs : firsts) if (fs.nullable) d.usable = false;
        if (!d.usable) return;
        for (int c = 0; c < 128; c++) {
            uint8_t pick = Dispatch::NONE;
            for (size_t i = 0; i < firsts.size(); i++)
                if (firsts[i].has((unsigned char)c)) pick = pick == Dispatch::NONE ? (uint8_t)i : (uint8_t)Dispatch::MANY;
            d.by[c] = pick;
        }
    }
    // What the next byte says about a choice: a branch number, NONE (no branch
    // can match here), or MANY (ask the automaton).
    uint8_t dispatchAt(const Dispatch& d, long pos) const {
        if (!d.usable) return Dispatch::MANY;
        if (pos >= len) return Dispatch::NONE;
        if (!oneByteAt(pos)) return Dispatch::MANY;
        return d.by[(unsigned char)s[(size_t)pos]];
    }
    // The one branch a byte allowed has failed, having fired something on the
    // way. parse() would have asked the automaton first, and where that says
    // the branch's declarative prefix is not here it never entered the branch:
    // then nothing in it fired.
    void forget(const Mark& m) {
        if (m.fire < flushed) { cut(m); return; }   // (fired already: see altFx)
        dropFires(m.fire);
        if (stk.size() > m.stk) stk.erase(stk.begin() + (long)m.stk, stk.end());
    }
    void dropFires(size_t from) {
        for (size_t i = from; i < fires.size(); i++) {
            if (!fires[i].memoable) continue;
            auto it = memo.find(fires[i].key);
            if (it != memo.end() && it->second == i) memo.erase(it);
        }
        fires.erase(fires.begin() + (long)from, fires.end());
        if (memHi > from) memHi = from;
        if (memLo > memHi) memLo = memHi;
    }

    // ---- captures ----------------------------------------------------------
    Mark mark() const { return {stk.size(), fires.size()}; }
    static uint64_t memoKey(int id, long pos) { return (uint64_t)id * 1099511628211ULL + (uint64_t)pos * 131ULL; }
    // Leave a path: what it captured goes, what it fired stays fired — and is
    // remembered, so the same rule at the same place is not completed twice.
    void cut(const Mark& m) {
        for (size_t i = m.fire; i < fires.size(); i++) {
            // (memLo..memHi went this way before: step over it in one go)
            if (i >= memLo && i < memHi) { i = memHi - 1; continue; }
            Fire& f = fires[i];
            if (f.memoised) continue;
            f.memoised = true;
            if (f.memoable) memo.emplace(f.key, i);
        }
        if (m.fire > memHi || memLo == memHi) memLo = m.fire;
        else if (m.fire < memLo) memLo = m.fire;
        memHi = fires.size();
        if (stk.size() > m.stk) stk.erase(stk.begin() + (long)m.stk, stk.end());
    }
    void push(const std::string& capKey, const std::string* alsoKey, ParseNode&& pn) {
        if (alsoKey) { pn.aliasId = newAliasId(); stk.push_back({alsoKey, pn}); }
        stk.push_back({&capKey, std::move(pn)});
    }
    // The frame from `base` up is complete: its captures become the frozen
    // child map and the named spans of the node that stands for it.
    using RepMap = std::map<int, std::vector<std::pair<long, long>>>;
    void freeze(size_t base, ParseNode& pn, RepMap* reps = nullptr) {
        if (stk.size() == base) return;
        std::shared_ptr<ChildMap> kids;
        for (size_t i = base; i < stk.size(); i++) {
            Ent& e = stk[i];
            if (!e.key) {   // a positional capture: the last one standing has the slot
                if (e.ci == TRIM_FROM) pn.from = e.pn.from;
                else if (e.ci == TRIM_TO) pn.to = e.pn.from;
                if (e.ci >= 0 && (size_t)e.ci < pn.caps.size()) pn.caps[(size_t)e.ci] = {e.pn.from, e.pn.to};
                if (e.listCap && reps) (*reps)[e.ci].push_back({e.pn.from, e.pn.to});
                continue;
            }
            // (a capture group's synthetic key stands for a number: no named span)
            if (!e.synth) pn.named[*e.key] = {e.pn.from, e.pn.to};
            if (!kids) kids = std::make_shared<ChildMap>();
            (*kids)[*e.key].push_back(std::move(e.pn));
        }
        stk.erase(stk.begin() + (long)base, stk.end());
        if (kids) pn.kids = std::move(kids);
    }
    // The frame's flat slot `g` as it stands, and every occurrence under a quantifier.
    bool frameCap(int g, std::pair<long, long>& out) const {
        for (size_t i = stk.size(); i-- > frameBase; )
            if (!stk[i].key && stk[i].ci == g) { out = {stk[i].pn.from, stk[i].pn.to}; return true; }
        return false;
    }
    void logLeaf(const std::string& name, long from, long to) {
        ParseNode fp; fp.name = name; fp.from = from; fp.to = to;
        // parse() fires this one on the spot, inside whatever `:my` rule is
        // open; fired later, it takes the dynamics with it
        if (gm.dynScopeDepth_ && hooks->captureDyn) fp.dynScope = hooks->captureDyn();
        fires.push_back({std::move(fp), 0, to, false, false});
    }

    // ---- subrule calls: matchSubMeta, case by case ---------------------------
    long callName(const NameMeta& meta, const std::string& name, const std::string& capKey,
                  bool alsoBare, long pos, FRule** slot = nullptr) {
        regexStackCheck();
        if (name == "sym") {
            if (curSym && !curSym->empty()) {
                const std::string& sv = *curSym;
                if (pos + (long)sv.size() <= len && s.compare((size_t)pos, sv.size(), sv) == 0) {
                    long np = pos + (long)sv.size();
                    if (!capKey.empty()) {
                        ParseNode pn; pn.name = name; pn.from = pos; pn.to = np;
                        push(capKey, nullptr, std::move(pn));
                    }
                    return np;
                }
            }
            noteFail(pos, name);
            return -1;
        }
        if (meta.proto) return callProto(meta, capKey, pos);
        if (meta.isMethod || meta.viaHow) fastDecline("a grammar method");
        if (meta.isWs) {
            long p = builtinRuleMatch("ws", s, pos, len);
            if (p >= 0 && meta.hasAct && canFire) logLeaf("ws", pos, p);
            return p < 0 ? -1 : p;
        }
        if (!meta.rule) {
            long pend = builtinRuleMatch(name, s, pos, len);
            if (pend < 0) { if (pend != -2) noteFail(pos, name); return -1; }
            if (!capKey.empty()) {
                ParseNode pn; pn.name = name; pn.from = pos; pn.to = pend;
                push(capKey, nullptr, std::move(pn));
            }
            return pend;
        }
        const bool alsoRule = alsoBare && !capKey.empty() && capKey != name && capKey[0] != '\x01';
        const long scNp = meta.singleChar ? meta.singleChar->trySingleChar(s, pos) : -3;
        if (scNp != -3 && scNp != -2) {
            if (scNp < 0) { noteFail(pos, name); return -1; }
            if (!capKey.empty()) {
                ParseNode pn; pn.name = name; pn.from = pos; pn.to = scNp;
                push(capKey, alsoRule ? &name : nullptr, std::move(pn));
            }
            if (meta.hasAct && canFire) logLeaf(name, pos, scNp);
            return scNp;
        }
        if (!meta.ratchet) {   // a `regex`, where only its first answer is wanted
            long r = -1;
            return callRegex(meta, name, capKey, alsoRule, pos, slot, [&](long e) { r = e; return true; }) ? r : -1;
        }
        FRule& fr = (slot && *slot) ? **slot : ruleFor(meta, name);
        if (slot) *slot = &fr;
        return callBody(meta, name, capKey, alsoRule, pos, fr, memoKey(meta.id, pos), nullptr);
    }
    // One frame of gm.scope_ / gm.homes_, as matchSubMeta keeps them: what a
    // rule's code and its calls' arguments see as "the current rule".
    void scopeIn(const NameMeta& meta, const std::map<std::string, std::string>* bound) {
        if (!state->usesParams) return;
        gm.scope_.push_back(bound ? *bound : std::map<std::string, std::string>());
        gm.homes_.push_back(meta.rule ? static_cast<const GrammarMatcher::Rule*>(meta.rule)->home : 0);
    }
    void scopeOut() {
        if (!state->usesParams) return;
        gm.scope_.pop_back(); gm.homes_.pop_back();
    }
    // A rule that can reach code, answered from the memo. An entry a probe
    // left has fired nothing: its action fires the first time it is asked for
    // real (MemoEntry::fired), and the code under it does not run again.
    long replayFull(FullMemo& fm, const NameMeta& meta, const std::string& name, const std::string& capKey,
                    bool alsoRule, uint64_t mkey) {
        if (!fm.matched) return -1;
        const bool fireNow = !fm.fired && !probeDepth;
        if (fireNow) fm.fired = true;
        if (capKey.empty() && !(fireNow && meta.hasAct && canFire)) return fm.end;
        ParseNode pn = fm.pn;
        pn.dynScope = gm.dynScopeDepth_ && hooks->captureDyn ? hooks->captureDyn() : nullptr;
        if (fireNow && meta.hasAct && canFire) fires.push_back({pn, mkey, fm.end, true, false});
        if (!capKey.empty()) push(capKey, alsoRule ? &name : nullptr, std::move(pn));
        return fm.end;
    }
    // A ratchet rule's body at `pos`: memo, frame, dynamic scope, node, firing.
    long callBody(const NameMeta& meta, const std::string& name, const std::string& capKey, bool alsoRule,
                  long pos, FRule& fr, const uint64_t mkey, const std::map<std::string, std::string>* bound) {
        // A rule that touches a dynamic variable is not memoised: what it
        // matches can depend on its caller. (matchSubMeta's `memoise`.)
        const bool memoise = !meta.dynDep;
        // a node recorded under a `:my` rule carries the dynamics live then
        auto dynNow = [&]() -> std::shared_ptr<const void> {
            return gm.dynScopeDepth_ && hooks->captureDyn ? hooks->captureDyn() : nullptr;
        };
        if (fr.effects && memoise) {
            auto fit = memoFull.find(mkey);
            if (fit != memoFull.end()) return replayFull(fit->second, meta, name, capKey, alsoRule, mkey);
        }
        if (fr.fire && memoise && !memo.empty()) {
            auto mit = memo.find(mkey);
            if (mit != memo.end()) {
                const Fire& f = fires[mit->second];
                if (!capKey.empty()) {
                    ParseNode pn = f.fp; pn.dynScope = dynNow();
                    push(capKey, alsoRule ? &name : nullptr, std::move(pn));
                }
                return f.end;
            }
        }
        const bool measuring = probeDepth > 0 && memoise && !fr.effects && !fr.trims && !bound;
        if (measuring) {
            auto pit = probeMemo.find(mkey);
            if (pit != probeMemo.end()) {
                if (pit->second < 0) return -1;
                if (capKey.empty()) return pit->second;
                auto nit = probeNodes.find(mkey);
                if (nit != probeNodes.end()) {
                    ParseNode pn = nit->second; pn.dynScope = dynNow();
                    push(capKey, alsoRule ? &name : nullptr, std::move(pn));
                    return pit->second;
                }
                // (measured where nothing asked for its node: matched again for it)
            }
        }
        // A rule a probe measured here answers from parse()'s memo when it is
        // called for real: no again for a failure, and for a match its own
        // action alone fires — what completed inside it fired nothing under the
        // probe and fires only when the node is built.
        bool replayed = false;
        if (!probeDepth && !probeMemo.empty() && memoise && !fr.effects && !bound) {
            auto pit = probeMemo.find(mkey);
            if (pit != probeMemo.end()) {
                if (pit->second < 0) return -1;
                replayed = true;
            }
        }
        const size_t fire0 = fires.size();
        const size_t base = stk.size();
        const size_t fb0 = frameBase; const std::string* sym0 = curSym; const Regex* re0 = curRe;
        const FRule* rule0 = curRule; const long fs0 = frameStart;
        frameBase = base; curRe = fr.re; curRule = &fr; frameStart = pos;
        auto made0 = std::exchange(made, nullptr);
        const int ph0 = probeHere; probeHere = 0;
        const long hits0 = gm.probeMethodHits_;
        if (fr.hasSym) curSym = &fr.sym;
        // a `:my` rule has a dynamic scope of its own, rolled back when it exits
        std::shared_ptr<void> savedScope = (meta.scoped && hooks->saveState) ? hooks->saveState() : nullptr;
        if (savedScope) gm.dynScopeDepth_++;
        scopeIn(meta, bound);
        const long end = first(fr.root, pos);
        std::shared_ptr<const void> dynAtExit;
        if (end >= 0) dynAtExit = dynNow();   // the last moment the rule's own dynamics exist
        if (savedScope) { hooks->restoreState(savedScope); gm.dynScopeDepth_--; }
        scopeOut();
        frameBase = fb0; curSym = sym0; curRe = re0; curRule = rule0; frameStart = fs0;
        const auto own = std::exchange(made, std::move(made0));
        probeHere = ph0;
        // (a probe that passed a stand-in measured that, not the rule: no memo)
        const bool keep = fr.effects && memoise && gm.probeMethodHits_ == hits0;
        if (measuring) probeMemo[mkey] = end;
        if (replayed) dropFires(fire0);
        if (end < 0) { if (keep) memoFull[mkey]; noteFail(pos, name); return -1; }
        if (capKey.empty() && !fr.fire && !keep) {
            if (stk.size() > base) stk.erase(stk.begin() + (long)base, stk.end());
            return end;
        }
        ParseNode pn; pn.name = name; pn.from = pos; pn.to = end; pn.made = own;
        pn.caps.assign((size_t)fr.re->ncaps(), {-1, -1});
        RepMap frameReps;
        freeze(base, pn, &frameReps);
        pn.listNames = fr.re->listNamesPtr();
        pn.listCaps = fr.re->listCapsPtr();
        {
            CapRepsPtr reps;
            if (!frameReps.empty()) reps = std::make_shared<const RepMap>(std::move(frameReps));
            localizeFrame(fr.re, pn.caps, pn.listCaps, reps); pn.capReps = std::move(reps);
        }
        pn.dynScope = dynAtExit;
        if (fr.fire) {
            fires.push_back({pn, mkey, end, memoise, false});
            // nothing moved: asked again right here it is the same completion
            if (end == pos && memoise) { fires.back().memoised = true; memo.emplace(mkey, fires.size() - 1); }
        }
        if (keep) { FullMemo& fm = memoFull[mkey]; fm.matched = true; fm.fired = !probeDepth; fm.end = end; fm.pn = pn; }
        if (measuring) probeNodes[mkey] = pn;
        if (!dynAtExit) pn.dynScope = dynNow();
        if (!capKey.empty()) push(capKey, alsoRule ? &name : nullptr, std::move(pn));
        return end;
    }

    // matchSubMeta's non-ratchet path: the callee stays live while the caller
    // goes on, completes again if the caller comes back, and fires each time.
    bool callRegex(const NameMeta& meta, const std::string& name, const std::string& capKey,
                   bool alsoRule, long pos, FRule** slot, const FnRef& k,
                   FRule* given = nullptr, const std::map<std::string, std::string>* bound = nullptr) {
        FRule& fr = given ? *given : (slot && *slot) ? **slot : ruleFor(meta, name);
        if (slot && !given) *slot = &fr;
        const size_t base = stk.size();
        const size_t fb0 = frameBase; const std::string* sym0 = curSym; const Regex* re0 = curRe;
        const FRule* rule0 = curRule; const long fs0 = frameStart;
        const std::string* symIn = fr.hasSym ? &fr.sym : curSym;
        frameBase = base; curRe = fr.re; curRule = &fr; curSym = symIn; frameStart = pos;
        auto made0 = std::exchange(made, nullptr);
        const int ph0 = probeHere; probeHere = 0;
        bool completed = false;
        std::shared_ptr<void> savedScope = (meta.scoped && hooks->saveState) ? hooks->saveState() : nullptr;
        if (savedScope) gm.dynScopeDepth_++;
        scopeIn(meta, bound);
        const bool ok = mk(fr.root, pos, [&](long end) {
            completed = true;
            // this completion's node, from a copy: the frame itself goes aside
            // while the caller runs and comes back if the caller says no
            std::vector<Ent> live(stk.begin() + (long)base, stk.end());
            ParseNode pn; pn.name = name; pn.from = pos; pn.to = end; pn.made = made;
            pn.caps.assign((size_t)fr.re->ncaps(), {-1, -1});
            RepMap frameReps;
            freeze(base, pn, &frameReps);
            pn.listNames = fr.re->listNamesPtr();
            pn.listCaps = fr.re->listCapsPtr();
            {
                CapRepsPtr reps;
                if (!frameReps.empty()) reps = std::make_shared<const RepMap>(std::move(frameReps));
                localizeFrame(fr.re, pn.caps, pn.listCaps, reps); pn.capReps = std::move(reps);
            }
            if (gm.dynScopeDepth_ && hooks->captureDyn) pn.dynScope = hooks->captureDyn();   // still inside the rule
            if (fr.fire) fires.push_back({pn, 0, end, false, false});
            if (!capKey.empty()) push(capKey, alsoRule ? &name : nullptr, std::move(pn));
            frameBase = fb0; curSym = sym0; curRe = re0; curRule = rule0; frameStart = fs0;
            probeHere = ph0; made.swap(made0);
            scopeOut();   // the continuation is the caller's
            if (k(end)) return true;
            scopeIn(meta, bound);
            frameBase = base; curRe = fr.re; curRule = &fr; curSym = symIn; frameStart = pos;
            probeHere = 0; made.swap(made0);
            stk.erase(stk.begin() + (long)base, stk.end());
            for (auto& e : live) stk.push_back(std::move(e));
            return false;
        });
        if (savedScope) { hooks->restoreState(savedScope); gm.dynScopeDepth_--; }
        if (!ok) { scopeOut(); made = std::move(made0); }   // (a taken answer left it out already)
        frameBase = fb0; curSym = sym0; curRe = re0; curRule = rule0; frameStart = fs0;
        probeHere = ph0;
        if (!completed && !fr.inl) noteFail(pos, name);
        return ok;
    }

    // ---- `<$var>` and `<{ code }>`: a pattern that is called (matchInlineSub) --
    // The callee has a frame of its own and stays live while the caller goes
    // on; an aliased call records that frame as one node. It is no rule: no
    // action, no memo, and the code in it runs as the calling rule's.
    static bool inlPure(const Node* n) {
        if (!n) return true;
        if (n->k == K::Subrule || n->k == K::Code || n->k == K::VarMatch || n->k == K::CondRef || !n->repCode.empty()) return false;
        for (auto& kd : n->kids) if (!inlPure(kd.get())) return false;
        return inlPure(n->sep.get());
    }
    FRule* inlineRule(const Regex* re, const NameMeta& meta, const std::string& name) {
        const auto key = std::make_pair(re, &meta);
        auto it = state->inl.find(key);
        if (it != state->inl.end()) return it->second.get();
        const bool p0 = preparing; const Regex* re0 = curRe; const FRule* rule0 = curRule;
        const bool lt0 = lowTrims; const int ll0 = lowerLook;
        preparing = true;
        std::unique_ptr<FRule> fr;
        trialDepth++;
        try {
            fr = makeRule(meta, name, re);
            fr->fire = false; fr->effects = true; fr->inl = true;
            fr->hasSym = false;
            curRe = re; curRule = fr.get();
            std::unordered_set<const NameMeta*> seen;
            for (auto& kv : rules) seen.insert(kv.first);
            for (auto& kv : protoInfo) seen.insert(kv.first);
            prepWalk(*fr, fr->root, seen);
        }
        catch (const FastDecline&) {
            trialDepth--; curRe = re0; curRule = rule0; preparing = p0; lowTrims = lt0; lowerLook = ll0;
            // nothing of the grammar in it: matchNode can match it by itself
            if (!inlPure(re->root())) throw;
            state->inl.emplace(key, nullptr);
            return nullptr;
        }
        catch (...) { trialDepth--; curRe = re0; curRule = rule0; preparing = p0; throw; }
        trialDepth--; curRe = re0; curRule = rule0; preparing = p0;
        return state->inl.emplace(key, std::move(fr)).first->second.get();
    }
    bool callInline(const FNode& f, long pos, const FnRef& k) {
        const Node* n = f.n;
        const Regex* re = n->inlineRx;
        if (!re) {
            // the block decides the pattern now, with the match so far beside it
            aboutToRun("interpolated subrule");
            if (!hooks->dynRule) return false;
            GrammarHooks::NamedMap named;
            std::vector<std::pair<long, long>> caps((size_t)curRe->ncaps(), {-1, -1});
            for (size_t i = frameBase; i < stk.size(); i++) {
                const Ent& e = stk[i];
                if (!e.key) { if (e.ci >= 0 && (size_t)e.ci < caps.size()) caps[(size_t)e.ci] = {e.pn.from, e.pn.to}; }
                else if (!e.synth) named[*e.key] = {e.pn.from, e.pn.to};
            }
            std::string flags;
            if (n->icase) flags += 'i';
            if (n->imark) flags += 'm';
            Home home(*this);
            FrameCursor fc(*this, n->dynCode, pos);
            re = hooks->dynRule(n->dynCode, frameStart, pos, named, caps, gm.currentParams(), flags);
            if (!re) return false;
        }
        else if (!prepared) fastDecline("interpolated subrule");
        if (!re->ok() || !re->root()) return false;
        regexStackCheck();
        // (what the callee's rules matched under a probe is in no tree: the
        // rule that calls it is matched again for real — matchInlineSub)
        if (probeDepth) gm.probeMethodHits_++;
        static const NameMeta none;
        const NameMeta& meta = curRule && curRule->meta ? *curRule->meta : none;
        FRule* fr = inlineRule(re, meta, n->ruleName);
        if (fr) {
            // (the caller's parameters are still the ones in sight)
            std::map<std::string, std::string> bound;
            if (state->usesParams && !gm.scope_.empty()) bound = gm.scope_.back();
            NameMeta plain; plain.rule = meta.rule;
            if (!n->noBack) return callRegex(plain, n->ruleName, f.capKey, false, pos, nullptr, k, fr, &bound);
            long e = -1;
            const size_t m = stk.size();
            if (!callRegex(plain, n->ruleName, f.capKey, false, pos, nullptr, [&](long x) { e = x; return true; }, fr, &bound)) return false;
            if (k(e)) return true;
            stk.erase(stk.begin() + (long)m, stk.end());
            return false;
        }
        Regex::MState sub{s, std::vector<std::pair<long, long>>((size_t)re->ncaps(), {-1, -1}), {}, {}, nullptr, nullptr};
        sub.hooks = hooks; sub.curSym = curSym; sub.startPos = pos;
        auto done = [&](long end) -> bool {
            if (f.capKey.empty()) return k(end);
            const long cf = sub.capFrom >= 0 ? sub.capFrom : pos, ct = sub.capTo >= 0 ? sub.capTo : end;
            ParseNode pn; pn.name = n->ruleName; pn.from = cf; pn.to = ct;
            pn.named = sub.named;
            if (!sub.children.empty()) pn.kids = std::make_shared<const ChildMap>(sub.children);
            pn.listNames = re->listNamesPtr();
            localizeNode(re, pn, sub.caps, sub.capReps);
            const size_t m = stk.size();
            push(f.capKey, nullptr, std::move(pn));
            if (k(end)) return true;
            stk.erase(stk.begin() + (long)m, stk.end());
            return false;
        };
        if (!n->noBack) return re->matchNode(re->root(), sub, pos, done);
        long e = -1;
        return re->matchNode(re->root(), sub, pos, [&](long end) -> bool { e = end; return true; }) && done(e);
    }

    // `<name(args)>`, or a call of a rule with parameters: matchSubMeta with
    // its `args`. The arguments are evaluated (the memo key folds their values
    // in), compiledFor hands back the body for those values, and that body is
    // matched like any other rule's. k null = the first answer is wanted.
    long callArgs(const FNode& f, long pos, const FnRef* k) {
        return callArgs(*f.meta, f.n->ruleName, f.n->ruleArgs, f.capKey, f.alsoBare, pos, k);
    }
    long callArgs(const NameMeta& meta, const std::string& name, const std::string& args,
                  const std::string& capKey, bool alsoBare, long pos, const FnRef* k) {
        if (!prepared) fastDecline("subrule arguments");
        regexStackCheck();
        flushFires();
        effectsDone = true;
        gm.codeFrame = {nullptr, this, frameStart};   // (the arguments are the caller's code)
        const bool alsoRule = alsoBare && !capKey.empty() && capKey != name && capKey[0] != '\x01';
        const auto& rule = *static_cast<const GrammarMatcher::Rule*>(meta.rule);
        const bool memoise = meta.ratchet && !meta.dynDep;
        uint64_t mkey = memoKey(meta.id, pos);
        std::optional<FrameCursor> fc;
        fc.emplace(*this, args, pos);
        if (memoise) {
            if (!args.empty())
                for (auto& a : gm.splitArgs(args)) { for (char c : gm.evalArg(a)) mkey = mkey * 131 + (unsigned char)c; mkey = mkey * 131 + 1; }
            auto fit = memoFull.find(mkey);
            if (fit != memoFull.end()) {
                const long e = replayFull(fit->second, meta, name, capKey, alsoRule, mkey);
                if (e < 0 || !k) return e;
                return (*k)(e) ? e : -1;
            }
        }
        std::map<std::string, std::string> bound;
        const Regex* re = gm.compiledFor(rule, name, args, bound);
        fc.reset();   // (the callee's code has a cursor of its own)
        if (!re || !re->ok()) { if (memoise) memoFull[mkey]; return -1; }
        FRule& fr = ruleForRe(meta, name, re);
        if (meta.ratchet) {
            const long e = callBody(meta, name, capKey, alsoRule, pos, fr, mkey, &bound);
            if (e < 0 || !k) return e;
            return (*k)(e) ? e : -1;
        }
        long r = -1;
        if (k) return callRegex(meta, name, capKey, alsoRule, pos, nullptr, *k, &fr, &bound) ? 0 : -1;
        return callRegex(meta, name, capKey, alsoRule, pos, nullptr, [&](long e) { r = e; return true; }, &fr, &bound) ? r : -1;
    }

    // ---- a method of the grammar called as a subrule (matchSubMeta's isMethod) --
    // The method runs with a cursor as `self`; what it answers is where the
    // parse goes on, and a capturing call records the Match it handed back.
    std::set<std::string> methodKeys;   // (the names such Matches go by, kept for the stack)
    long callMethod(const FNode& f, long pos) {
        const Node* n = f.n;
        const std::string& name = n->ruleName;
        if (probeDepth) {   // a probe measures without it
            gm.probeMethodHits_++;
            if (pos > gm.probeMethodPos_) gm.probeMethodPos_ = pos;
            return pos;
        }
        aboutToRun("a grammar method");
        if (!hooks->callMethod) { noteFail(pos, name); return -1; }
        regexStackCheck();
        GrammarHooks::NamedMap named;
        std::vector<std::pair<long, long>> caps((size_t)curRe->ncaps(), {-1, -1});
        for (size_t i = frameBase; i < stk.size(); i++) {
            const Ent& e = stk[i];
            if (!e.key) { if (e.ci >= 0 && (size_t)e.ci < caps.size()) caps[(size_t)e.ci] = {e.pn.from, e.pn.to}; }
            else if (!e.synth) named[*e.key] = {e.pn.from, e.pn.to};
        }
        const auto& params = gm.currentParams();
        Home home(*this);
        RxCursorCall cursor{&gm, nullptr, this};
        long end = -1; ParseNode pn;
        int r;
        { FrameCursor fc(*this, n->ruleArgs, pos); r = hooks->callMethod(name, n->ruleArgs, pos, named, caps, params, cursor, end, pn); }
        if (r <= 0 || end < pos) { noteFail(pos, name); return -1; }
        if (f.capKey.empty()) return end;
        if (pn.name.empty()) pn.name = name;
        const bool alsoRule = f.alsoBare && f.capKey != name && f.capKey[0] != '\x01';
        const std::string* also = alsoRule ? &*methodKeys.insert(pn.name).first : nullptr;
        push(f.capKey, also, std::move(pn));
        return end;
    }
    // The method's own `self.rule(…)`: that rule, here and now, for its first
    // answer (RxCursorCall::callRule). Its action fires before the method goes on.
    // (The caller is the program's code, mid-block: a decline here cannot be
    // a decline of the parse any more, and the block's runner lets nothing but
    // an error of the program's through. So it is said as one.)
    bool cursorRule(const std::string& name, const std::string& args, long pos, ParseNode& out) {
        static const std::string key = "\x01cursor";
        const NameMeta& meta = gm.nameMeta(name);
        const size_t base = stk.size();
        long e;
        try {
            if (meta.viaHow) fastDecline("a metaclass that overrides find_method");
            if (meta.rule && !meta.proto && (!meta.noArg || !args.empty()))
                e = callArgs(meta, name, args, key, false, pos, nullptr);
            else e = callName(meta, name, key, false, pos);
        }
        catch (const FastDecline& d) { gaveUpAfterCode(d.why); }
        const bool ok = e >= 0 && stk.size() > base;
        if (ok) out = std::move(stk.back().pn);
        if (stk.size() > base) stk.erase(stk.begin() + (long)base, stk.end());
        flushFires();
        return ok;
    }
    long cursorBuiltin(const std::string& name, long pos) const { return builtinRuleMatch(name, s, pos, len); }

    void buildProtoNfa(const NameMeta& meta) {
        if (!rakupp::ltmModeOn()) fastDecline("RAKUPP_LTM=0");
        if (!meta.protoNfaTried) {
            meta.protoNfaTried = true;
            std::vector<const void*> bodies;
            std::vector<std::string> syms;
            if (gm.ltmProtoCands(*meta.proto, bodies, syms)) {
                LtmExpand ectx;
                ectx.hooks = hooks;
                gm.ltmExpand(ectx);
                auto built = LtmNfa::buildForBranches(bodies, syms, &ectx);
                if (built && !built->anyModelGap()) meta.protoNfa = std::move(built);
            }
        }
        if (!meta.protoNfa) fastDecline("a proto the LTM automaton does not cover");
    }

    ProtoInfo& protoInfoFor(const NameMeta& meta) {
        const auto& cands = *meta.proto;
        auto pit = protoInfo.find(&meta);
        if (pit == protoInfo.end()) {
            // (the automaton first: a proto it does not cover is not taken at all)
            buildProtoNfa(meta);
            // (built aside: a decline part-way leaves nothing half-made behind)
            ProtoInfo pi;
            std::vector<First> firsts;
            for (auto& c : cands) {
                pi.cands.push_back({&gm.nameMeta(c), nullptr});
                // a candidate's own `<sym>` is its own literal
                First fs; bool known = false;
                try {
                    const NameMeta& cm = *pi.cands.back().meta;
                    if (cm.rule && !cm.proto) { FRule& fr = ruleFor(cm, c); fs = firstOfName(c, &fr, 0); known = true; }
                } catch (...) {}
                if (!known) { fs.all(); fs.nullable = true; }
                firsts.push_back(fs);
            }
            fillDispatch(pi.disp, firsts);
            pit = protoInfo.emplace(&meta, std::move(pi)).first;
        }
        return pit->second;
    }
    long callProto(const NameMeta& meta, const std::string& capKey, long pos) {
        const auto& cands = *meta.proto;
        ProtoInfo& pi = protoInfoFor(meta);
        uint8_t d = dispatchAt(pi.disp, pos);
        if (d == Dispatch::NONE) return -1;
        // a candidate that can run code is entered only where the automaton says so
        if (pi.fx) d = Dispatch::MANY;
        if (d != Dispatch::MANY) {
            Cand& cd = pi.cands[d];
            const Mark m = mark();
            long e = callName(*cd.meta, cands[d], capKey, false, pos, &cd.rule);
            if (e >= 0) return e;
            if (fires.size() > m.fire) {
                bool ranked = false;
                for (auto& r : meta.protoNfa->rank(s, pos)) if (r.branch == (int)d) ranked = true;
                if (!ranked) { forget(m); return -1; }
            }
            cut(m);
            return -1;
        }
        auto ranked = meta.protoNfa->rank(s, pos);
        for (auto& r : ranked) {
            const std::string& cand = cands[(size_t)r.branch];
            Cand& cd = pi.cands[(size_t)r.branch];
            const Mark m = mark();
            long e = callName(*cd.meta, cand, capKey, false, pos, &cd.rule);
            if (e >= 0) return e;   // the first candidate that matches is the proto's one answer
            cut(m);
        }
        return -1;
    }

    // …and matchSubMeta's own way with a proto: the first candidate, in the
    // automaton's order, that matches at all is the proto's answer. What
    // follows may send the match back into it (a `regex` candidate gives its
    // next answer); it never moves on to the next candidate.
    bool callProtoK(const NameMeta& meta, const std::string& capKey, long pos, const FnRef& k) {
        const auto& cands = *meta.proto;
        ProtoInfo& pi = protoInfoFor(meta);
        for (auto& r : meta.protoNfa->rank(s, pos)) {
            const std::string& cand = cands[(size_t)r.branch];
            Cand& cd = pi.cands[(size_t)r.branch];
            const NameMeta& cm = *cd.meta;
            const Mark m = mark();
            const long sc = cm.singleChar ? cm.singleChar->trySingleChar(s, pos) : -3;
            if (backtracks(cm) && (sc == -3 || sc == -2)) {
                regexStackCheck();
                bool matched = false;
                if (callRegex(cm, cand, capKey, false, pos, &cd.rule, [&](long e) { matched = true; return k(e); })) return true;
                if (matched) return false;
            }
            else {
                const long e = callName(cm, cand, capKey, false, pos, &cd.rule);
                if (e >= 0) return k(e);
            }
            cut(m);
        }
        return false;
    }

    // ---- leaves ------------------------------------------------------------
    long leaf(const Node* n, long pos) {
        long e = -1;
        leafSt.steps = 0;
        curRe->matchNode(n, leafSt, pos, [&](long x) { e = x; return true; });
        return e;
    }
    bool oneByteAt(long q) const {   // a character that is one ASCII byte, decided by the byte alone
        const unsigned char c = (unsigned char)s[(size_t)q];
        return c < 0x80 && c != '\r' && (q + 1 >= len || (unsigned char)s[(size_t)q + 1] < 0x80);
    }
    static bool inTbl(const FNode& f, unsigned char c) { return (f.tbl[c >> 6] >> (c & 63)) & 1; }

    LtmNfa* altNfa(const FNode& f) {
        const Node* n = f.n;
        if (!rakupp::ltmModeOn()) fastDecline("RAKUPP_LTM=0");
        LtmNfa* nfa = nullptr;
        {
            std::lock_guard<std::mutex> lk(ltmBuildMutex());
            if (curRe->guest_) {
                // a `<{ … }>` pattern is shared with other grammars: the
                // automaton over this one's rules is kept with this one's image
                auto& slot = state->guestNfa[n];
                if (!slot) {
                    LtmExpand ectx;
                    ectx.hooks = hooks;
                    gm.ltmExpand(ectx);
                    slot = LtmNfa::buildForAlt(*curRe, n, &ectx);
                }
                return slot && !slot->anyModelGap() ? slot.get() : nullptr;
            }
            if (n->ltmNfa && !n->ltmNfa->stillValid(hooks)) n->ltmNfa.reset();
            if (!n->ltmNfa) {
                LtmExpand ectx;
                ectx.hooks = hooks;
                gm.ltmExpand(ectx);
                n->ltmNfa = LtmNfa::buildForAlt(*curRe, n, &ectx);
            }
            nfa = n->ltmNfa.get();
        }
        return nfa && !nfa->anyModelGap() ? nfa : nullptr;
    }
    // matchNode's probe, for an alternation the automaton does not cover: each
    // branch matched once for where it ends, nothing fired and nothing kept,
    // then the longest first, ties in the order written.
    void probeOrder(const FNode& f, long pos, std::vector<int>& order) {
        std::vector<std::pair<long, int>> got;
        // (what the code under it does to the interpreter's dynamics is taken back)
        std::shared_ptr<void> snap = (altFx(f) && hooks->saveState) ? hooks->saveState() : nullptr;
        struct Depth { int& d; Depth(int& x) : d(x) { d++; } ~Depth() { d--; } } depth(probeDepth), here(probeHere);
        struct Cap { size_t& c; size_t was; Cap(size_t& x, size_t v) : c(x), was(x) { if (v < c) c = v; } ~Cap() { c = was; } }
            cap(flushCap, fires.size());
        // a branch that failed after a stand-in ranks by where it met it; the
        // probe around this one, if any, sees the furthest such place
        long furthest = gm.probeMethodPos_;
        for (size_t i = 0; i < f.kids.size(); i++) {
            const Mark m = mark();
            long e0 = -1;
            const long hits0 = gm.probeMethodHits_;
            gm.probeMethodPos_ = -1;
            mk(f.kids[i], pos, [&](long e) { e0 = e; return true; });
            forget(m);
            if (e0 >= 0) got.push_back({e0, (int)i});
            else if (gm.probeMethodHits_ != hits0 && gm.probeMethodPos_ >= pos) got.push_back({gm.probeMethodPos_, (int)i});
            if (gm.probeMethodPos_ > furthest) furthest = gm.probeMethodPos_;
        }
        gm.probeMethodPos_ = furthest;
        if (snap && hooks->restoreState) hooks->restoreState(snap);
        std::stable_sort(got.begin(), got.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (auto& g : got) order.push_back(g.second);
    }
    // The order an alternation tries its branches in at `pos`. `single` comes
    // back true when the next byte alone left one branch (or none) standing:
    // that branch was not confirmed by the automaton (see forget()).
    void altOrder(const FNode& f, long pos, std::vector<int>& order, bool& single) {
        const Node* n = f.n;
        single = false;
        if (n->firstMatch) {
            for (size_t i = 0; i < f.kids.size(); i++) order.push_back((int)i);
            return;
        }
        altDisp(f);
        if (f.gap) { probeOrder(f, pos, order); return; }
        const uint8_t d = dispatchAt(*f.disp, pos);
        if (d == Dispatch::NONE) { single = true; return; }
        if (d != Dispatch::MANY && !altFx(f)) { single = true; order.push_back((int)d); return; }
        LtmNfa* nfa = altNfa(f);
        if (!nfa) fastDecline("an alternation whose automaton changed");
        for (auto& r : nfa->rank(s, pos)) order.push_back(r.branch);
    }
    void altDisp(const FNode& f) {
        if (f.disp) return;
        auto d = std::make_unique<Dispatch>();
        if (!altNfa(f)) {
            f.gap = true;
            f.disp = std::move(d);
            return;
        }
        std::vector<First> firsts;
        for (auto& kd : f.kids) firsts.push_back(firstOf(kd, curRule, 0));
        fillDispatch(*d, firsts);
        f.disp = std::move(d);
    }
    // Can code run under `f`? (Settled by prepareTop; false where nothing was prepared.)
    bool subtreeFx(const FNode& f) {
        if (f.k == FK::Code || f.argCall || f.method || f.inl || (f.k == FK::Var && !f.backref) || (f.k == FK::Rep && !f.n->repCode.empty())) return true;
        if (f.k == FK::Sub && f.meta) {
            if (f.meta->proto) {
                auto pit = protoInfo.find(f.meta);
                if (pit != protoInfo.end())
                    for (auto& c : pit->second.cands) {
                        auto rit = rules.find(c.meta);
                        if (rit != rules.end() && rit->second->effects) return true;
                    }
            }
            else {
                auto rit = rules.find(f.meta);
                if (rit != rules.end() && rit->second->effects) return true;
            }
        }
        for (auto& kd : f.kids) if (subtreeFx(kd)) return true;
        return false;
    }
    bool altFx(const FNode& f) {
        if (!prepared) return false;
        if (f.fx < 0) f.fx = subtreeFx(f) ? 1 : 0;
        return f.fx == 1;
    }
    // Lower everything `top` can reach, build every automaton and dispatch
    // table, and work out which rules can reach code. True = done, and a
    // parse from `top` may run code; false = something is declined somewhere,
    // and then no code of this grammar is run by this matcher at all.
    void prepWalk(FRule& fr, const FNode& f, std::unordered_set<const NameMeta*>& seen) {
        if (f.k == FK::Alt && !f.n->firstMatch) altDisp(f);
        if (f.k == FK::Sub && !f.inl && f.n->ruleName != "sym") prepName(f.n->ruleName, seen);
        for (auto& kd : f.kids) prepWalk(fr, kd, seen);
    }
    // The program's code calls a rule by name through the cursor — `self.num`
    // in a block, an assertion, `:my`, an argument or a default; `self."$n"()`;
    // a `self` handed to a sub or kept in a variable — and no rule's text need
    // name that rule as `<num>`. So a rule whose text names the cursor asks for
    // what a method asks for: every rule of the grammar prepared, not only
    // those the entry rule reaches. (A literal 'self' in a pattern asks too.)
    void cursorNamed(const NameMeta& meta) {
        if (state->hasMethods || !meta.rule) return;
        const auto& rule = *static_cast<const GrammarMatcher::Rule*>(meta.rule);
        auto names = [](const std::string& text) { return text.find("self") != std::string::npos; };
        bool any = names(rule.pattern);
        for (auto& p : rule.params) any = any || names(p);
        for (auto& lc : rule.lits) any = any || names(lc.pattern);
        if (any) state->hasMethods = true;
    }
    void prepRule(const NameMeta& meta, const std::string& name, std::unordered_set<const NameMeta*>& seen) {
        if (meta.viaHow) fastDecline("a metaclass that overrides find_method");
        cursorNamed(meta);
        if (meta.isMethod || meta.isWs || !meta.rule) return;
        if (!seen.insert(&meta).second) return;
        if (!meta.noArg) { trialRule(meta, name, seen); return; }
        FRule& fr = ruleFor(meta, name);
        const Regex* re0 = curRe; const FRule* rule0 = curRule;
        curRe = fr.re; curRule = &fr;
        try { prepWalk(fr, fr.root, seen); } catch (...) { curRe = re0; curRule = rule0; throw; }
        curRe = re0; curRule = rule0;
    }
    // A rule with parameters has no one body: each call compiles the pattern
    // with its argument values written in as literals. Lower a stand-in of the
    // same shape — every `$param` a literal `x` — and every `multi` candidate,
    // so whatever this matcher declines in them it declines now, and what
    // they call is prepared too.
    void trialBody(const NameMeta& meta, const std::string& name, const std::string& pat,
                   const std::string& kind, std::unordered_set<const NameMeta*>& seen) {
        Regex tmp(pat, kind == "rule" ? "sr" : kind == "regex" ? "" : "r");
        if (!tmp.ok() || !tmp.root()) return;   // (the call will simply not match)
        if (tmp.p5_) fastDecline("a Perl 5 regex");
        FRule dummy; dummy.re = &tmp; dummy.name = name; dummy.meta = &meta;
        dummy.root = lower(&tmp, tmp.root());
        const Regex* re0 = curRe; const FRule* rule0 = curRule;
        curRe = &tmp; curRule = &dummy;
        trialDepth++;
        try { prepWalk(dummy, dummy.root, seen); } catch (...) { trialDepth--; curRe = re0; curRule = rule0; throw; }
        trialDepth--;
        curRe = re0; curRule = rule0;
    }
    void trialRule(const NameMeta& meta, const std::string& name, std::unordered_set<const NameMeta*>& seen) {
        state->usesParams = true;
        const auto& rule = *static_cast<const GrammarMatcher::Rule*>(meta.rule);
        std::map<std::string, std::string> fake;
        for (auto pname : rule.params) {
            auto dsep = pname.find('\x1f');
            if (dsep != std::string::npos) pname = pname.substr(0, dsep);
            if (!pname.empty() && pname[0] == ':') pname.erase(0, 1);
            fake[pname] = "x";
        }
        if (!rule.litOnly) trialBody(meta, name, rule.params.empty() ? rule.pattern : gm.interpParams(rule.pattern, fake), rule.kind, seen);
        for (auto& lc : rule.lits) trialBody(meta, name, lc.pattern, lc.kind, seen);
    }
    void prepName(const std::string& name, std::unordered_set<const NameMeta*>& seen) {
        const NameMeta& meta = gm.nameMeta(name);
        if (!meta.proto) { prepRule(meta, name, seen); return; }
        if (!seen.insert(&meta).second) return;
        ProtoInfo& pi = protoInfoFor(meta);
        for (size_t i = 0; i < pi.cands.size(); i++) prepRule(*pi.cands[i].meta, (*meta.proto)[i], seen);
    }
    bool prepareTop(const std::string& top) {
        auto it = state->tops.find(top);
        if (it != state->tops.end()) return it->second;
        // (a grammar with no `{` anywhere has no code: nothing to do ahead)
        bool any = state->needPrep;
        if (!any) for (auto& r : gm.rules)
            if (r.second.pattern.find_first_of("{$") != std::string::npos || !r.second.params.empty() || !r.second.lits.empty()) { any = true; break; }
        bool ok = false;
        if (any && grammarFastMode() == 1) {
            std::unordered_set<const NameMeta*> seen;
            preparing = true;
            try {
                prepName(top, seen);
                if (state->hasMethods) {
                    for (auto& r : gm.rules) prepName(r.first, seen);
                    for (auto& pr : gm.protos) prepName(pr.first, seen);
                }
                ok = true;
            }
            catch (const FastDecline& d) {
                static const bool trace = std::getenv("RAKUPP_GRAMMAR_FAST_TRACE") != nullptr;
                if (trace) std::cerr << "[grammar-fast] " << top << ": not prepared: " << d.why << "\n";
            }
            preparing = false;
            if (ok) {
                for (bool changed = true; changed; ) {
                    changed = false;
                    for (auto& kv : rules)
                        if (!kv.second->effects && subtreeFx(kv.second->root)) { kv.second->effects = true; changed = true; }
                }
                for (auto& kv : protoInfo)
                    for (auto& c : kv.second.cands) {
                        auto rit = rules.find(c.meta);
                        if (rit != rules.end() && rit->second->effects) kv.second.fx = true;
                    }
            }
        }
        state->tops[top] = ok;
        return ok;
    }
    // parse()'s highwater, for the diagnosis of a parse that fails after code
    // ran (any other failed parse is parse()'s own, and it keeps its own)
    void noteFail(long pos, const std::string& name) { if (prepared) gm.noteFail(pos, name); }
    void flushFires() {
        const size_t upto = std::min(fires.size(), flushCap);
        if (!hooks->onRule) { if (flushed < upto) flushed = upto; return; }
        while (flushed < upto) { ParseNode fp = fires[flushed].fp; flushed++; hooks->onRule(std::move(fp)); }
    }
    // matchNode's K::Code: a block runs and passes, an assertion decides.
    // the code runs where its rule was written (GrammarMatcher::currentHome)
    struct Home {
        std::vector<int>& h;
        Home(GrammarFast& g) : h(g.gm.homes_) {
            h.push_back(g.curRule && g.curRule->meta && g.curRule->meta->rule
                            ? static_cast<const GrammarMatcher::Rule*>(g.curRule->meta->rule)->home : 0);
            g.gm.codeFrame = {nullptr, &g, g.frameStart};
        }
        ~Home() { h.pop_back(); }
    };
    // The program's code is about to run: no way back, and the actions so far fire first.
    void aboutToRun(const char* what) {
        if (!prepared) fastDecline(what);
        flushFires();
        effectsDone = true;
    }
    GrammarHooks::NamedMap frameNamed() const {
        GrammarHooks::NamedMap named;
        for (size_t i = frameBase; i < stk.size(); i++)
            if (stk[i].key && !stk[i].synth) named[*stk[i].key] = {stk[i].pn.from, stk[i].pn.to};
        return named;
    }
    // The frame's match so far, for code handed no captures (RxCursor). Built
    // only for text that can read it: it copies the frame's captures.
    struct FrameCursor {
        GrammarHooks::NamedMap named;
        std::vector<std::pair<long, long>> caps;
        ChildMap children; RepMap reps;
        RxCursor cur;
        std::optional<RxCursorHold> hold;
        FrameCursor(const GrammarFast& g, const std::string& text, long pos) { if (rxReadsMatch(text)) { fill(g, pos); hold.emplace(cur, true); } }
        FrameCursor(const GrammarFast& g, long pos) { fill(g, pos); }
        FrameCursor(const FrameCursor&) = delete;
        void fill(const GrammarFast& g, long pos) {
            caps.assign((size_t)g.curRe->ncaps(), {-1, -1});
            for (size_t i = g.frameBase; i < g.stk.size(); i++) {
                const Ent& e = g.stk[i];
                if (!e.key) {
                    if (e.ci >= 0 && (size_t)e.ci < caps.size()) caps[(size_t)e.ci] = {e.pn.from, e.pn.to};
                    if (e.listCap) reps[e.ci].push_back({e.pn.from, e.pn.to});
                    continue;
                }
                if (!e.synth) named[*e.key] = {e.pn.from, e.pn.to};
                children[*e.key].push_back(e.pn);
            }
            cur.from = g.frameStart; cur.to = pos; cur.named = &named; cur.caps = &caps;
            cur.cc.children = &children; cur.cc.capReps = &reps;
            cur.cc.made = const_cast<std::shared_ptr<const void>*>(&g.made);
            cur.cc.listCaps = g.curRe->listCapsPtr(); cur.cc.listNames = g.curRe->listNamesPtr();
        }
    };
    // matchNode's K::VarMatch: a backreference, or a variable's text matched literally.
    long var(const FNode& f, long pos) {
        const Node* n = f.n;
        const std::string& lit = n->lit;
        auto same = [&](long cb, long ce) -> long {
            const long clen = ce - cb;
            if (clen < 0 || pos + clen > len) return -1;
            if (n->icase && f.backref && lit[1] != '<') {
                for (long i = 0; i < clen; i++)
                    if (ascii::tolower((unsigned char)s[(size_t)(pos + i)]) != ascii::tolower((unsigned char)s[(size_t)(cb + i)])) return -1;
            }
            else if (s.compare((size_t)pos, (size_t)clen, s, (size_t)cb, (size_t)clen) != 0) return -1;
            return pos + clen;
        };
        if (lit.size() > 3 && lit[1] == '<' && lit.back() == '>') {
            const std::string nm = lit.substr(2, lit.size() - 3);
            for (size_t i = stk.size(); i-- > frameBase; )
                if (stk[i].key && !stk[i].synth && *stk[i].key == nm) {
                    if (stk[i].pn.from < 0) return -1;
                    // (the named span is the last one filed, and no case folding)
                    const long cb = stk[i].pn.from, clen = stk[i].pn.to - cb;
                    if (clen < 0 || pos + clen > len) return -1;
                    if (s.compare((size_t)pos, (size_t)clen, s, (size_t)cb, (size_t)clen) != 0) return -1;
                    return pos + clen;
                }
            return -1;
        }
        if (lit.size() > 1 && ascii::isdigit((unsigned char)lit[1])) {
            const long ci = lit.size() < 19 ? std::stol(lit.substr(1)) : -1;
            if (ci >= 0 && curRe->listCaps_.count((int)ci)) {
                std::vector<std::pair<long, long>> occ;
                for (size_t i = frameBase; i < stk.size(); i++)
                    if (!stk[i].key && stk[i].ci == (int)ci && stk[i].listCap) occ.push_back({stk[i].pn.from, stk[i].pn.to});
                if (occ.size() > 1) {
                    std::string want;
                    for (auto& o : occ) if (o.first >= 0 && o.second >= o.first) want.append(s, (size_t)o.first, (size_t)(o.second - o.first));
                    if (pos + (long)want.size() > len) return -1;
                    if (s.compare((size_t)pos, want.size(), want) != 0) return -1;
                    return pos + (long)want.size();
                }
            }
            std::pair<long, long> sp{-1, -1};
            if (ci >= 0 && ci < curRe->ncaps() && frameCap((int)ci, sp) && sp.first >= 0) return same(sp.first, sp.second);
            return -1;
        }
        aboutToRun("variable in a rule");
        if (!hooks->str) return -1;
        std::string v;
        { Home home(*this); FrameCursor fc(*this, lit, pos); v = hooks->str(lit, frameNamed(), gm.currentParams()); }
        if (n->icase || n->imark) {
            Node ln; ln.k = K::Lit; ln.lit = std::move(v); ln.icase = n->icase; ln.imark = n->imark;
            long e = -1;
            leafSt.steps = 0;
            curRe->matchNode(&ln, leafSt, pos, [&](long x) { e = x; return true; });
            return e;
        }
        if (pos + (long)v.size() > len) return -1;
        if (s.compare((size_t)pos, v.size(), v) != 0) return -1;
        return pos + (long)v.size();
    }
    // `** { … }`: the bounds, asked when the quantifier is entered
    std::pair<long, long> repRange(const FNode& f, long pos) {
        aboutToRun("** { code }");
        if (!hooks->range) return {f.n->min, f.n->max};
        Home home(*this);
        FrameCursor fc(*this, f.n->repCode, pos);
        return hooks->range(f.n->repCode, frameNamed(), gm.currentParams());
    }
    long standIn(long pos) {
        gm.probeMethodHits_++;
        if (pos > gm.probeMethodPos_) gm.probeMethodPos_ = pos;
        return pos;
    }
    long code(const FNode& f, long pos) {
        const Node* n = f.n;
        if (probeDepth) {
            if (n->runOnly) { if (probeHere) return pos; }
            else if (readsMade(n->lit)) return standIn(pos);
        }
        aboutToRun("code in a rule");
        FrameCursor fc(*this, pos);
        const auto& named = fc.named; const auto& caps = fc.caps;
        const auto& params = gm.currentParams();
        Home home(*this);
        RxCursorCaps& cc = fc.cur.cc;
        if (n->runOnly) {
            cc.block = n->ltmStop;
            if (probeDepth && hooks->runCursor && n->lit.find("make") != std::string::npos) {
                // (a probe's `make` is the real one, or a stand-in: matchNode's K::Code)
                if (canFire && readsMade(n->lit)) return standIn(pos);
                try { hooks->runCursor(n->lit, frameStart, pos, named, caps, cc, params); }
                catch (const RakuError&) { return standIn(pos); }
            }
            else if (hooks->runCursor) hooks->runCursor(n->lit, frameStart, pos, named, caps, cc, params);
            else if (hooks->runCaps) hooks->runCaps(n->lit, frameStart, pos, named, caps, params);
            else if (hooks->run) hooks->run(n->lit, frameStart, pos, named, params);
            return pos;
        }
        bool ok = hooks->assertPassCursor ? hooks->assertPassCursor(n->lit, frameStart, pos, named, caps, cc, params)
                : hooks->assertPassCaps   ? hooks->assertPassCaps(n->lit, frameStart, pos, named, caps, params)
                : hooks->assertPass       ? hooks->assertPass(n->lit, frameStart, pos, named, params) : true;
        if (n->negate) ok = !ok;
        return ok ? pos : -1;
    }

    // forget() or cut(), for a branch the byte chose and that then failed
    void leaveSingle(const FNode& f, int b, long pos, const Mark& m) {
        if (fires.size() > m.fire) {
            bool ranked = false;
            if (LtmNfa* nfa = altNfa(f))
                for (auto& r : nfa->rank(s, pos)) if (r.branch == b) ranked = true;
            if (!ranked) { forget(m); return; }
        }
        cut(m);
    }

    // A capturing group matched pos..np: record it (matchNode's K::Group).
    // g0 = where the stack stood when the group was entered: what a
    // capture-scoping group takes out of the enclosing match starts there.
    // `own` = what the code in a capture-scoping group `make`d: `$0.made`, not `$/.made`.
    void pushGroup(const FNode& f, long pos, long np, size_t g0, const std::shared_ptr<const void>& own) {
        const Node* n = f.n;
        const int ci = n->capIndex;
        const std::string& cn = n->capName.empty() ? n->scopeKey : n->capName;
        if (!cn.empty()) {
            ParseNode leafPn; leafPn.from = pos; leafPn.to = np;
            leafPn.capLocal = n->capLocal; leafPn.made = own;
            // its own positional children, in its own numbering
            if (!n->scopeCaps.empty()) {
                leafPn.caps.assign(n->scopeCaps.size(), {-1, -1});
                std::set<int> lcaps; RepMap lreps;
                for (size_t i = 0; i < n->scopeCaps.size(); i++) {
                    const int g = n->scopeCaps[i];
                    if (g < 0 || g >= curRe->ncaps()) continue;
                    frameCap(g, leafPn.caps[i]);
                    if (!curRe->listCaps_.count(g)) continue;
                    lcaps.insert((int)i);
                    for (size_t j = frameBase; j < stk.size(); j++)
                        if (!stk[j].key && stk[j].ci == g && stk[j].listCap)
                            lreps[(int)i].push_back({stk[j].pn.from, stk[j].pn.to});
                }
                if (!lcaps.empty()) {
                    leafPn.listCaps = std::make_shared<const std::set<int>>(std::move(lcaps));
                    leafPn.capReps = std::make_shared<const RepMap>(std::move(lreps));
                }
            }
            if (n->nestNames) {
                // the names matched inside it hang off the capture, not the enclosing match
                std::shared_ptr<ChildMap> kids;
                size_t w = g0;
                for (size_t i = g0; i < stk.size(); i++) {
                    Ent& e = stk[i];
                    if (!e.key || *e.key == cn) { if (w != i) stk[w] = std::move(e); w++; continue; }
                    if (!kids) kids = std::make_shared<ChildMap>();
                    leafPn.named[*e.key] = {e.pn.from, e.pn.to};
                    (*kids)[*e.key].push_back(std::move(e.pn));
                }
                stk.erase(stk.begin() + (long)w, stk.end());
                if (kids) { leafPn.kids = kids; leafPn.listNames = curRe->listNamesPtr(); }
            }
            else if (!f.bracketAlias) {
                // a named group around a SUBRULE keeps that subrule's tree: the
                // frame's capture over exactly this span, first name in key order
                const Ent* pick = nullptr;
                for (size_t i = frameBase; i < stk.size(); i++) {
                    const Ent& e = stk[i];
                    if (!e.key || *e.key == cn) continue;
                    bool last = true;
                    for (size_t j = i + 1; j < stk.size() && last; j++) if (stk[j].key && *stk[j].key == *e.key) last = false;
                    if (!last) continue;
                    if (e.pn.from != pos || e.pn.to != np) continue;
                    if (!e.pn.kids && e.pn.named.empty() && e.pn.caps.empty() && !e.pn.made) continue;
                    if (!pick || *e.key < *pick->key) pick = &e;
                }
                if (pick) {
                    leafPn.name = cn;
                    leafPn.kids = pick->pn.kids; leafPn.made = pick->pn.made;
                    leafPn.named = pick->pn.named;
                    leafPn.caps = pick->pn.caps;
                    leafPn.listNames = pick->pn.listNames;
                }
            }
            stk.push_back({&cn, std::move(leafPn)});
            stk.back().synth = n->capName.empty();
        }
        if (ci >= 0) {
            Ent e{nullptr, ParseNode{}, ci, n->listCap};
            e.pn.from = pos; e.pn.to = np;
            stk.push_back(std::move(e));
        }
    }

    // ---- matching ----------------------------------------------------------
    // Where `f` ends when matched at `pos`, taking its first answer; -1 = no.
    // A failure may leave captures behind: whoever tries something else cuts.
    long first(const FNode& f, long pos) {
        switch (f.k) {
            case FK::Lit: {
                const std::string& l = f.n->lit;
                const long m = (long)l.size();
                if (pos + m > len) return -1;
                if (m && std::memcmp(s.data() + pos, l.data(), (size_t)m) != 0) return -1;
                const long e = pos + m;
                if (e < len && ((unsigned char)s[(size_t)e] >= 0x80 || s[(size_t)e] == '\n') && !endsGrapheme(s, e, len)) return -1;
                return e;
            }
            case FK::Class:
                if (pos >= len) return -1;
                if (f.fastClass && oneByteAt(pos)) return inTbl(f, (unsigned char)s[(size_t)pos]) ? pos + 1 : -1;
                return leaf(f.n, pos);
            case FK::Any:
                if (pos >= len) return -1;
                if (oneByteAt(pos)) return pos + 1;
                return leaf(f.n, pos);
            case FK::Leaf: return leaf(f.n, pos);
            case FK::Seq: return firstSeq(f, 0, pos);
            case FK::Alt: {
                std::vector<int> order; bool single;
                altOrder(f, pos, order, single);
                for (int b : order) {
                    const Mark m = mark();
                    long e = first(f.kids[(size_t)b], pos);
                    if (e >= 0) return e;
                    if (single) leaveSingle(f, b, pos, m); else cut(m);
                }
                return -1;
            }
            case FK::Rep: {
                if (!f.possessive) {
                    long e = -1;
                    return repBack(f, pos, [&](long x) { e = x; return true; }) ? e : -1;
                }
                long q = pos, cnt = 0;
                if (!repGrab(f, pos, q, cnt)) return -1;
                if (f.hasSep && f.n->sepTrail && cnt > 0) {
                    const Mark m = mark();
                    long sp = first(f.kids[1], q);
                    if (sp >= 0) return sp;
                    cut(m);
                }
                return q;
            }
            case FK::Group: return first(f.kids[0], pos);
            case FK::NGroup: {
                const size_t g0 = stk.size();
                std::shared_ptr<const void> around;
                if (f.n->nestNames) around.swap(made);
                const long e = first(f.kids[0], pos);
                const auto own = f.n->nestNames ? std::exchange(made, std::move(around)) : nullptr;
                if (e >= 0) pushGroup(f, pos, e, g0, own);
                return e;
            }
            case FK::Sub: {
                const Node* n = f.n;
                if (f.inl) {
                    long r = -1;
                    return callInline(f, pos, [&](long e) { r = e; return true; }) ? r : -1;
                }
                if (!f.meta) f.meta = &gm.nameMeta(n->ruleName);
                if (f.method) return callMethod(f, pos);
                if (f.argCall) return callArgs(f, pos, nullptr);
                return callName(*f.meta, n->ruleName, f.capKey, f.alsoBare, pos, &f.target);
            }
            case FK::Code: return code(f, pos);
            case FK::Var: return var(f, pos);
            case FK::Trim: {
                Ent e{nullptr, ParseNode{}, f.n->k == K::CapStart ? (int)TRIM_FROM : (int)TRIM_TO};
                e.pn.from = e.pn.to = pos;
                stk.push_back(std::move(e));
                return pos;
            }
            case FK::Look: {
                if (f.kids.empty()) return pos;
                // an isolated frame: nothing it captures is kept, `<sym>` is not its caller's
                const Mark m = mark();
                const size_t fb0 = frameBase; const std::string* sym0 = curSym; const long fs0 = frameStart;
                const auto made0 = made;
                if (f.n->behind) {
                    // matchNode's lookbehind: the inner pattern from each place
                    // within its own width of `pos`, nearest first, for a match
                    // that ends exactly here
                    const Node* n = f.n;
                    long lookMin = n->lookMin, lookMax = n->lookMax, lookChars = n->lookChars;
                    if (!n->lookWidthReady) {
                        tlWidthUsedLex = false;
                        Regex::MState wst{s, {}, {}, {}, nullptr, &gm};
                        auto w = curRe->nodeWidth(n->kids[0].get(), wst);
                        lookMin = w.lo; lookMax = w.hi; lookChars = w.chars;
                        if (!tlWidthUsedLex) { n->lookMin = w.lo; n->lookMax = w.hi; n->lookChars = w.chars; n->lookWidthReady = true; }
                    }
                    long lo = lookMax >= 0 ? pos - lookMax : lookChars >= 0 ? charsBack(s, pos, lookChars) : 0;
                    if (lo < 0) lo = 0;
                    bool hit = false;
                    for (long j = pos - lookMin; j >= lo && !hit; j--) {
                        frameBase = stk.size(); curSym = nullptr; frameStart = j;
                        hit = mk(f.kids[0], j, [&](long e) { return e == pos; });
                        frameBase = fb0; curSym = sym0; frameStart = fs0; made = made0;
                        cut(m);
                    }
                    return (hit != n->negate) ? pos : -1;
                }
                frameBase = stk.size(); curSym = nullptr; frameStart = pos;
                const long e = first(f.kids[0], pos);
                frameBase = fb0; curSym = sym0; frameStart = fs0; made = made0;
                cut(m);
                return ((e >= 0) != f.n->negate) ? pos : -1;
            }
        }
        return -1;
    }

    long firstSeq(const FNode& f, size_t i, long pos) {
        long p = pos;
        const size_t nk = f.kids.size();
        for (; i < nk; i++) {
            const FNode& kid = f.kids[i];
            if (kid.det || i + 1 == nk) {
                p = first(kid, p);
                if (p < 0) return -1;
                continue;
            }
            // the rest of the sequence decides which answer of this one stands
            long e = -1;
            bool ok = mk(kid, p, [&](long np) {
                long r = firstSeq(f, i + 1, np);
                if (r < 0) return false;
                e = r;
                return true;
            });
            return ok ? e : -1;
        }
        return p;
    }

    // The possessive grab of matchNode's K::Rep: as many items as will go, each
    // at its first answer. False when fewer than `min` went.
    bool repGrab(const FNode& f, long pos, long& q, long& cnt) {
        const Node* n = f.n;
        long mn = n->min, mx = n->max;
        if (!n->repCode.empty()) { auto r = repRange(f, pos); mn = r.first; mx = r.second; }
        const FNode& child = f.kids[0];
        if (!f.hasSep && child.k == FK::Class && child.fastClass) {
            long run = 0; bool decided = true;
            for (long p = pos; mx < 0 || run < mx; p++) {
                if (p >= len) break;
                if (!oneByteAt(p)) { decided = false; break; }
                if (!inTbl(child, (unsigned char)s[(size_t)p])) break;
                run++;
            }
            if (decided) {
                if (run < mn) return false;
                q = pos + run; cnt = run;
                return true;
            }
        }
        q = pos; cnt = 0;
        while (mx < 0 || cnt < mx) {
            const Mark im = mark();
            long np = -1;
            if (cnt > 0 && f.hasSep) {
                long sp = first(f.kids[1], q);
                if (sp >= 0) np = first(child, sp);
            }
            else np = first(child, q);
            if (np < 0) { cut(im); break; }
            if (np == q && mx >= 0) { cnt++; continue; }
            if (np == q) { if (!f.hasSep && cnt < mn) cnt = mn; break; }
            q = np; cnt++;
        }
        return cnt >= mn;
    }

    // A greedy quantifier that gives back (`!`, or the one a `rule`'s space
    // follows): the longest run first, then one item fewer, and so on.
    bool repBack(const FNode& f, long pos, const FnRef& k) {
        const Node* n = f.n;
        long mn = n->min, mx = n->max;
        if (!n->repCode.empty()) { auto r = repRange(f, pos); mn = r.first; mx = r.second; }
        const FNode& child = f.kids[0];
        if (!n->greedy || !(child.det && (!f.hasSep || f.kids[1].det))) return repCps(f, pos, mn, mx, k);
        if (!f.hasSep && child.k == FK::Class && child.fastClass) {
            long run = 0; bool decided = true;
            for (long p = pos; mx < 0 || run < mx; p++) {
                if (p >= len) break;
                if (!oneByteAt(p)) { decided = false; break; }
                if (!inTbl(child, (unsigned char)s[(size_t)p])) break;
                run++;
            }
            if (decided) {
                if (run < mn) return false;
                const Mark m = mark();
                for (long i = run; i >= mn; i--) {
                    if (k(pos + i)) return true;
                    cut(m);
                }
                return false;
            }
        }
        const K ck = child.n->k;
        const bool atomRun = !f.hasSep && (ck == K::Lit || ck == K::Any || ck == K::Class);
        // stops[i]: where i items end, and the capture state before the i-th went on
        std::vector<std::pair<long, Mark>> stops;
        stops.push_back({pos, mark()});
        long p = pos, c = 0;
        while (mx < 0 || c < mx) {
            const Mark im = mark();
            long np = -1;
            if (c > 0 && f.hasSep) {
                long sp = first(f.kids[1], p);
                if (sp >= 0) np = first(child, sp);
            }
            else np = first(child, p);
            // (a run of one atom stops at an empty item whatever the bound, as matchNode's does)
            if (np < 0 || (np == p && (mx < 0 || atomRun))) { cut(im); break; }
            stops.push_back({np, im});
            p = np; c++;
        }
        for (long i = (long)stops.size() - 1; i >= 0; i--) {
            const long at = stops[(size_t)i].first;
            if (i >= mn) {
                const Mark fm = mark();
                if (f.hasSep && n->sepTrail && i > 0) {
                    if (mk(f.kids[1], at, k)) return true;
                    cut(fm);
                }
                if (k(at)) return true;
                cut(fm);
            }
            cut(stops[(size_t)i].second);   // give the i-th item back
        }
        return false;
    }

    // matchNode's own recursion, for a frugal quantifier and for one whose item
    // (or separator) has more than one answer: an item is asked again before
    // the run gets shorter. Greedy = one more item first, then what follows;
    // frugal = what follows first.
    bool repCps(const FNode& f, long pos, long mn, long mx, const FnRef& k) {
        const Node* n = f.n;
        const FNode& child = f.kids[0];
        auto finish = [&](long q, long cnt) -> bool {
            if (f.hasSep && n->sepTrail && cnt > 0) {
                const Mark m = mark();
                if (mk(f.kids[1], q, k)) return true;
                cut(m);
            }
            return k(q);
        };
        auto rep = [&](auto&& self, long count, long p) -> bool {
            regexStackCheck();
            // (an empty item ends an unbounded run; a bounded one counts it)
            auto more = [&](long np) -> bool { return (np != p || mx >= 0) && self(self, count + 1, np); };
            auto one = [&]() -> bool {
                const Mark m = mark();
                const bool ok = (count > 0 && f.hasSep)
                              ? mk(f.kids[1], p, [&](long sp) { return mk(child, sp, more); })
                              : mk(child, p, more);
                if (!ok) cut(m);
                return ok;
            };
            const bool can = mx < 0 || count < mx;
            if (n->greedy) {
                if (can && one()) return true;
                return count >= mn && finish(p, count);
            }
            if (count >= mn) {
                const Mark m = mark();
                if (finish(p, count)) return true;
                cut(m);
            }
            return can && one();
        };
        return rep(rep, 0, pos);
    }

    // Match `f` at `pos` and hand each answer to `k` until one is taken.
    bool mk(const FNode& f, long pos, const FnRef& k) {
        if (f.det) {
            long e = first(f, pos);
            return e >= 0 && k(e);
        }
        switch (f.k) {
            case FK::Seq: return mkSeq(f, 0, pos, k);
            case FK::Alt: {
                std::vector<int> order; bool single;
                altOrder(f, pos, order, single);
                for (int b : order) {
                    const Mark m = mark();
                    bool reached = false;   // the branch matched, whatever `k` then said
                    if (mk(f.kids[(size_t)b], pos, [&](long e) { reached = true; return k(e); })) return true;
                    if (single && !reached) leaveSingle(f, b, pos, m); else cut(m);
                }
                return false;
            }
            case FK::Rep: {
                if (!f.possessive) return repBack(f, pos, k);
                long q = pos, cnt = 0;
                if (!repGrab(f, pos, q, cnt)) return false;
                if (f.hasSep && f.n->sepTrail && cnt > 0) {
                    const Mark m = mark();
                    if (mk(f.kids[1], q, k)) return true;
                    cut(m);
                }
                return k(q);
            }
            case FK::Sub: {
                const Node* n = f.n;
                if (f.inl) return callInline(f, pos, k);
                const NameMeta& meta = *f.meta;
                if (f.argCall) return callArgs(f, pos, &k) >= 0;
                if (meta.proto) return callProtoK(meta, f.capKey, pos, k);
                // (the one-character shortcut answers first, as in callName)
                const long sc = meta.singleChar ? meta.singleChar->trySingleChar(s, pos) : -3;
                if (sc != -3 && sc != -2) break;
                regexStackCheck();
                const bool alsoRule = f.alsoBare && !f.capKey.empty() && f.capKey != n->ruleName && f.capKey[0] != '\x01';
                return callRegex(meta, n->ruleName, f.capKey, alsoRule, pos, &f.target, k);
            }
            case FK::Group: return mk(f.kids[0], pos, k);
            case FK::NGroup: {
                const size_t g0 = stk.size();
                if (!f.n->nestNames)
                    return mk(f.kids[0], pos, [&](long np) { pushGroup(f, pos, np, g0, nullptr); return k(np); });
                // a scoping group rearranges what is below the top of the
                // stack: put it back as it was before the child tries again
                auto around = std::exchange(made, nullptr);
                const bool matched = mk(f.kids[0], pos, [&](long np) {
                    std::vector<Ent> was(stk.begin() + (long)g0, stk.end());
                    const auto own = std::exchange(made, around);
                    pushGroup(f, pos, np, g0, own);
                    if (k(np)) return true;
                    stk.erase(stk.begin() + (long)g0, stk.end());
                    for (auto& e : was) stk.push_back(std::move(e));
                    made = own;
                    return false;
                });
                if (!matched) made = std::move(around);
                return matched;
            }
            default: break;
        }
        long e = first(f, pos);
        return e >= 0 && k(e);
    }

    bool mkSeq(const FNode& f, size_t i, long pos, const FnRef& k) {
        long p = pos;
        const size_t nk = f.kids.size();
        for (; i < nk; i++) {
            const FNode& kid = f.kids[i];
            if (kid.det) {
                p = first(kid, p);
                if (p < 0) return false;
                continue;
            }
            return mk(kid, p, [&](long np) { return mkSeq(f, i + 1, np, k); });
        }
        return k(p);
    }

    // ---- the parse: GrammarMatcher::parse, for this subset -------------------
    bool run(const std::string& top, bool subparse, ParseNode& out, long& endOut, long startPos) {
        if (gm.hooks.viaHow) fastDecline("a metaclass that overrides find_method");
        prepared = prepareTop(top);
        frameStart = startPos;
        if (state->usesParams && prepared) {   // parse()'s own frame for the entry rule
            gm.scope_.push_back({});
            auto ti = gm.rules.find(top);
            gm.homes_.push_back(ti != gm.rules.end() && !gm.protos.count(top) ? ti->second.home : 0);
        }
        if (gm.protos.count(top)) {
            static const std::string key = "\x01proto";
            const NameMeta& pm = gm.nameMeta(top);
            long e = -1;
            // (a `regex` candidate gives back until the whole text fits, as an entry rule's body does)
            if (protoBacktracks(pm)) { if (!callProtoK(pm, key, startPos, [&](long x) { if (!subparse && x != len) return false; e = x; return true; })) e = -1; }
            else e = callName(pm, top, key, false, startPos);
            if (e < 0 || (!subparse && e != len) || stk.empty()) return false;
            out = std::move(stk.back().pn);
            out.actualRule = out.name;
            out.name = top;
            endOut = e;
            return true;
        }
        if (!gm.rules.count(top)) return false;
        const NameMeta& tm = gm.nameMeta(top);
        // (parse() takes the entry rule's body as it is, with the end of the
        // text as its continuation: a `regex` TOP gives back until it fits)
        // An entry rule with parameters: its defaults are bound (the
        // program's code), and the body compiled for them is the one matched.
        FRule* top0 = nullptr;
        if (tm.rule && !tm.noArg) {
            if (!prepared) fastDecline("a rule with parameters");
            flushFires();
            effectsDone = true;
            std::map<std::string, std::string> bound;
            const Regex* re = gm.compiledFor(*static_cast<const GrammarMatcher::Rule*>(tm.rule), top, "", bound);
            if (!re || !re->ok()) return false;
            top0 = &ruleForRe(tm, top, re);
            if (state->usesParams) gm.scope_.back() = std::move(bound);
        }
        FRule& fr = top0 ? *top0 : ruleFor(tm, top);
        curRe = fr.re; curSym = nullptr; frameBase = 0; curRule = &fr;
        long endPos = -1;
        bool ok = mk(fr.root, startPos, [&](long e) {
            if (!subparse && e != len) return false;
            endPos = e;
            return true;
        });
        if (!ok) return false;
        out.name = top; out.from = startPos; out.to = endPos; out.made = made;
        out.caps.assign((size_t)fr.re->ncaps(), {-1, -1});
        std::map<int, std::vector<std::pair<long, long>>> lr;
        freeze(0, out, &lr);
        out.listNames = fr.re->listNamesPtr();
        {
            std::set<int> lc = fr.re->listCapsPtr() ? *fr.re->listCapsPtr() : std::set<int>();
            fr.re->localizeCaps(out.caps, lc, lr);
            if (!lc.empty()) out.listCaps = std::make_shared<const std::set<int>>(std::move(lc));
            if (!lr.empty())
                out.capReps = std::make_shared<const std::map<int, std::vector<std::pair<long, long>>>>(std::move(lr));
        }
        endOut = endPos;
        return true;
    }
};

bool GrammarMatcher::fastParse(const std::string& input, const std::string& top, bool subparse,
                               ParseNode& out, long& endOut, long startPos, std::vector<ParseNode>& fireLog) {
    static const bool trace = std::getenv("RAKUPP_GRAMMAR_FAST_TRACE") != nullptr;
    std::vector<GrammarFast::Fire> fires;
    const char* why = nullptr;
    bool ok = false;
    bool effectsDone = false;   // a block of the grammar has run: this parse is the only one there will be
    size_t flushed = 0;
    const auto t0 = std::chrono::steady_clock::now();
    try {
        try {
            GrammarFast gf(*this, input, fires, effectsDone, flushed);
            ok = gf.run(top, subparse, out, endOut, startPos);
        }
        catch (const FastDecline&) {
            // A method of the grammar was met by a parse that had prepared
            // nothing: nothing has run, so prepare the grammar and go again.
            auto st = std::static_pointer_cast<GrammarFast::State>(fastState_);
            if (effectsDone || !st || !st->needPrep || !st->retried.insert(top).second) throw;
            st->tops.erase(top);
            fires.clear(); flushed = 0; out = ParseNode();
            GrammarFast gf(*this, input, fires, effectsDone, flushed);
            ok = gf.run(top, subparse, out, endOut, startPos);
        }
        if (!ok) why = "no match";
    }
    catch (const FastDecline& d) {
        why = d.why;
        if (effectsDone) gaveUpAfterCode(d.why);
    }
    // The stack guard: a rule that calls itself before it matches anything, or
    // a text nested too deep. parse() would only walk the same descent to the
    // same end, which takes seconds — so this one is the answer: what completed
    // on the way has its actions fired, as it would have had, and the error
    // goes on.
    catch (const RakuError& e) {
        if (e.message.rfind("Too many levels of recursion in a regex", 0) != 0) {
            if (effectsDone) throw;   // the program's own code threw, or code ran before this: it is the parse's error
            ok = false; why = "an exception";
        }
        else {
            if (trace) std::cerr << "[grammar-fast] " << top << ": X::Recursion\n";
            if (hooks.onRule) for (size_t i = flushed; i < fires.size(); i++) hooks.onRule(std::move(fires[i].fp));
            throw;
        }
    }
    // anything else it ran into, parse() runs into as well, and says so itself
    catch (...) { if (effectsDone) throw; ok = false; why = "an exception"; }
    if (trace)
        std::cerr << "[grammar-fast] " << top << ": " << (ok ? "compiled" : why) << " ("
                  << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() << " ms)\n";
    // No match after code ran: parse() must not run it again. The caller is
    // told the parse was taken and failed (endOut < 0).
    if (!ok && effectsDone) {
        if (hooks.onRule) for (size_t i = flushed; i < fires.size(); i++) hooks.onRule(std::move(fires[i].fp));
        out = ParseNode(); endOut = -1;
        return true;
    }
    if (!ok) { out = ParseNode(); return false; }
    fireLog.reserve(fires.size() - flushed);
    for (size_t i = flushed; i < fires.size(); i++) fireLog.push_back(std::move(fires[i].fp));
    return true;
}

bool fastCursorRule(GrammarFast* gf, const std::string& name, const std::string& args, long pos, ParseNode& out) {
    return gf->cursorRule(name, args, pos, out);
}
long fastCursorBuiltin(GrammarFast* gf, const std::string& name, long pos) { return gf->cursorBuiltin(name, pos); }

// RAKUPP_GRAMMAR_FAST=check: are two parse trees the same tree?
bool parseNodeSame(const ParseNode& a, const ParseNode& b, std::string& why) {
    auto fail = [&](const char* what) {
        why = std::string(what) + " at " + (a.name.empty() ? "(capture)" : a.name) + " " +
              std::to_string(a.from) + ".." + std::to_string(a.to) + " / " +
              (b.name.empty() ? "(capture)" : b.name) + " " + std::to_string(b.from) + ".." + std::to_string(b.to);
        return false;
    };
    if (a.name != b.name || a.actualRule != b.actualRule) return fail("name");
    if (a.from != b.from || a.to != b.to) return fail("span");
    if (a.capLocal != b.capLocal) return fail("capLocal");
    if ((a.aliasId != 0) != (b.aliasId != 0)) return fail("alias");
    if (a.caps != b.caps) return fail("caps");
    if (a.named.size() != b.named.size()) return fail("named count");
    for (auto ia = a.named.begin(), ib = b.named.begin(); ia != a.named.end(); ++ia, ++ib)
        if (ia->first != ib->first || ia->second != ib->second) return fail("named");
    auto setSame = [](const auto& x, const auto& y) {
        const bool ex = !x || x->empty(), ey = !y || y->empty();
        if (ex || ey) return ex == ey;
        return *x == *y;
    };
    if (!setSame(a.listNames, b.listNames)) return fail("listNames");
    if (!setSame(a.listCaps, b.listCaps)) return fail("listCaps");
    if (!setSame(a.capReps, b.capReps)) return fail("capReps");
    if ((a.dynScope != nullptr) != (b.dynScope != nullptr)) return fail("dynScope");
    const bool ka = a.kids && !a.kids->empty(), kb = b.kids && !b.kids->empty();
    if (ka != kb) return fail("kids");
    if ((a.kids != nullptr) != (b.kids != nullptr)) return fail("kids pointer");
    if (!ka) return true;
    if (a.kids->size() != b.kids->size()) return fail("kid keys");
    for (auto ia = a.kids->begin(), ib = b.kids->begin(); ia != a.kids->end(); ++ia, ++ib) {
        if (ia->first != ib->first) return fail("kid key");
        if (ia->second.size() != ib->second.size()) return fail("kid count");
        for (size_t i = 0; i < ia->second.size(); i++)
            if (!parseNodeSame(ia->second[i], ib->second[i], why)) return false;
    }
    return true;
}

// ---- the image: what a grammar compiled to, kept between parses ---------------
// Every parse builds a GrammarMatcher, and with it every rule's Regex, the
// name table, the automata and the lowered trees: 60 µs for a small grammar,
// which is the whole cost of parsing a short line. With the compiled matcher on
// a matcher hands these to a per-thread store when its parse is over, under
// the grammar's full text (every rule's name, kind, parameters and pattern),
// and the next matcher for the same text takes them back. What the name table
// learned from the interpreter (is there an action, is it a method) is asked
// again on the way in; any change, and the image is dropped.
namespace {
struct GrammarImage {
    std::shared_ptr<const std::string> print;   // GrammarTable::print
    bool viaHow = false;
    bool isFor(const GrammarMatcher& gm) const {
        return viaHow == (bool)gm.hooks.viaHow && (print == gm.table->print || *print == *gm.table->print);
    }
    std::map<std::string, std::unique_ptr<Regex>> cache;
    std::unordered_map<std::string, GrammarRuleMeta> metas;
    std::shared_ptr<void> fast;
};
// Held by pointer: a vector moves its elements when it grows only if their
// move is noexcept, and MSVC's std::map move is not, so it would copy them,
// and a map of unique_ptr cannot be copied (C2280 on the MSVC leg).
std::vector<std::unique_ptr<GrammarImage>>& grammarImages() { static thread_local std::vector<std::unique_ptr<GrammarImage>> v; return v; }
}

bool GrammarMatcher::adoptImage() {
    auto& imgs = grammarImages();
    size_t at = imgs.size();
    for (size_t i = 0; i < imgs.size(); i++) if (imgs[i]->isFor(*this)) { at = i; break; }
    if (at == imgs.size()) return false;
    GrammarImage img = std::move(*imgs[at]);
    imgs.erase(imgs.begin() + (long)at);   // in use: a nested parse of the same grammar builds its own
    for (auto& kv : img.metas) {
        NameMeta& m = kv.second;
        auto rit = rules.find(kv.first);
        const Rule* rule = rit != rules.end() ? &rit->second : nullptr;
        auto pit = protos.find(kv.first);
        const bool isMethod = !rule && pit == protos.end() && hooks.hasMethod && hooks.hasMethod(kv.first);
        const bool hasAct = hooks.hasAction && hooks.hasAction(kv.first);
        if ((rule != nullptr) != (m.rule != nullptr) || (pit != protos.end()) != (m.proto != nullptr) ||
            isMethod != m.isMethod || hasAct != m.hasAct || (hooks.viaHow && rule) != m.viaHow)
            return false;
        if (m.protoNfa && !m.protoNfa->stillValid(&hooks)) return false;
        m.rule = rule;
        m.proto = pit != protos.end() ? &pit->second : nullptr;
    }
    cache_ = std::move(img.cache);
    nameMeta_ = std::move(img.metas);
    fastState_ = std::move(img.fast);
    return true;
}

void GrammarMatcher::stashImage() {
    if (cache_.size() > 1024 || nameMeta_.empty()) return;   // (rules with arguments compile once per value)
    auto& imgs = grammarImages();
    for (size_t i = 0; i < imgs.size(); i++) if (imgs[i]->isFor(*this)) { imgs.erase(imgs.begin() + (long)i); break; }
    if (imgs.size() >= 8) imgs.erase(imgs.begin());
    auto img = std::make_unique<GrammarImage>();
    img->print = table->print;
    img->viaHow = (bool)hooks.viaHow;
    img->cache = std::move(cache_);
    img->metas = std::move(nameMeta_);
    img->fast = std::move(fastState_);
    cache_.clear(); nameMeta_.clear(); fastState_.reset();
    imgs.push_back(std::move(img));
}

} // namespace rakupp
