// RegexCode.cpp — running the code written inside a regex
//
// `{ … }`, `<?{ … }>`, `<!{ … }>`, `<{ … }>` and `** { … }` run while the
// engine matches. `~~` and the methods that take a regex each had hooks of
// their own for it, and only those of `~~` gave the code its match so far:
// `.subst(/ (\w) <?{ $0 eq 'b' }> /, …)` read a `$0` left by something else,
// and a `{ make … }` did not run. These are the hooks of both. (A grammar's
// are grammarParse's: its code also sees a rule's parameters, and `self`.)
#include "RegexCode.h"
#include "InterpreterParts.h"

namespace rakupp {

bool liftMatchVarQuiet();   // InterpreterRegex.cpp: a block sees its cursor as `$/`…
void restoreMatchVarQuiet(bool quiet, bool hadSlash);   // …under a quiet match (.grep) too
bool isRxSelfCall(const std::string& code);
Value rxSelfCallee(const std::string& code);

// Which of the hooks a pattern's text may call on. Too many do no harm: with
// no code in the compiled pattern none is called.
unsigned Interpreter::rxCodeWants(const std::string& p) {
    if (p.find('{') == std::string::npos) {
        unsigned w = p.find("<:") != std::string::npos && p.find('(') != std::string::npos ? +RxWants::Test : 0u;   // (`<:Prop(arg)>` is an assertion)
        // a call argument read when the match comes to it: `<at($n)>`
        if (p.find("($") != std::string::npos) w |= RxWants::Code;
        return w;
    }
    unsigned w = RxWants::Code;
    if (p.find("<{") != std::string::npos) w |= RxWants::Pattern;
    if (p.find("?{") != std::string::npos || p.find("!{") != std::string::npos ||
        (p.find("<:") != std::string::npos && p.find('(') != std::string::npos)) w |= RxWants::Test;
    if (p.find("**") != std::string::npos) w |= RxWants::Count;
    return w;
}

// Runs `code` with the cursor — the match so far, captures and all — as its
// `$/`, and so its `$0` and `$<name>`, and as its `$¢`; every one is put back
// after. The value is the code's: an assertion's answer, a pattern, or
// nothing a `{ … }` is asked for. An error the block may not raise is quiet
// (regexBlockErrorStaysQuiet) and answers Nil; a `die` leaves the match.
Value Interpreter::runRxCode(RxCodeRun& run, const std::string& code, const RxCodeAt& at, bool assertion) {
    const bool block = assertion || (at.cc && at.cc->block);
    const CodeFacts f = snippetFacts(code);
    auto built = [&](const RxMatch& m) {
        if (!run.orig) run.orig = std::make_shared<std::string>(run.subject);
        return matchFromSearch(m, run.subject, run.orig);
    };
    RxMatch cur; cur.matched = true; cur.from = at.from; cur.to = at.to;
    cur.caps = at.caps; cur.named = at.named;
    // …with the per-name OCCURRENCE LISTS when the engine offers them, so a
    // repeated name reads here with the shape the finished match will give it
    // (`<n> '+' <n> { $<n>.elems }` is 2, not 0) instead of collapsing to
    // whichever occurrence landed last.
    if (at.cc) {
        if (at.cc->children) cur.children = *at.cc->children;
        if (at.cc->capReps) cur.capReps = *at.cc->capReps;
        if (at.cc->listCaps) cur.listCaps = *at.cc->listCaps;
        cur.listNames = at.cc->listNames;
        if (at.cc->made) cur.made = *at.cc->made;
    }
    const Value cursor = built(cur);
    static const std::string kSlash = "$/", kCursor = "$\xC2\xA2", kSelf = "self";
    struct Hold {
        const std::shared_ptr<Env> env;
        bool hadSlash, quiet, cursorVar, selfVar = false, made = false;
        Value slash, was;
        ~Hold() {
            if (made) tctx().makeTargets.pop_back();
            if (selfVar) { env->undefine(kSelf); env->selfSlot = nullptr; }
            if (cursorVar) env->define(kCursor, was);
            if (hadSlash) if (Value* s = env->find(kSlash)) *s = std::move(slash);
            restoreMatchVarQuiet(quiet, hadSlash);
        }
    } hold{tctx().cur, false, false, f.cursor, false, false, Value::nil(), Value::nil()};
    if (Value* s = hold.env->find(kSlash)) { hold.hadSlash = true; hold.slash = *s; }
    if (f.cursor) if (Value* c = hold.env->find(kCursor)) hold.was = *c;
    // the block's `$/` is the cursor even where a `$/` parameter stands
    hold.quiet = liftMatchVarQuiet();
    setMatchVar(cursor, true);
    if (f.cursor) hold.env->define(kCursor, cursor);
    // `self` in a token's code is the cursor the token was entered with: where
    // the rule began, and for a routine matched directly (`~~ $tok`, `~~ &tok`)
    // where the scan began (rakudo#3410). Only where nothing else is `self`.
    if (f.self && !hold.env->findSelf()) {
        RxMatch sm; sm.matched = true; sm.from = sm.to = run.selfFrom >= 0 ? run.selfFrom : at.from;
        hold.env->define(kSelf, built(sm)); hold.selfVar = true;
    }
    Value made = cursor;   // (a copy of it, by which `$/.make(…)` knows its target)
    if (!assertion) { tctx().makeTargets.push_back(&made); hold.made = true; }
    Value out = Value::nil();
    try { out = evalRxCode(code, block, &run.states); }
    catch (RakuError& e) { if (!regexBlockErrorStaysQuiet(e)) throw; }
    if (made.pairVal() && at.cc && at.cc->made) *at.cc->made = rxMade(made.pairValS());
    return out;
}

// …and the code that is handed no captures: the engine's cursor is its match
// so far, when it reads one at all.
Value Interpreter::runRxCodeAtCursor(RxCodeRun& run, const std::string& code) {
    if (const RxCursor* at = rxReadsMatch(code) ? rxCursor() : nullptr)
        return runRxCode(run, code, {at->from, at->to, *at->named, *at->caps, &at->cc}, true);
    return evalRxCode(code, true, &run.states);
}

void Interpreter::rxCodeHooks(GrammarHooks& h, unsigned wants, RxCodeRun& run) {
    using NamedMap = GrammarHooks::NamedMap; using ParamMap = GrammarHooks::ParamMap;
    using Caps = std::vector<std::pair<long, long>>;
    if (wants & RxWants::Code)
        h.runCursor = [this, &run](const std::string& code, long from, long to, const NamedMap& named, const Caps& caps,
                                   const RxCursorCaps& cc, const ParamMap&) {
            runRxCode(run, code, {from, to, named, caps, &cc}, false);
        };
    // a `$var` atom a code block of the pattern changes (interpRegexPattern
    // leaves those for now): its Str when the match comes to it
    if (wants & RxWants::Code)
        h.str = [this, &run](const std::string& expr, const NamedMap&, const ParamMap&) -> std::string {
            if (Value* v = tctx().cur ? tctx().cur->find(expr) : nullptr) return v->toStr();
            return runRxCodeAtCursor(run, expr).toStr();
        };
    if (wants & RxWants::Test)
        h.assertPassCursor = [this, &run](const std::string& code, long from, long to, const NamedMap& named, const Caps& caps,
                                          const RxCursorCaps& cc, const ParamMap&) -> bool {
            return runRxCode(run, code, {from, to, named, caps, &cc}, true).truthy();
        };
    // `<{ … }>`: the block's VALUE is the pattern, decided at match time
    if (wants & RxWants::Pattern)
        h.dynRule = [this, &run](const std::string& code, long from, long to, const NamedMap& named, const Caps& caps,
                                 const ParamMap&, const std::string& flags) -> const Regex* {
            const RxCursor* at = rxReadsMatch(code) ? rxCursor() : nullptr;
            return dynRegexFor(isRxSelfCall(code) ? rxSelfCallee(code)
                                                  : runRxCode(run, code, {from, to, named, caps, at ? &at->cc : nullptr}, true), flags);
        };
    // `\w ** {$n}`, `** { 1..3 }`: without it the bounds are 0..*
    if (wants & RxWants::Count)
        h.range = [this, &run](const std::string& code, const NamedMap&, const ParamMap&) -> std::pair<long, long> {
            const bool unbounded = code.find("..*") != std::string::npos || code.find("..Inf") != std::string::npos ||
                                   code.find("..\xE2\x88\x9E") != std::string::npos;
            return dynQuantLimits(runRxCodeAtCursor(run, code), unbounded);
        };
}

std::shared_ptr<const Regex> compileRegexCached(const std::string& pat, const std::string& flags);   // InterpreterCore.cpp

// Does the pattern call a regex the program declared (`<two>`, `<&two>`)?
// Compiled code declares one into namedRegex_ alone and binds no `&two`, so
// both are asked.
bool Interpreter::rxCallsDeclared(const std::string& p) {
    for (size_t k = 0; k + 1 < p.size(); k++) {
        if (p[k] == '\\') { k++; continue; }
        if (p[k] != '<') continue;
        size_t b = k + 1;
        if (p[b] == '&' || p[b] == '.') b++;
        size_t e = b;
        while (e < p.size() && (ascii::isalnum((unsigned char)p[e]) || p[e] == '_' || p[e] == '-')) e++;
        if (e == b) continue;
        const std::string nm = p.substr(b, e - b);
        if (namedRegex_.count(nm)) return true;
        const Value* v = tctx().cur ? tctx().cur->find("&" + nm) : nullptr;
        if (v && v->t == VT::Code && v->code() && v->code()->ci().isRegexRoutine) return true;
    }
    return false;
}

CallRegex::CallRegex(Interpreter& in, const std::string& subject, const std::string& pattern)
    : I(in), subj(subject), re(compileRegexCached(pattern, "")), run{subj, orig, -1, {}} {
    unsigned wants = Interpreter::rxCodeWants(pattern);
    if (I.rxCallsDeclared(pattern) || ((wants & RxWants::Pattern) && !I.namedRegex_.empty())) {
        I.lexSubResolver(resolver, lexNames, use);
        lookup = I.lexRegexLookup();
        for (auto& nr : I.namedRegex_) wants |= Interpreter::rxCodeWants(nr.second);
    }
    if (wants) { I.rxCodeHooks(hooks, wants, run); use = &hooks; }
}
bool CallRegex::search(long pos, RxMatch& m) {
    LexRegexScope scope(lexNames.empty() ? nullptr : &lookup);   // (for this search: a `.split` has several of these)
    return re->ok() && pos <= (long)subj.size() && re->search(subj, pos, m, resolver, lexNames.empty() ? nullptr : &lexNames, use);
}
bool CallRegex::span(long pos, long& from, long& to) {
    if (!use && !resolver) return re->ok() && pos <= (long)subj.size() && re->searchSpan(subj, pos, from, to);
    RxMatch m;
    if (!search(pos, m)) return false;
    from = m.from; to = m.to;
    return true;
}
Value CallRegex::match(const RxMatch& m) {
    if (!orig) orig = std::make_shared<std::string>(subj);
    return I.matchFromSearch(m, subj, orig);
}

}
