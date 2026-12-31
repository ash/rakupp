// KeptCode.cpp — a snippet parsed once, however often it is run
//
// `<?{ $0 > 5 }>` was lexed and parsed at every match, and an `EVAL` of one
// text at every call: most of what either cost, and each tree was kept until
// the program ended, since a closure made in it may outlive the run. Here the
// tree is found again by its text, per thread.
//
// A text alone does not say how it parses. `f -5` is a call where a sub `f`
// is in scope and a subtraction where it is not; `4 plus 2` needs its
// operator; an EVAL names variables only its caller has. So beside the tree
// stand the questions the parse asked of the scope, and the tree is run again
// only where each has the answer it had (keptFits). Elsewhere the text is
// parsed, as before. A text that declares something a run installs — a sub, a
// class, a phaser, a `use` — is always parsed (codeFacts).
#include "KeptCode.h"
#include "BuiltinsShared.h"
#include "InterpreterParts.h"
#include "Unicode.h"
#include <cstring>

namespace rakupp {

namespace {

bool oneOf(std::string_view w, const char* list) {   // `list`: words, each with a space before and after it
    const size_t n = w.size();
    for (const char* p = std::strchr(list, w[0]); p; p = std::strchr(p + 1, w[0]))
        if (p[-1] == ' ' && std::strncmp(p, w.data(), n) == 0 && p[n] == ' ') return true;
    return false;
}

// Reads a snippet's facts off its text and, for `words`, the names that may be
// a routine's or a term's in it. It need not know Raku: a word inside a
// string is one name too many to ask about, no more. Of a text that is not kept
// no name is asked, and none is listed: it may be long, and the list is searched.
CodeFacts codeFacts(const std::string& s, std::vector<std::string>* words) {
    CodeFacts f;
    if (s.size() > 4096) f.keep = false;
    bool lineStart = true;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        if (c == '\n') { lineStart = true; i++; continue; }
        if (lineStart && c == '=') f.keep = false;   // pod
        if (c != ' ' && c != '\t') lineStart = false;
        if (c == '$' || c == '@' || c == '%') {
            const char n = i + 1 < s.size() ? s[i + 1] : '\0';
            if (c == '$' ? !n || std::strchr(" \t\n+-),;}]|~", n) : n == ')') f.stateful = true;   // an anonymous one
            if (c == '$' && n == '=') f.keep = false;   // `$=pod`
            if (n == '.' || n == '!') f.self = true;
            if (n && std::strchr("!.*?^:~=<", n)) i++;
            i++;
            if (i < s.size() && uniIdentCharAt(s, i, /*start=*/true)) i = uniIdentEnd(s, i);   // a variable: no word of its own
            continue;
        }
        if (uniIdentCharAt(s, i, /*start=*/true)) {
            const size_t e = uniIdentEnd(s, i);
            const std::string_view w(s.data() + i, e - i);
            const bool method = i && s[i - 1] == '.' && !(i > 1 && s[i - 2] == '.');
            if (!method) {
                if (oneOf(w, " use no need require import unit module package class role grammar enum subset constant sub"
                             " method submethod multi proto only macro token rule regex our augment supersede temp let"
                             " BEGIN CHECK INIT END ENTER LEAVE FIRST NEXT LAST KEEP UNDO PRE POST CATCH CONTROL DOC"
                             " QUIT CLOSE COMPOSE "))
                    f.keep = false;
                if (w == "my") f.declares = true;
                else if (oneOf(w, " state once ff fff ")) f.stateful = true;
                else if (w == "self") { f.self = true; if (e < s.size() && s[e] == '!') f.priv = true; }
                else if (words && f.keep && !oneOf(w, " if else elsif unless for given when default while until do True False ") &&
                         std::find(words->begin(), words->end(), w) == words->end())
                    words->emplace_back(w);
                if (w == "EVAL") f.self = f.cursor = true;
            }
            i = e;
            continue;
        }
        if (c >= 0x80) {
            if (c == 0xC2 && i + 1 < s.size() && (unsigned char)s[i + 1] == 0xA2) f.cursor = true;
            f.marks = true;
            i++;
            while (i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80) i++;
            continue;
        }
        i++;
    }
    return f;
}

// the user's own: a builtin bound under its name parses as the builtin does
signed char nameIn(Env* e, const std::string& amp, bool terms) {
    signed char r = 0;
    if (Value* v = e->find(amp); v && v->t == VT::Code && v->code() && !v->code()->ci().builtin) r = 1;
    if (terms && e->find(amp.substr(1))) r |= 2;
    return r;
}
// is the operator bound as `&infix:<plus>` spelled anywhere in the text? (a
// circumfix, with a space between its halves, when either half is)
bool opSpelled(const std::string& text, const std::string& key) {
    const size_t lt = key.find(":<") + 2;
    const std::string name = key.substr(lt, key.size() - lt - 1);
    const size_t sp = name.find(' ');
    if (sp == std::string::npos) return text.find(name) != std::string::npos;
    return text.find(name.substr(0, sp)) != std::string::npos || text.find(name.substr(sp + 1)) != std::string::npos;
}
// Sigilless terms whose spelling is no plain word (`my \term:<ℵ₀>`), as far as
// the text holds them. Asked only of a text with such a character in it.
size_t markTerms(Env* e, const std::string& text) {
    size_t h = 0;
    for (; e; e = e->parent.get())
        for (auto& kv : e->vars) {
            const std::string& n = kv.first;
            if (!n.empty() && (unsigned char)n.back() >= 0x80 && !std::strchr("$@%&", n[0]) && text.find(n) != std::string::npos)
                h += std::hash<std::string>{}(n);
        }
    return h;
}

struct KeptTable { KeptCode slot[64][2]; };
KeptCode* keptWay(std::string_view t, KeptCode::Kind kind) {
    static thread_local std::unique_ptr<KeptTable> tab[3];   // (each kind its own: a run of EVALs drops no regex's code)
    if (!tab[kind]) tab[kind].reset(new KeptTable);
    std::uint64_t h = t.size();
    if (t.size() >= 8) {
        std::uint64_t a, b, c;
        std::memcpy(&a, t.data(), 8); std::memcpy(&b, t.data() + t.size() - 8, 8);
        std::memcpy(&c, t.data() + (t.size() - 8) / 2, 8);
        h += a ^ (b * 0x9E3779B97F4A7C15ull) ^ (c * 0xC2B2AE3D27D4EB4Full);
    }
    else for (char c : t) h = h * 131 + (unsigned char)c;
    return tab[kind]->slot[(h * 0x9E3779B97F4A7C15ull) >> 58];
}
bool isText(const KeptCode& k, std::string_view t, KeptCode::Kind kind) {
    return k.kind == kind && k.text.size() == t.size() && std::memcmp(k.text.data(), t.data(), t.size()) == 0;
}
const void* classOfSelf(Env* e) {
    Value* s = e ? e->findSelf() : nullptr;
    return s && s->t == VT::Object && s->obj() ? s->obj()->cls.get() : nullptr;
}

}

