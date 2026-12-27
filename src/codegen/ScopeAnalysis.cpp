#include "ScopeAnalysis.h"
#include "../AsciiCtype.h"
#include "../Codegen.h"
#include <cstring>
#include <utility>

namespace rakupp {

bool isP5Pattern(std::string_view pat);
std::vector<std::string> computePlaceholders(const std::vector<StmtPtr>& body);
std::vector<Block*> modifierBodies(Stmt* s);
bool declNamesItself(Expr* e, const char** why);

// A pattern the embedded engine can run correctly WITHOUT the surrounding
// compiled frame. In a native binary the engine resolves variables and code
// blocks against the interpreter-side environment, while the enclosing
// program's lexicals are C++ locals it cannot see — so `/a $x c/` silently
// fails to match, and `/ a { $n = 42 } b /` silently skips the assignment
// (both measured, both the wrong kind of wrong). Until codegen can bridge
// its frame into the engine, any expression-position regex that mentions a
// program variable, an interpolated subregex, or a code block falls back to
// bundling, where the interpreter owns every scope and all of it works.
//
// Grammar rules and named-regex declarations are NOT checked: their blocks
// run in match context ($/, `make`), which lives interpreter-side and works
// natively (verified; the slim differential suite re-verifies).
//
// The scan is char-class aware (`<[…]>` contents are literal, `<[a]+[b]>`
// set arithmetic included) and escape-aware (`\$` is a literal). `$`/`^` as
// anchors, `$0` backrefs and `$<name>` capture refs are match-state, not
// program variables, and stay allowed.
void requireEngineOnlyRegex(const std::string& pat, const char* what,
                            std::set<std::string>* scalarReads) {
    // (routine-wide: a statement handed to the interpreter on its own does not
    // carry the routine's locals the pattern names, so `sub mk { my $v = 'b';
    // regex { a $v } }` matched nothing; the whole routine stays interpreted)
    auto unsupported = [](const std::string& m) { throw CodegenError{m, /*routineWide=*/true}; };
    int cls = 0; bool esc = false;
    auto identStart = [](char c) { return ascii::isalpha((unsigned char)c) || c == '_'; };
    for (size_t i = 0; i < pat.size(); i++) {
        char c = pat[i];
        if (esc) { esc = false; continue; }
        if (c == '\\') { esc = true; continue; }
        if (cls > 0) {
            if (c == ']') {
                size_t j = i + 1;                  // `<[a]+[b]>` continues the class
                while (j < pat.size() && (pat[j] == '+' || pat[j] == '-')) j++;
                if (j < pat.size() && pat[j] == '[') { i = j; continue; }
                cls = 0;
            }
            continue;
        }
        if (c == '<' && i + 1 < pat.size()) {
            size_t j = i + 1;
            while (j < pat.size() && (pat[j] == '+' || pat[j] == '-' || pat[j] == '!' || pat[j] == '?')) j++;
            if (j < pat.size() && pat[j] == '[') { cls = 1; i = j; continue; }
            if (j < pat.size() && (pat[j] == '$' || pat[j] == '{'))
                unsupported(std::string(what) + " with an interpolated subregex (<$…>/<{…}>)");
            continue;
        }
        if (c == '{')
            unsupported(std::string(what) + " with an embedded code block ({…})");
        if ((c == '$' || c == '@' || c == '%') && i + 1 < pat.size()) {
            char n = pat[i + 1];
            if (scalarReads && c == '$' && identStart(n) && n != '_') {
                size_t end = i + 2;
                while (end < pat.size() && (ascii::isalnum((unsigned char)pat[end]) || pat[end] == '_' ||
                       ((pat[end] == '-' || pat[end] == '\'') && end + 1 < pat.size() && identStart(pat[end + 1]))))
                    end++;
                if ((end < pat.size() && (unsigned char)pat[end] >= 128) || (i && pat[i - 1] == '='))
                    unsupported(std::string(what) + " with an unsupported scalar interpolation: " + pat);
                scalarReads->insert(pat.substr(i, end - i));
                i = end - 1;
            } else if (identStart(n) || n == '*' || n == '!' || n == '.' || n == '?' ||
                       (unsigned char)n >= 128 || (scalarReads && n == '^'))
                unsupported(std::string(what) + " that interpolates a variable (" +
                            std::string(1, c) + " — native locals live outside the engine's scope): " + pat);
        }
    }
}


// The name a placeholder declares: `$^c` (and the named `$:c`) is the block's
// `$c`, which the body may also write without the twigil once the placeholder
// is in it — the interpreter's binder defines only the bare name. "" for any
// other name (`$::x` is a package lookup, not a placeholder).
std::string codegenPlaceholderBare(const std::string& n) {
    if (n.size() > 2 && (n[1] == '^' || (n[1] == ':' && n[2] != ':'))) return n.substr(0, 1) + n.substr(2);
    return "";
}
// …so the name sets the closure analysis keys on carry both spellings
void insertCodegenName(std::set<std::string>& s, const std::string& n) {
    s.insert(n);
    if (std::string b = codegenPlaceholderBare(n); !b.empty()) s.insert(b);
}
void RwReachAnalysis::scan(const std::vector<StmtPtr>& prog) {
    // the mainline, then one per block, routine or closure entered; only a
    // routine or closure between a use and its declaration can run later
    struct Scope {
        std::map<std::string, const void*> names;
        bool routine;
        std::map<std::string, RegexBinding> regexBindings;
    };
    std::vector<Scope> scopes{{{}, false, {}}};
    std::function<void(Expr*)> ex;
    std::function<void(Stmt*)> st;
    auto body = [&](const std::vector<StmtPtr>& b) { for (auto& s : b) st(s.get()); };
    auto scoped = [&](bool routine, const std::function<void()>& fn) {
        scopes.push_back({{}, routine, {}}); fn(); scopes.pop_back();
    };
    auto block = [&](Block* b) { if (b) scoped(false, [&] { body(b->stmts); }); };
    auto declare = [&](const std::string& n, const void* id, RegexBinding binding = {}) {
        if (!scopes.back().names.emplace(n, id).second) rwAmbiguous_.insert(n);
        scopes.back().regexBindings[n] = binding;
    };
    std::function<void(const std::vector<Param>&, bool)> scanParams = [&](const std::vector<Param>& ps, bool snapshot) {
        for (auto& p : ps) {
            if (!p.name.empty())
                declare(p.name, &p, {snapshot && p.sigil == '$' &&
                                     !p.isRw && !p.isRaw && !p.isCopy && !p.slurpy, nullptr});
            ex(p.whereExpr.get()); ex(p.litVal.get()); ex(p.defaultVal.get());
            for (auto& d : p.shapeDimExprs) ex(d.get());
            for (auto& tr : p.userTraits) ex(tr.second.get());
            if (p.subSig) scanParams(*p.subSig, snapshot && !p.isRw && !p.isRaw && !p.isCopy);
            if (p.codeSig) scanParams(*p.codeSig, false);
        }
    };
    auto params = [&](const std::vector<Param>& ps) { scanParams(ps, false); };
    auto inner = [&](const std::function<void()>& fn) { scoped(true, fn); };
    auto use = [&](const VarExpr* v) {
        const std::string& n = v->name;
        bool viaRoutine = false;   // a routine or closure lies between the use and the declaration
        for (size_t i = scopes.size(); i-- > 0;) {
            auto it = scopes[i].names.find(n);
            if (it == scopes[i].names.end()) { viaRoutine |= scopes[i].routine; continue; }
            rwUseDecl_[v] = it->second;
            if (viaRoutine) rwReachDecl_.insert(it->second);
            return;
        }
        rwReach_.insert(n);   // declared nowhere this walk saw: decided by name
    };
    // `* ~ $s` is a closure with no block written: a node with a `*`
    // operand is walked as a scope of its own, like a BlockExpr
    auto curried = [](Expr* e) {
        auto star = [](const ExprPtr& x) { return x && x->kind == NK::Whatever; };
        switch (e->kind) {
            case NK::Binary: return star(static_cast<Binary*>(e)->lhs) || star(static_cast<Binary*>(e)->rhs);
            case NK::Unary: return star(static_cast<Unary*>(e)->operand);
            case NK::MethodCall: return star(static_cast<MethodCall*>(e)->inv);
            case NK::Index: return star(static_cast<Index*>(e)->base) || star(static_cast<Index*>(e)->index);
            case NK::ChainExpr:
                for (auto& x : static_cast<ChainExpr*>(e)->operands) if (star(x)) return true;
                return false;
            default: return false;
        }
    };
    std::function<void(Expr*)> ex0;
    ex = [&](Expr* e) {
        if (e && curried(e)) inner([&] { ex0(e); });
        else ex0(e);
    };
    ex0 = [&](Expr* e) {
        if (!e) return;
        switch (e->kind) {
            case NK::IntLit: case NK::NumLit: case NK::BoolLit: case NK::Whatever:
            case NK::SelfTerm: case NK::NameTerm: case NK::AllomorphLit: return;
            case NK::StrLit: {
                const std::string& v = static_cast<StrLit*>(e)->v;
                if (v.size() > 1 && std::strchr("$@%&", v[0])) rwReach_.insert(v);
                return; }
            case NK::InterpStr: for (auto& x : static_cast<InterpStr*>(e)->parts) ex(x.get()); return;
            case NK::VarExpr: {
                auto* v = static_cast<VarExpr*>(e);
                if (v->declare) {
                    const bool boxedLocal = scopes.size() > 1 && v->name.size() > 1 && v->name[0] == '$' &&
                        v->d().declScope == "my" && v->d().declType.empty() && !v->d().declDynamic;
                    declare(v->name, v, {false, boxedLocal ? v : nullptr});
                    if (v->d().declDynamic) rwAmbiguous_.insert(v->name);   // a callee reaches it as CALLER::
                }
                else use(v);
                ex(v->d().declDefault.get()); ex(v->d().declShape.get()); ex(v->d().declTypeExpr.get());
                return; }
            case NK::ListExpr: for (auto& x : static_cast<ListExpr*>(e)->items) ex(x.get()); return;
            case NK::ArrayLit: for (auto& x : static_cast<ArrayLit*>(e)->items) ex(x.get()); return;
            case NK::HashLit: for (auto& x : static_cast<HashLit*>(e)->items) ex(x.get()); return;
            case NK::Assign: ex(static_cast<Assign*>(e)->target.get()); ex(static_cast<Assign*>(e)->value.get()); return;
            case NK::Binary: ex(static_cast<Binary*>(e)->lhs.get()); ex(static_cast<Binary*>(e)->rhs.get()); return;
            case NK::Unary: ex(static_cast<Unary*>(e)->operand.get()); return;
            case NK::Call: {
                auto* c = static_cast<Call*>(e);
                if (c->name == "EVAL" || c->name == "EVALFILE") rwReachUnknown_ = true;
                ex(c->callee.get());
                for (auto& x : c->args) ex(x.get());
                return; }
            case NK::MethodCall: {
                auto* m = static_cast<MethodCall*>(e);
                if (m->method == "EVAL" || m->method == "EVALFILE") rwReachUnknown_ = true;
                ex(m->inv.get()); ex(m->methodExpr.get());
                for (auto& x : m->args) ex(x.get());
                return; }
            case NK::Index: ex(static_cast<Index*>(e)->base.get()); ex(static_cast<Index*>(e)->index.get()); return;
            case NK::Ternary: { auto* t = static_cast<Ternary*>(e); ex(t->cond.get()); ex(t->then.get()); ex(t->els.get()); return; }
            case NK::Range: ex(static_cast<RangeExpr*>(e)->from.get()); ex(static_cast<RangeExpr*>(e)->to.get()); return;
            case NK::Pair: ex(static_cast<PairExpr*>(e)->keyExpr.get()); ex(static_cast<PairExpr*>(e)->value.get()); return;
            case NK::BlockExpr: {
                auto* b = static_cast<BlockExpr*>(e);
                inner([&] { params(b->params); body(b->body); });
                return; }
            case NK::RegexLit: {
                auto* rx = static_cast<RegexLit*>(e);
                rwReachText_.push_back(rx->pattern);
                if (!rx->declKind.empty() || rx->pattern.find('$') == std::string::npos ||
                    isP5Pattern(rx->pattern) || rx->pattern.find(';') != std::string::npos) return;
                std::set<std::string> reads;
                try { requireEngineOnlyRegex(rx->pattern, "a regex", &reads); }
                catch (const CodegenError&) { return; }
                if (reads.empty()) return;
                std::map<std::string, RegexBinding> bindings;
                for (const auto& name : reads) {
                    for (auto frame = scopes.rbegin(); frame != scopes.rend(); ++frame) {
                        auto binding = frame->regexBindings.find(name);
                        if (binding == frame->regexBindings.end()) continue;
                        if (binding->second.readonly || binding->second.cell)
                            bindings.emplace(name, binding->second);
                        break;
                    }
                }
                if (bindings.size() != reads.size()) return;
                for (const auto& [name, binding] : bindings) {
                    if (!binding.cell) continue;
                    regexCellDecls_.insert(binding.cell);
                    regexCellNames_.insert(name);
                }
                regexBindings_.emplace(rx, std::move(bindings));
                return;
            }
            case NK::SubstLit:
                rwReachText_.push_back(static_cast<SubstLit*>(e)->pattern);
                rwReachText_.push_back(static_cast<SubstLit*>(e)->repl);
                return;
            case NK::ChainExpr: for (auto& x : static_cast<ChainExpr*>(e)->operands) ex(x.get()); return;
            case NK::NqpOp: for (auto& x : static_cast<NqpOp*>(e)->args) ex(x.get()); return;
            default: rwReachUnknown_ = true; return;   // SymbolicRef, and whatever comes later
        }
    };
    st = [&](Stmt* s) {
        if (!s) return;
        switch (s->kind) {
            case NK::ExprStmt: ex(static_cast<ExprStmt*>(s)->e.get()); return;
            case NK::VarDecl: {
                auto* d = static_cast<VarDecl*>(s);
                for (auto& n : d->names) declare(n, d);
                ex(d->init.get());
                return; }
            case NK::SubDecl: {
                auto* d = static_cast<SubDecl*>(s);
                ex(d->nameExpr.get());
                for (auto& x : d->immediateArgs) ex(x.get());
                inner([&] {
                    scanParams(d->params, true);
                    for (auto& alt : d->altParams) params(alt);
                    body(d->body);
                    ex(d->retLiteral.get()); ex(d->deprecatedWith.get());
                    ex(d->nativeLibExpr.get()); ex(d->nativeSymExpr.get());
                });
                return; }
            case NK::IfStmt: {
                auto* f = static_cast<IfStmt*>(s);
                for (size_t k = 0; k < f->branches.size(); k++) {
                    ex(f->branches[k].first.get());
                    scoped(false, [&] {
                        if (k < f->branchVars.size()) scopes.back().regexBindings[f->branchVars[k]] = {};
                        if (!k && !f->thenVar.empty()) scopes.back().regexBindings[f->thenVar] = {};
                        if (k < f->branchParams.size()) params(f->branchParams[k]);
                        block(f->branches[k].second.get());
                    });
                }
                scoped(false, [&] {
                    if (!f->elseVar.empty()) scopes.back().regexBindings[f->elseVar] = {};
                    params(f->elseParams); block(f->elseBlock.get());
                });
                return; }
            case NK::WhileStmt: {
                auto* w = static_cast<WhileStmt*>(s);
                ex(w->cond.get());
                scoped(false, [&] {
                    if (!w->var.empty()) scopes.back().regexBindings[w->var] = {};
                    params(w->params); block(w->body.get());
                });
                return; }
            case NK::ForStmt: {
                auto* f = static_cast<ForStmt*>(s);
                ex(f->list.get());
                scoped(false, [&] {
                    scanParams(f->params, !f->rwVars);
                    for (size_t i = 0; i < f->vars.size(); ++i) {
                        const auto& name = f->vars[i];
                        const bool readonly = !f->rwVars && (i >= f->varTraits.size() || f->varTraits[i] == 0);
                        scopes.back().regexBindings[name] = {readonly, nullptr};
                    }
                    block(f->body.get());
                });
                return; }
            case NK::LoopStmt: {
                auto* l = static_cast<LoopStmt*>(s);
                ex(l->init.get()); ex(l->cond.get()); ex(l->incr.get()); block(l->body.get());
                return; }
            case NK::RepeatStmt: { auto* r = static_cast<RepeatStmt*>(s); ex(r->cond.get()); block(r->body.get()); return; }
            case NK::Block: block(static_cast<Block*>(s)); return;
            case NK::ReturnStmt: ex(static_cast<ReturnStmt*>(s)->value.get()); return;
            case NK::LastStmt: case NK::NextStmt: case NK::RedoStmt: case NK::EmptyStmt: return;
            case NK::UseStmt: {
                auto* u = static_cast<UseStmt*>(s);
                ex(u->ifCond.get()); ex(u->fileExpr.get()); ex(u->argExpr.get());
                return; }
            case NK::GivenStmt: {
                auto* g = static_cast<GivenStmt*>(s);
                ex(g->topic.get());
                scoped(false, [&] {
                    if (!g->var.empty()) scopes.back().regexBindings[g->var] = {};
                    params(g->params); block(g->body.get());
                });
                scoped(false, [&] {
                    if (!g->elseVar.empty()) scopes.back().regexBindings[g->elseVar] = {};
                    params(g->elseParams); block(g->elseBody.get());
                });
                return; }
            case NK::WhenStmt: { auto* w = static_cast<WhenStmt*>(s); ex(w->cond.get()); block(w->body.get()); return; }
            case NK::ClassDecl: {
                auto* c = static_cast<ClassDecl*>(s);
                ex(c->nameExpr.get()); ex(c->verExpr.get()); ex(c->authExpr.get()); ex(c->apiExpr.get());
                inner([&] {
                    params(c->roleParams);
                    for (auto& ra : c->roleArgs) for (auto& x : ra.second) ex(x.get());
                    for (auto& tr : c->userTraits) ex(tr.second.get());
                    body(c->body);
                });
                return; }
            case NK::EnumDecl: ex(static_cast<EnumDecl*>(s)->values.get()); return;
            case NK::NamedRegexDecl: rwReachText_.push_back(static_cast<NamedRegexDecl*>(s)->pattern); return;
            case NK::SubsetDecl: inner([&] { ex(static_cast<SubsetDecl*>(s)->where.get()); }); return;
            default: rwReachUnknown_ = true; return;
        }
    };
    body(prog);
}
// Can this variable be moved into an `is rw` call's argument list?
bool RwReachAnalysis::movable(const VarExpr* v) const {
    if (rwReachUnknown_ || v->declare || v->nativeIntRead || v->nativeNumRead || v->nativeStrRead) return false;
    const std::string& n = v->name;
    if (n.size() < 2 || n[0] != '$' || !(nameLetterAt(n, 1) || n[1] == '_')) return false;
    if (rwReach_.count(n) || rwAmbiguous_.count(n)) return false;
    auto it = rwUseDecl_.find(v);
    if (it == rwUseDecl_.end() || rwReachDecl_.count(it->second)) return false;
    for (auto& t : rwReachText_) if (t.find(n) != std::string::npos) return false;
    return true;
}

const RwReachAnalysis::RegexBindings* RwReachAnalysis::regexBindings(const RegexLit* regex) const {
    auto entry = regexBindings_.find(regex);
    return entry == regexBindings_.end() ? nullptr : &entry->second;
}

namespace {

struct ClosureScan {
    const std::set<std::string>& topVars_;
    const CodegenSignatureOf& sigOf;
    ClosureCaptures captures;