// What a text says of itself, from its kept entry when it has one.
CodeFacts Interpreter::snippetFacts(const std::string& src, bool rule) {
    const auto kind = rule ? KeptCode::Rule : KeptCode::Regex;
    KeptCode* way = keptWay(src, kind);
    for (int i = 0; i < 2; i++) if (isText(way[i], src, kind)) return way[i].facts;
    return codeFacts(src, nullptr);
}

// Does each user operator spelled in the text parse here as it did where the
// tree was made? (false too when there are more of them than are listed)
static bool opsFit(Env* e, const KeptCode& k) {
    for (auto& o : k.ops) if (!opParsesAs(e->find(o.first), o.second)) return false;
    const int ops = userOpCount();
    if (ops < 0) return false;
    for (int i = k.opCount; i < ops; i++)
        if (opSpelled(k.text, userOpName(i)) && e->find(userOpName(i))) return false;
    return true;
}
static void noteOps(Env* e, KeptCode& k) {
    k.opCount = userOpCount();
    for (int i = 0; i < k.opCount; i++)
        if (const std::string& op = userOpName(i); opSpelled(k.text, op)) k.ops.emplace_back(op, opParseKey(e->find(op)));
}

// Would parsing this text here give the tree that was kept?
bool Interpreter::keptFits(const KeptCode& k) {
    Env* e = tctx().cur.get();
    if (!e || k.langRev != langRev_ || k.pkgPrefix != tctx().pkgPrefix) return false;
    if (k.facts.self && (e->findSelf() != nullptr) != k.self) return false;
    if (k.facts.priv && classOfSelf(e) != k.selfClass) return false;
    const bool eval = k.kind == KeptCode::Eval;
    for (auto& n : k.names) if (nameIn(e, n.first, eval) != n.second) return false;
    if (!opsFit(e, k)) return false;
    if (k.facts.marks && markTerms(e, k.text) != k.marks) return false;
    if (eval) {
        if (noStrictHere() != k.lax) return false;
        for (auto& v : k.outer) if (!e->find(v)) return false;
    }
    return true;
}