    void collectClosureLocals(const std::vector<StmtPtr>& body, std::set<std::string>& out) {
        std::function<void(Expr*)> ex = [&](Expr* e) {
            if (!e) return;
            if (e->kind == NK::VarExpr) { auto* v = static_cast<VarExpr*>(e); if (v->declare && v->name.size() > 1) out.insert(v->name); return; }
            if (e->kind == NK::Assign) { auto* a = static_cast<Assign*>(e); ex(a->target.get()); ex(a->value.get()); return; }
            if (e->kind == NK::ListExpr) { for (auto& it : static_cast<ListExpr*>(e)->items) ex(it.get()); return; }
            if (e->kind == NK::Binary) { auto* b = static_cast<Binary*>(e); ex(b->lhs.get()); ex(b->rhs.get()); return; }
            if (e->kind == NK::Unary) { ex(static_cast<Unary*>(e)->operand.get()); return; }
            // do NOT descend into a nested BlockExpr — it has its own scope
        };
        std::function<void(Stmt*)> st = [&](Stmt* s) {
            if (!s) return;
            switch (s->kind) {
                case NK::ExprStmt: ex(static_cast<ExprStmt*>(s)->e.get()); break;
                case NK::IfStmt: { auto* f = static_cast<IfStmt*>(s); for (auto& br : f->branches) { ex(br.first.get()); collectClosureLocals(br.second->stmts, out); } if (f->elseBlock) collectClosureLocals(f->elseBlock->stmts, out); break; }
                case NK::WhileStmt: case NK::LoopStmt: case NK::RepeatStmt: case NK::ForStmt: case NK::Block: case NK::GivenStmt: case NK::WhenStmt: {
                    // loop/block scopes: their inner `my` doesn't leak, but a `my` here
                    // is still local to the closure body — collect conservatively.
                    for (Block* body : modifierBodies(s)) collectClosureLocals(body->stmts, out);
                    if (s->kind == NK::Block) collectClosureLocals(static_cast<Block*>(s)->stmts, out);
                    break;
                }
                default: break;
            }
        };
        for (auto& s : body) st(s.get());
    }
    bool exprAssignsCaptured(Expr* e, const std::set<std::string>& local) {
        if (!e) return false;
        auto isCapturedTarget = [&](Expr* t) -> bool {
            if (t->kind != NK::VarExpr) return false;
            auto* v = static_cast<VarExpr*>(t);
            if (v->declare) return false;
            const std::string& n = v->name;
            if (n.size() < 2 || !(n[0] == '$' || n[0] == '@' || n[0] == '%')) return false;
            if (!(nameLetterAt(n, 1) || n[1] == '_')) return false; // skip $*/$!//etc.
            return !local.count(n) && !topVars_.count(n); // captured enclosing local
        };
        switch (e->kind) {
            case NK::Assign: { auto* a = static_cast<Assign*>(e); if (a->op.size() && a->op.back() == '=' && a->op != "==" && a->op != "!=" && a->op != ">=" && a->op != "<=" && isCapturedTarget(a->target.get())) return true; return exprAssignsCaptured(a->value.get(), local); }
            case NK::Unary: { auto* u = static_cast<Unary*>(e); if ((u->op == "++" || u->op == "--") && isCapturedTarget(u->operand.get())) return true; return exprAssignsCaptured(u->operand.get(), local); }
            case NK::Binary: { auto* b = static_cast<Binary*>(e); return exprAssignsCaptured(b->lhs.get(), local) || exprAssignsCaptured(b->rhs.get(), local); }
            case NK::Ternary: { auto* t = static_cast<Ternary*>(e); return exprAssignsCaptured(t->cond.get(), local) || exprAssignsCaptured(t->then.get(), local) || exprAssignsCaptured(t->els.get(), local); }
            case NK::Call: { auto* c = static_cast<Call*>(e); for (auto& x : c->args) if (exprAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::NqpOp: { for (auto& x : static_cast<NqpOp*>(e)->args) if (exprAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::MethodCall: { auto* m = static_cast<MethodCall*>(e); if (m->mutate && isCapturedTarget(m->inv.get())) return true; if (exprAssignsCaptured(m->inv.get(), local)) return true; for (auto& x : m->args) if (exprAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::ListExpr: { for (auto& x : static_cast<ListExpr*>(e)->items) if (exprAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::Index: { auto* ix = static_cast<Index*>(e); return exprAssignsCaptured(ix->base.get(), local) || (ix->index && exprAssignsCaptured(ix->index.get(), local)); }
            default: return false;
        }
    }
    bool stmtAssignsCaptured(Stmt* s, const std::set<std::string>& local) {
        if (!s) return false;
        switch (s->kind) {
            case NK::ExprStmt: return exprAssignsCaptured(static_cast<ExprStmt*>(s)->e.get(), local);
            case NK::ReturnStmt: { auto* r = static_cast<ReturnStmt*>(s); return r->value && exprAssignsCaptured(r->value.get(), local); }
            case NK::IfStmt: { auto* f = static_cast<IfStmt*>(s); for (auto& br : f->branches) { if (exprAssignsCaptured(br.first.get(), local)) return true; for (auto& x : br.second->stmts) if (stmtAssignsCaptured(x.get(), local)) return true; } if (f->elseBlock) for (auto& x : f->elseBlock->stmts) if (stmtAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::WhileStmt: case NK::LoopStmt: case NK::RepeatStmt: case NK::ForStmt: { auto* b = loopBodyOf(s); if (b) for (auto& x : b->stmts) if (stmtAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::Block: { for (auto& x : static_cast<Block*>(s)->stmts) if (stmtAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::GivenStmt: { auto* g = static_cast<GivenStmt*>(s); if (g->body) for (auto& x : g->body->stmts) if (stmtAssignsCaptured(x.get(), local)) return true; return false; }
            default: return false;
        }
    }
    Block* loopBodyOf(Stmt* s) {
        switch (s->kind) {
            case NK::WhileStmt: return static_cast<WhileStmt*>(s)->body.get();
            case NK::LoopStmt: return static_cast<LoopStmt*>(s)->body.get();
            case NK::RepeatStmt: return static_cast<RepeatStmt*>(s)->body.get();
            case NK::ForStmt: return static_cast<ForStmt*>(s)->body.get();
            default: return nullptr;
        }
    }
    // Collect names assigned inside any (transitively) nested closure, that are
    // not local to that closure — i.e. mutated captures.
    void collectMutatedCaptures(const std::vector<StmtPtr>& body, std::set<std::string> local,
                                bool inClosure, std::set<std::string>& out) {
        auto record = [&](Expr* t) {
            if (!t) return;
            if (!inClosure) {   // a write outside every closure: see outerWrites_
                while (t && t->kind == NK::Index) t = static_cast<Index*>(t)->base.get();
                if (t && t->kind == NK::VarExpr && !static_cast<VarExpr*>(t)->declare)
                    captures.outerWrites.insert(static_cast<VarExpr*>(t)->name);
                return;
            }
            // Mutating THROUGH a subscript mutates the variable: `%bag{$k}++`,
            // `@result[$i] += 1`, `@ready[$p].push(…)` all write to the container.
            // Only a bare VarExpr counted before, so a hash or array a closure
            // updated by key was not made a cell — it was captured by value, came
            // out `const` inside the lambda, and the generated C++ would not
            // compile ("binding reference of type Value& to const Value").
            while (t->kind == NK::Index) t = static_cast<Index*>(t)->base.get();
            if (!t || t->kind != NK::VarExpr) return;
            auto* v = static_cast<VarExpr*>(t);
            if (v->declare) return;
            const std::string& n = v->name;
            if (n == "$_") return; // topics rebind per closure; keep the old error path
            if (n.size() < 2 || !(n[0] == '$' || n[0] == '@' || n[0] == '%')) return;
            if (!(nameLetterAt(n, 1) || n[1] == '_')) return;
            if (!local.count(n) && !topVars_.count(n)) out.insert(n);
        };
        std::function<void(Stmt*)> ws;
        std::function<void(Expr*)> we = [&](Expr* e) {
            if (!e) return;
            switch (e->kind) {
                case NK::VarExpr: {
                    auto* v = static_cast<VarExpr*>(e);
                    if (v->declare) { local.insert(v->name); break; }
                    // A closure that only READS an enclosing local still needs it
                    // to be a shared cell when the closure is installed ABOVE the
                    // declaration (a lexical sub is installed at block entry): a
                    // by-value capture would freeze the slot as it was — undefined.
                    if (inClosure && !local.count(v->name) && !topVars_.count(v->name) &&
                        v->name.size() > 1 && (v->name[0] == '$' || v->name[0] == '@' || v->name[0] == '%'))
                        captures.reads.insert(v->name);
                    break; }
                case NK::Assign: { auto* a = static_cast<Assign*>(e);
                    if (a->op.size() && a->op.back() == '=' && a->op != "==" && a->op != "!=" && a->op != ">=" && a->op != "<=") record(a->target.get());
                    // A closure in the initializer observes this slot after it is assigned.
                    if (!inClosure && declNamesItself(a, nullptr))
                        captures.outerWrites.insert(static_cast<VarExpr*>(a->target.get())->name);
                    we(a->target.get()); we(a->value.get()); break; }
                case NK::Unary: { auto* u = static_cast<Unary*>(e);
                    if (u->op == "++" || u->op == "--") record(u->operand.get());
                    if ((u->op == "do" || u->op == "try") && u->operand && u->operand->kind == NK::BlockExpr) {
                        for (auto& statement : static_cast<BlockExpr*>(u->operand.get())->body) ws(statement.get());
                    } else {
                        we(u->operand.get());
                    }
                    break; }
                case NK::Binary: { auto* b = static_cast<Binary*>(e); we(b->lhs.get()); we(b->rhs.get()); break; }
                case NK::Ternary: { auto* t = static_cast<Ternary*>(e); we(t->cond.get()); we(t->then.get()); we(t->els.get()); break; }
                case NK::Call: { auto* c = static_cast<Call*>(e); if (c->callee) we(c->callee.get()); for (auto& x : c->args) we(x.get()); break; }
                case NK::NqpOp: { for (auto& x : static_cast<NqpOp*>(e)->args) we(x.get()); break; }
                case NK::MethodCall: { auto* m = static_cast<MethodCall*>(e);
                    if (m->mutate) record(m->inv.get());
                    we(m->inv.get()); for (auto& x : m->args) we(x.get()); break; }
                case NK::ListExpr: for (auto& x : static_cast<ListExpr*>(e)->items) we(x.get()); break;
                case NK::ArrayLit: for (auto& x : static_cast<ArrayLit*>(e)->items) we(x.get()); break;
                // `"$i:$t"` mentions two variables: a closure captures them as
                // surely as `$i ~ ":" ~ $t` would
                case NK::InterpStr: for (auto& x : static_cast<InterpStr*>(e)->parts) we(x.get()); break;
                case NK::Index: { auto* ix = static_cast<Index*>(e); we(ix->base.get()); if (ix->index) we(ix->index.get()); break; }
                case NK::Pair: { auto* p = static_cast<PairExpr*>(e); if (p->value) we(p->value.get()); break; }
                case NK::Range: { auto* r = static_cast<RangeExpr*>(e); we(r->from.get()); we(r->to.get()); break; }
                case NK::BlockExpr: { // a nested closure: ONLY its own params/placeholders
                    // (and its own `my`s, inserted during the recursive walk) are local
                    // to it — everything else it assigns is a mutated capture.
                    auto* be = static_cast<BlockExpr*>(e);
                    std::set<std::string> inner;
                    for (auto& p : be->params) if (!p.name.empty()) inner.insert(p.name);
                    for (auto& ph : computePlaceholders(be->body)) insertCodegenName(inner, ph);
                    collectMutatedCaptures(be->body, inner, /*inClosure=*/true, out);
                    break; }
                default: break;
            }
        };
        ws = [&](Stmt* s) {
            if (!s) return;
            switch (s->kind) {
                case NK::ExprStmt: we(static_cast<ExprStmt*>(s)->e.get()); break;
                case NK::ReturnStmt: { auto* r = static_cast<ReturnStmt*>(s); if (r->value) we(r->value.get()); break; }
                case NK::IfStmt: { auto* f = static_cast<IfStmt*>(s);
                    for (auto& br : f->branches) { we(br.first.get()); for (auto& x : br.second->stmts) ws(x.get()); }
                    if (f->elseBlock) for (auto& x : f->elseBlock->stmts) ws(x.get()); break; }
                case NK::WhileStmt: { auto* w = static_cast<WhileStmt*>(s); we(w->cond.get()); for (auto& x : w->body->stmts) ws(x.get()); break; }
                case NK::ForStmt: { auto* f = static_cast<ForStmt*>(s); we(f->list.get());
                    for (auto& n : f->vars) local.insert(n);
                    for (auto& x : f->body->stmts) ws(x.get()); break; }
                case NK::GivenStmt: { auto* g = static_cast<GivenStmt*>(s); we(g->topic.get()); if (g->body) for (auto& x : g->body->stmts) ws(x.get()); break; }
                case NK::WhenStmt: { auto* w = static_cast<WhenStmt*>(s); if (w->cond) we(w->cond.get()); if (w->body) for (auto& x : w->body->stmts) ws(x.get()); break; }
                case NK::Block: for (auto& x : static_cast<Block*>(s)->stmts) ws(x.get()); break;
                case NK::SubDecl: { // a lexical sub is a closure over the enclosing scope
                    auto* d = static_cast<SubDecl*>(s);
                    if (d->isMethod) break;
                    std::set<std::string> inner; // its own params only — see BlockExpr note
                    for (auto& p : sigOf(d)) if (!p.name.empty()) insertCodegenName(inner, p.name);
                    collectMutatedCaptures(d->body, inner, /*inClosure=*/true, out);
                    break; }
                default: {
                    if (Block* b = loopBodyOf(s)) for (auto& x : b->stmts) ws(x.get());
                    break; }
            }
        };
        for (auto& s : body) ws(s.get());
    }
};

}  // namespace

bool closureAssignsCaptured(const std::vector<StmtPtr>& body, std::set<std::string> locals,
                            const std::set<std::string>& topVars) {
    const CodegenSignatureOf noSignature;
    ClosureScan scan{topVars, noSignature, {}};
    scan.collectClosureLocals(body, locals);
    for (auto& statement : body)
        if (scan.stmtAssignsCaptured(statement.get(), locals)) return true;
    return false;
}

ClosureCaptures analyzeClosureCaptures(const std::vector<StmtPtr>& body,
                                       const std::set<std::string>& locals,
                                       const std::set<std::string>& topVars,
                                       const CodegenSignatureOf& signatureOf) {
    ClosureScan scan{topVars, signatureOf, {}};
    scan.collectMutatedCaptures(body, locals, false, scan.captures.mutated);
    return std::move(scan.captures);
}

}  // namespace rakupp