KeptCode* Interpreter::keptFor(const std::string& src, bool eval) {
    if (!g_classBodies.empty()) return nullptr;   // (a `method …` there is the class's)
    const auto kind = eval ? KeptCode::Eval : KeptCode::Regex;
    KeptCode* way = keptWay(src, kind);
    for (int i = 0; i < 2; i++)
        if (isText(way[i], src, kind) && way[i].prog && keptFits(way[i])) return &way[i];
    return nullptr;
}

// Keeps what evalString has just parsed. `outer`: the variables it names and
// does not declare.
void Interpreter::keepCode(const std::string& src, bool eval, const std::shared_ptr<Program>& prog, std::vector<std::string> outer) {
    if (!g_classBodies.empty() || !tctx().cur) return;
    const auto kind = eval ? KeptCode::Eval : KeptCode::Regex;
    KeptCode* way = keptWay(src, kind);
    if (isText(way[0], src, kind) && !way[0].prog) return;   // known for one that is not
    std::vector<std::string> words;
    KeptCode k;
    k.facts = codeFacts(src, &words);
    k.kind = kind;
    k.text = src;
    if (k.facts.keep && userOpCount() >= 0) {
        Env* e = tctx().cur.get();
        k.prog = prog;
        k.pkgPrefix = tctx().pkgPrefix; k.langRev = langRev_;
        k.self = e->findSelf() != nullptr; k.lax = eval && noStrictHere();
        if (k.facts.priv) k.selfClass = classOfSelf(e);
        for (auto& w : words) { std::string amp = "&" + w; const signed char is = nameIn(e, amp, eval); k.names.emplace_back(std::move(amp), is); }
        noteOps(e, k);
        if (k.facts.marks) k.marks = markTerms(e, src);
        k.outer = std::move(outer);
    }
    if (way[0].kind != KeptCode::None) way[1] = std::move(way[0]);
    way[0] = std::move(k);
}

// A `my $x = …` is in scope for its own initialiser: declared as its statement
// starts, and not before (evalString says why). A statement modifier's `my`
// declares in this scope too, and is there, undefined, when the condition
// skips it (`my $r = Nil unless $dir.chars`).
void Interpreter::predeclareStmt(Stmt* s) {
    if (s->kind == NK::IfStmt) {
        auto* is = static_cast<IfStmt*>(s);
        if (is->modifier && is->branches.size() == 1 && is->branches[0].second)
            for (auto& st : is->branches[0].second->stmts) if (st) predeclareStmt(st.get());
        return;
    }
    if (s->kind != NK::ExprStmt) return;
    Expr* e = static_cast<ExprStmt*>(s)->e.get();
    if (!e || e->kind != NK::Assign) return;
    Expr* t = static_cast<Assign*>(e)->target.get();
    if (!t || t->kind != NK::VarExpr) return;
    auto* ve = static_cast<VarExpr*>(t);
    // only a plain `my`: `state`, `our` and the trait/parameterized forms
    // own machinery that the declaration itself has to run
    if (!ve->declare || ve->d().declScope != "my" || ve->name.empty()) return;
    if (!ve->d().containerIs.empty() || ve->d().declTypeExpr || ve->d().declShape) return;
    if (tctx().cur->local(ve->name)) return;
    tctx().cur->define(ve->name, declInitial(ve, ve->name[0]));
}

Value Interpreter::runKept(KeptCode& k) {
    const std::shared_ptr<Program> prog = k.prog;   // (its slot may be given away while it runs)
    const bool eval = k.kind == KeptCode::Eval;
    EvalUnitScope unit(*this, tctx().cur);
    unitPush(prog.get());
    struct UnitGuard { Interpreter& I; ~UnitGuard() { I.unitPop(); } } unitG{*this};
    if (parallelMode_) unitSharingScan(prog->stmts, /*module=*/false);
    if (eval) hoistExprDecls(prog->stmts, tctx().cur.get(), &k.hoist);
    const bool ownedOutside = eval && tctx().curLoopFrame != ExecContext::kNoFrame;
    Value last = Value::nil();
    for (auto& s : prog->stmts) {
        predeclareStmt(s.get());
        const bool sunk = &s != &prog->stmts.back();   // (as evalString has it the first time)
        if (snippetStep(ownedOutside, last, [&] { last = exec(s.get(), sunk); return 0; })) return last;
    }
    return last;
}

// The tree of a grammar's code. Of the scope only the operators go into that
// parse, and a text that cannot be kept is parsed once per `.parse`, by the
// caller, for each way they parse (ruleOpsKey).
std::string Interpreter::ruleOpsKey(const std::string& src) {
    std::string key;
    Env* e = tctx().cur.get();
    if (userOpCount() < 0) return "?";
    for (int i = 0, n = e ? userOpCount() : 0; i < n; i++)
        if (const std::string& op = userOpName(i); opSpelled(src, op))
            if (Value* v = e->find(op)) key += op + opParseKey(v) + '\n';
    return key;
}
std::shared_ptr<Program> Interpreter::keptRuleCode(const std::string& src, CodeFacts& facts) {
    KeptCode* way = keptWay(src, KeptCode::Rule);
    for (int i = 0; i < 2; i++)
        if (isText(way[i], src, KeptCode::Rule) && way[i].langRev == langRev_ && tctx().cur && opsFit(tctx().cur.get(), way[i])) { facts = way[i].facts; return way[i].prog; }
    facts = codeFacts(src, nullptr);
    return nullptr;
}
void Interpreter::keepRuleCode(const std::string& src, const CodeFacts& facts, const std::shared_ptr<Program>& prog) {
    KeptCode* way = keptWay(src, KeptCode::Rule);
    if (!tctx().cur || userOpCount() < 0) return;
    if (isText(way[0], src, KeptCode::Rule) && way[0].langRev == langRev_ && opsFit(tctx().cur.get(), way[0])) return;
    if (way[0].kind != KeptCode::None) way[1] = std::move(way[0]);
    KeptCode k;
    k.kind = KeptCode::Rule; k.text = src; k.facts = facts; k.langRev = langRev_;
    if (facts.keep) k.prog = prog;
    noteOps(tctx().cur.get(), k);
    way[0] = std::move(k);
}

RxCodeScope::RxCodeScope(Interpreter& I, const std::string& code, const CodeFacts& f, bool block, Interpreter::RxStates* states)
    : t(I.tctx()) {
    const bool keeps = block && f.stateful && states;
    if (!keeps && !(block && f.declares)) return;
    on = true; cur = t.cur; state = t.curStateEnv;
    if (keeps) {
        std::shared_ptr<Env>* at = nullptr;
        for (auto& s : *states) if (s.first == code) at = &s.second;
        if (!at) { states->emplace_back(code, makeSlabShared<Env>()); at = &states->back().second; (*at)->stateFrame = true; }
        (*at)->parent = t.cur;
        t.cur = *at;
        t.curStateEnv = at->get();
    }
    if (f.declares) {
        auto own = makeSlabShared<Env>();
        own->parent = t.cur;
        t.cur = std::move(own);
    }
}

// Code written inside a regex. `block`: a `{ … }` or an assertion, whose `my`
// is its own, where a `:my …;` declares for the rest of the match. `states`:
// where this match's `state` variables live, one frame per block.
Value Interpreter::evalRxCode(const std::string& code, bool block, RxStates* states) {
    const CodeFacts f = block ? snippetFacts(code) : CodeFacts{};
    RxCodeScope scope(*this, code, f, block, states);
    if (KeptCode* k = keptFor(code, /*eval=*/false)) return runKept(*k);
    return evalString(code);
}

}
