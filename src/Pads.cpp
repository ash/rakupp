// Pads.cpp — the pad pass (PADS-PLAN.md): the slot layout of one owner body
// and the references annotated with it (resolvePads), which of those slots
// another thread may reach (ShareSweep, PARALLEL-SCALING-PLAN P1), and the
// run-time escapes of a slot.
#include "InterpreterParts.h"
#include "BindPlan.h"

namespace rakupp {

// ---- PARALLEL-SCALING-PLAN P1: which slots another thread may reach ----
//
// Run by resolvePads after the annotation walk, over the WHOLE owner body:
// every child of every node, closure bodies, signatures, class bodies and
// regex text included. A slot is marked shared when
//   - a reference to its name was NOT annotated by this walk: it is looked up
//     by name at run time, which is how closures, deferred operands, nested
//     subs and methods reach an outer frame, from whatever thread runs them;
//   - an annotated reference sits where the runtime keeps the expression and
//     evaluates it later in the creating scope: a statement with a curried `*`
//     (WhateverCode), the left side of `xx` (a thunk, lazy for `*` and Inf), a
//     sequence operator, `take-rw`/`lazy`/`.BIND-POS` arguments, a phaser (END
//     and the supply phasers run elsewhere), or a `hyper for`/`race for` body,
//     whose iterations run on workers in the spawner's scope;
//   - the owner reaches names at run time: EVAL, a computed symbolic name or
//     method name, a pseudo-stash. Then every slot of the owner is shared.
// `CALLER::`, `CALLERS::`, `DYNAMIC::`, `CLIENT::`, `callframe` and `&EVAL` as
// a value reach frames that are not lexically around them, so any of them
// turns private slots off for the whole program (Interpreter::privateSlotsOff).
// A mention marks the owner's layout and the inline blocks around it, by name:
// a closure inside one block cannot name a sibling block's `my`. Shadowing is
// ignored, which only ever marks more, but for a routine's own parameters:
// they are bound before its body starts and cover all of it, so `sub f(@b)`
// in a file with an `@b` of its own says nothing about that one.
namespace {
bool shareSlottable(const std::string& n) {   // resolvePads' `slottable`
    return n.size() > 1 && (n[0] == '$' || n[0] == '@' || n[0] == '%') &&
           (nameLetterAt(n, 1) || (n[1] == '_' && n.size() > 2));
}
bool shareIsDynScopePkg(const std::string& p) {
    return p == "CALLER" || p == "CALLERS" || p == "DYNAMIC" || p == "CLIENT";
}
// `CALLER::OUTER::…`, `MY::CALLER` — any component a dynamic-scope pseudo-package
bool shareChainHasDynScope(const std::string& chain) {
    size_t b = 0;
    for (;;) {
        size_t c = chain.find("::", b);
        if (shareIsDynScopePkg(chain.substr(b, c == std::string::npos ? std::string::npos : c - b))) return true;
        if (c == std::string::npos) return false;
        b = c + 2;
    }
}
struct ShareSweep {
    std::vector<PadLayout*> layouts;        // this walk's: the owner's, and each inline block's
    std::unordered_set<const void*> own;    // …by address, to tell our annotations from a nested owner's
    std::vector<const void*> open;          // inline block layouts the sweep is inside, outermost first
    const PadLayout* ownerL = nullptr;      // the owner's own (null: none, or a unit with no pads)
    // a layout a name at this point can resolve to: the owner's, or a block around it
    bool around(const PadLayout* L) const {
        return L == ownerL || std::find(open.begin(), open.end(), (const void*)L) != open.end();
    }
    bool off = false; std::string offWhy; int offLine = 0;
    std::string ctx;                        // the deferred construct a mention sits in, for the trace
    bool force = false;                     // annotated references count too
    size_t exemptFrom = SIZE_MAX;           // …except against layouts opened at this depth or deeper
    const char* forceWhy = "";
    int line = 0;

    std::vector<std::string> bound;         // the parameters of the routines whose bodies the sweep is in
    std::unordered_set<std::string>* collect = nullptr;   // every name marked, for a unit with no pads
    // Ledger O29 (preinstallOurCells): every `our` declaration the walk passes,
    // with the package prefix the code around it runs under, as the run will
    // compute it (null: not asked). Inside a type whose name only the run
    // knows — anonymous, indirect, a role's generic body — nothing is taken.
    std::vector<std::pair<const VarExpr*, std::string>>* ours = nullptr;
    std::string pkg;
    int pkgUnknown = 0;
    std::string where() const { return line > 0 ? " (line " + std::to_string(line) + ")" : std::string(); }
    void markName(const std::string& n, const char* what) {
        if (collect) collect->insert(n);
        for (PadLayout* L : layouts) {
            if (!around(L)) continue;
            auto it = L->byName.find(n);
            if (it == L->byName.end() || ((L->sharedMask >> it->second) & 1)) continue;
            L->markShared(it->second, std::string(what) + (ctx.empty() ? std::string() : " " + ctx) + where());
        }
    }
    void markExact(int ps, const void* po, const char* what) {
        for (PadLayout* L : layouts)
            if ((const void*)L == po && ps >= 0 && ps < (int)L->names.size()) {
                L->markShared(ps, std::string(what) + where());
                return;
            }
    }
    bool sawAll = false;                    // a run-time name reach, whether or not we own slots
    // a run-time name reach (EVAL, a computed name, a stash): what it can name
    // from here, the owner's slots and the blocks' around it
    void markAll(const char* what) {
        sawAll = true;
        for (PadLayout* L : layouts)
            if (around(L))
                for (size_t i = 0; i < L->names.size(); i++)
                    if (!((L->sharedMask >> i) & 1)) L->markShared((int)i, std::string(what) + where());
    }
    // …and a node the sweep does not know: everything
    void markEverything(const char* what) {
        sawAll = true;
        for (PadLayout* L : layouts)
            for (size_t i = 0; i < L->names.size(); i++)
                if (!((L->sharedMask >> i) & 1)) L->markShared((int)i, std::string(what) + where());
    }
    void programOff(const char* what) {
        if (!off) { off = true; offWhy = what; offLine = line; }
        markEverything(what);
    }
    // a forced stretch of the walk, restored on scope exit. Nested, a layout
    // is exempt only when every enclosing stretch exempts it: a curried `*`
    // inside a hyper body can leave the iteration, so it exempts nothing.
    struct Force {
        ShareSweep& S; bool f; size_t ex; const char* w;
        Force(ShareSweep& s, const char* why, size_t exempt) : S(s), f(s.force), ex(s.exemptFrom), w(s.forceWhy) {
            S.exemptFrom = S.force ? std::max(S.exemptFrom, exempt) : exempt;
            S.force = true;
            S.forceWhy = why;
        }
        ~Force() { S.force = f; S.exemptFrom = ex; S.forceWhy = w; }
    };
    struct Ctx {
        ShareSweep& S; std::string saved;
        Ctx(ShareSweep& s, std::string c) : S(s), saved(std::move(s.ctx)) { S.ctx = std::move(c); }
        ~Ctx() { S.ctx = std::move(saved); }
    };

    void mention(const VarExpr* v) {
        const std::string& n = v->name;
        if (!shareSlottable(n)) return;
        int ps = v->padSlot;
        const void* po = v->padOwner;
        if (ps < 0 || !own.count(po)) {
            if (!v->viaPseudoPkg && !v->pkgSymbol && std::find(bound.begin(), bound.end(), n) != bound.end()) {
                if (collect) collect->insert(n);
                return;
            }
            markName(n, "mentioned by");
            return;
        }
        if (!force) return;
        // inside a `hyper for` body, a layout opened there is one frame per
        // iteration, on the worker that runs it: private to that iteration
        auto it = std::find(open.begin(), open.end(), po);
        if (it != open.end() && (size_t)(it - open.begin()) >= exemptFrom) return;
        markExact(ps, po, forceWhy);
    }
    // the text of a regex, a substitution or a grammar rule: its code blocks
    // and interpolations are compiled when it runs, so every sigilled word in
    // it is a mention, and the dynamic-name words mark everything
    void text(const std::string& t) {
        static const char* const kAll[] = {"EVAL", "::(", "MY::", "OUTER", "LEXICAL", "UNIT::", "SETTING",
                                           "callframe", "CALLER", "DYNAMIC", "CLIENT::"};
        for (const char* k : kAll)
            if (t.find(k) != std::string::npos) {
                if (!std::strcmp(k, "CALLER") || !std::strcmp(k, "DYNAMIC") || !std::strcmp(k, "callframe") ||
                    !std::strcmp(k, "CLIENT::"))
                    programOff("a regex reaches a caller's frame");
                else markAll("a regex reaches names at run time");
                return;
            }
        for (size_t i = 0; i + 1 < t.size(); i++) {
            char c = t[i];
            if (c != '$' && c != '@' && c != '%') continue;
            size_t j = i + 1;
            auto identCh = [](unsigned char ch) { return ascii::isalnum(ch) || ch == '_' || ch == '-' || ch == '\'' || ch >= 0x80; };
            if (j >= t.size() || !(ascii::isalpha((unsigned char)t[j]) || t[j] == '_' || (unsigned char)t[j] >= 0x80)) continue;
            while (j < t.size() && identCh((unsigned char)t[j])) j++;
            markName(std::string(1, c) + t.substr(i + 1, j - i - 1), "mentioned by a regex");
        }
    }
    static bool hasWhatever(const Expr* e) {
        if (!e) return false;
        switch (e->kind) {
            case NK::Whatever: return true;
            case NK::BlockExpr: return false;   // its own statements, swept on their own
            case NK::VarExpr: return false;
            case NK::Assign: { auto* a = static_cast<const Assign*>(e); return hasWhatever(a->target.get()) || hasWhatever(a->value.get()); }
            case NK::Binary: { auto* b = static_cast<const Binary*>(e); return hasWhatever(b->lhs.get()) || hasWhatever(b->rhs.get()); }
            case NK::Unary: return hasWhatever(static_cast<const Unary*>(e)->operand.get());
            case NK::ChainExpr: for (auto& o : static_cast<const ChainExpr*>(e)->operands) if (hasWhatever(o.get())) return true; return false;
            case NK::Call: { auto* c = static_cast<const Call*>(e); if (hasWhatever(c->callee.get())) return true;
                for (auto& x : c->args) if (hasWhatever(x.get())) return true; return false; }
            case NK::MethodCall: { auto* m = static_cast<const MethodCall*>(e); if (hasWhatever(m->inv.get()) || hasWhatever(m->methodExpr.get())) return true;
                for (auto& x : m->args) if (hasWhatever(x.get())) return true; return false; }
            case NK::Index: { auto* i = static_cast<const Index*>(e); return hasWhatever(i->base.get()) || hasWhatever(i->index.get()); }
            case NK::Ternary: { auto* t = static_cast<const Ternary*>(e); return hasWhatever(t->cond.get()) || hasWhatever(t->then.get()) || hasWhatever(t->els.get()); }
            case NK::ListExpr: for (auto& x : static_cast<const ListExpr*>(e)->items) if (hasWhatever(x.get())) return true; return false;
            case NK::ArrayLit: for (auto& x : static_cast<const ArrayLit*>(e)->items) if (hasWhatever(x.get())) return true; return false;
            case NK::HashLit: for (auto& x : static_cast<const HashLit*>(e)->items) if (hasWhatever(x.get())) return true; return false;
            case NK::InterpStr: for (auto& x : static_cast<const InterpStr*>(e)->parts) if (hasWhatever(x.get())) return true; return false;
            case NK::NqpOp: for (auto& x : static_cast<const NqpOp*>(e)->args) if (hasWhatever(x.get())) return true; return false;
            case NK::Range: { auto* r = static_cast<const RangeExpr*>(e); return hasWhatever(r->from.get()) || hasWhatever(r->to.get()); }
            case NK::Pair: { auto* p = static_cast<const PairExpr*>(e); return hasWhatever(p->keyExpr.get()) || hasWhatever(p->value.get()); }
            default: return false;
        }
    }
    // a statement-level expression: one with a curried `*` keeps itself
    void root(const Expr* e) {
        if (!e) return;
        if (hasWhatever(e)) { Force f(*this, "a curried * expression uses it", SIZE_MAX); expr(e); }
        else expr(e);
    }
    void each(const std::vector<ExprPtr>& v) { for (auto& x : v) expr(x.get()); }
    void forced(const Expr* e, const char* why) { Force f(*this, why, SIZE_MAX); expr(e); }
    void params(const std::vector<Param>& ps) {
        for (auto& p : ps) {
            expr(p.whereExpr.get()); expr(p.litVal.get()); expr(p.defaultVal.get());
            for (auto& d : p.shapeDimExprs) expr(d.get());
            for (auto& t : p.userTraits) expr(t.second.get());
            if (p.subSig) params(*p.subSig);
            if (p.codeSig) params(*p.codeSig);
        }
    }
    void expr(const Expr* e) {
        if (!e) return;
        int savedLine = line;
        if (e->line > 0) line = e->line;
        switch (e->kind) {
            case NK::IntLit: case NK::NumLit: case NK::BoolLit: case NK::Whatever: case NK::SelfTerm: break;
            case NK::StrLit: {
                const std::string& v = static_cast<const StrLit*>(e)->v;
                if (v == "EVAL" || v == "EVALFILE") programOff("EVAL named by a string");
                break;
            }
            case NK::AllomorphLit: expr(static_cast<const AllomorphLit*>(e)->num.get()); break;
            case NK::VarExpr: {
                auto* v = static_cast<const VarExpr*>(e);
                if (v->viaPseudoPkg && shareIsDynScopePkg(v->d().pseudoPkg)) programOff("a dynamic-scope pseudo-package");
                if (!v->declare && v->name.size() > 1 && v->name[0] == '&' &&
                    (v->name.find("EVAL") != std::string::npos || v->name.find("callframe") != std::string::npos))
                    programOff("&EVAL or &callframe as a value");
                if (!v->declare) mention(v);
                else if (ours && !pkgUnknown && v->d().declScope == "our") ours->emplace_back(v, pkg);
                expr(v->d().declDefault.get()); expr(v->d().declShape.get()); expr(v->d().declTypeExpr.get());
                expr(v->d().declWhereExpr);
                break;
            }
            case NK::Assign: { auto* a = static_cast<const Assign*>(e); expr(a->target.get()); expr(a->value.get()); break; }
            case NK::Binary: {
                auto* b = static_cast<const Binary*>(e);
                const std::string& op = b->op;
                if (op == "xx") { forced(b->lhs.get(), "the thunk of an xx uses it"); expr(b->rhs.get()); }
                else if (op == "..." || op == "...^" || op == "^..." || op == "^...^") {
                    forced(b->lhs.get(), "a sequence operator uses it"); forced(b->rhs.get(), "a sequence operator uses it");
                }
                else { expr(b->lhs.get()); expr(b->rhs.get()); }
                break;
            }
            case NK::Unary: expr(static_cast<const Unary*>(e)->operand.get()); break;
            case NK::ChainExpr: each(static_cast<const ChainExpr*>(e)->operands); break;
            case NK::Call: {
                auto* c = static_cast<const Call*>(e);
                const std::string& n = c->name;
                if (n == "callframe" || n == "__client-lookup") programOff("callframe or CLIENT::");
                else if (n == "__pseudo-stash") {
                    const Expr* a0 = c->args.empty() ? nullptr : c->args[0].get();
                    if (!a0 || a0->kind != NK::StrLit || shareChainHasDynScope(static_cast<const StrLit*>(a0)->v))
                        programOff("a dynamic-scope pseudo-stash");
                    else markAll("a pseudo-stash hands out the scope");
                }
                else if (n == "__sym-lookup") {
                    // `OUTER::<$x>`: a name lookup, by the literal it carries
                    const Expr* a0 = c->args.empty() ? nullptr : c->args[0].get();
                    if (a0 && a0->kind == NK::StrLit) markName(static_cast<const StrLit*>(a0)->v, "looked up by name");
                    else markAll("a computed name lookup");
                    if (c->args.size() > 2 && c->args[2]->kind == NK::StrLit &&
                        shareChainHasDynScope(static_cast<const StrLit*>(c->args[2].get())->v))
                        programOff("a dynamic-scope pseudo-package");
                }
                else if (n == "__stash__") markAll("the scope's names are read at run time");
                else if (nameEvalsCode(n) || (n.compare(0, 6, "CORE::") == 0 && nameEvalsCode(n.substr(6))))
                    markAll("EVAL reaches names at run time");
                expr(c->callee.get());
                if (n == "take-rw" || n == "lazy") { for (auto& x : c->args) forced(x.get(), "a take-rw or lazy argument"); }
                else each(c->args);
                break;
            }
            case NK::MethodCall: {
                auto* m = static_cast<const MethodCall*>(e);
                if (nameEvalsCode(m->method)) markAll("EVAL reaches names at run time");
                if (m->methodExpr) markAll("a method named at run time");
                expr(m->inv.get()); expr(m->methodExpr.get());
                if (m->method == "BIND-POS" || m->method == "BIND-KEY") { for (auto& x : m->args) forced(x.get(), "bound into a container"); }
                else each(m->args);
                break;
            }
            case NK::Index: { auto* i = static_cast<const Index*>(e); expr(i->base.get()); expr(i->index.get()); break; }
            case NK::Ternary: { auto* t = static_cast<const Ternary*>(e); expr(t->cond.get()); expr(t->then.get()); expr(t->els.get()); break; }
            case NK::ListExpr: each(static_cast<const ListExpr*>(e)->items); break;
            case NK::ArrayLit: each(static_cast<const ArrayLit*>(e)->items); break;
            case NK::HashLit: each(static_cast<const HashLit*>(e)->items); break;
            case NK::InterpStr: each(static_cast<const InterpStr*>(e)->parts); break;
            case NK::NqpOp: each(static_cast<const NqpOp*>(e)->args); break;
            case NK::Range: { auto* r = static_cast<const RangeExpr*>(e); expr(r->from.get()); expr(r->to.get()); break; }
            case NK::Pair: {
                auto* p = static_cast<const PairExpr*>(e);
                expr(p->keyExpr.get());
                // `k => my $x`: the Pair hands out the new slot itself
                if (p->value && p->value->kind == NK::VarExpr && static_cast<const VarExpr*>(p->value.get())->declare)
                    markName(static_cast<const VarExpr*>(p->value.get())->name, "bound into a Pair");
                expr(p->value.get());
                break;
            }
            case NK::BlockExpr: {
                auto* be = static_cast<const BlockExpr*>(e);
                Ctx c(*this, be->isSub ? "an anonymous sub" : "a block");
                params(be->params);
                for (auto& t : be->userTraits) expr(t.arg.get());
                stmts(be->body);
                break;
            }
            case NK::RegexLit: text(static_cast<const RegexLit*>(e)->pattern); break;
            case NK::SubstLit: { auto* sl = static_cast<const SubstLit*>(e); text(sl->pattern); text(sl->repl); break; }
            case NK::SymbolicRef: {
                auto* sr = static_cast<const SymbolicRef*>(e);
                if (shareIsDynScopePkg(sr->pkg)) programOff("a caller's variable by name");
                else if (sr->nameExpr && sr->nameExpr->kind == NK::StrLit && sr->segs.empty())
                    markName(sr->sigil + static_cast<const StrLit*>(sr->nameExpr.get())->v, "looked up by name");
                else markAll("a symbol named at run time");
                expr(sr->nameExpr.get()); each(sr->segs);
                break;
            }
            case NK::NameTerm: {
                const std::string& n = static_cast<const NameTerm*>(e)->name;
                if (n == "callframe" || n == "&callframe") programOff("callframe");
                else if (nameEvalsCode(n)) markAll("EVAL reaches names at run time");
                break;
            }
            default: markEverything("an expression the sweep does not know"); break;
        }
        line = savedLine;
    }
    void block(const Block* b) {
        if (!b) return;
        bool opened = b->padLayout && own.count((const void*)b->padLayout.get());
        if (opened) open.push_back((const void*)b->padLayout.get());
        if (!b->phaser.empty() && !b->isCatch) {
            Force f(*this, "a phaser uses it", SIZE_MAX);
            stmts(b->stmts);
        }
        else stmts(b->stmts);
        if (opened) open.pop_back();
    }
    void stmts(const std::vector<StmtPtr>& ss) { for (auto& s : ss) stmt(s.get()); }
    void stmt(const Stmt* s) {
        if (!s) return;
        int savedLine = line;
        if (s->line > 0) line = s->line;
        switch (s->kind) {
            case NK::ExprStmt: root(static_cast<const ExprStmt*>(s)->e.get()); break;
            case NK::VarDecl: root(static_cast<const VarDecl*>(s)->init.get()); break;
            case NK::ReturnStmt: root(static_cast<const ReturnStmt*>(s)->value.get()); break;
            case NK::Block: block(static_cast<const Block*>(s)); break;
            case NK::IfStmt: {
                auto* is = static_cast<const IfStmt*>(s);
                for (auto& br : is->branches) { root(br.first.get()); block(br.second.get()); }
                for (auto& bp : is->branchParams) params(bp);
                params(is->elseParams);
                block(is->elseBlock.get());
                break;
            }
            case NK::WhileStmt: { auto* w = static_cast<const WhileStmt*>(s); root(w->cond.get()); params(w->params); block(w->body.get()); break; }
            case NK::ForStmt: {
                auto* f = static_cast<const ForStmt*>(s);
                root(f->list.get());
                if (f->hyper) {
                    // the body's own pad (and any inside it) is per iteration
                    Force fo(*this, "a hyper/race for body uses it", open.size());
                    params(f->params);
                    block(f->body.get());
                }
                else { params(f->params); block(f->body.get()); }
                break;
            }
            case NK::LoopStmt: {
                auto* l = static_cast<const LoopStmt*>(s);
                root(l->init.get()); root(l->cond.get()); root(l->incr.get()); block(l->body.get());
                break;
            }
            case NK::GivenStmt: {
                auto* g = static_cast<const GivenStmt*>(s);
                root(g->topic.get()); params(g->params); params(g->elseParams);
                block(g->body.get()); block(g->elseBody.get());
                break;
            }
            case NK::WhenStmt: { auto* w = static_cast<const WhenStmt*>(s); root(w->cond.get()); block(w->body.get()); break; }
            case NK::RepeatStmt: { auto* r = static_cast<const RepeatStmt*>(s); block(r->body.get()); root(r->cond.get()); break; }
            case NK::SubDecl: sub(static_cast<const SubDecl*>(s)); break;
            case NK::ClassDecl: {
                auto* cd = static_cast<const ClassDecl*>(s);
                Ctx c(*this, "class " + cd->name);
                // (the prefix its body runs under: execDeclStmt's, for a package
                // `pkgPrefix += name::`, for a class its qualified name. A
                // body-less `unit package` keeps the prefix for what follows.)
                const std::string savedPkg = pkg;
                const int savedUnknown = pkgUnknown;
                const bool unitPkg = cd->isPackage && cd->body.empty() && !cd->bracedBody;
                if (ours) {
                    if (cd->name.empty() || cd->nameExpr || cd->isAnonDecl || cd->isRole) pkgUnknown++;
                    else if (cd->isPackage) pkg += cd->name + "::";
                    else pkg = (!pkg.empty() && cd->name.rfind(pkg, 0) != 0 ? pkg + cd->name : cd->name) + "::";
                }
                struct PkgRestore {
                    ShareSweep& S; const std::string& p; int u; bool keep;
                    ~PkgRestore() { if (!keep) S.pkg = p; S.pkgUnknown = u; }
                } pkgRestore{*this, savedPkg, savedUnknown, unitPkg};
                expr(cd->nameExpr.get()); expr(cd->verExpr.get()); expr(cd->authExpr.get()); expr(cd->apiExpr.get());
                params(cd->roleParams);
                for (auto& ra : cd->roleArgs) each(ra.second);
                for (auto& t : cd->userTraits) expr(t.second.get());
                for (auto& a : cd->attrs) {
                    expr(a.whereExpr.get()); expr(a.def.get()); expr(a.defaultTrait.get()); expr(a.shape.get());
                    for (auto& t : a.userTraits) expr(t.second.get());
                }
                for (auto& m : cd->methods) sub(m.get());
                for (auto& r : cd->rules) text(r.pattern);
                stmts(cd->body);
                break;
            }
            case NK::EnumDecl: root(static_cast<const EnumDecl*>(s)->values.get()); break;
            case NK::SubsetDecl: { Ctx c(*this, "a subset's where"); expr(static_cast<const SubsetDecl*>(s)->where.get()); break; }
            case NK::UseStmt: {
                auto* u = static_cast<const UseStmt*>(s);
                expr(u->ifCond.get()); expr(u->fileExpr.get()); expr(u->argExpr.get());
                break;
            }
            case NK::NamedRegexDecl: text(static_cast<const NamedRegexDecl*>(s)->pattern); break;
            case NK::LastStmt: case NK::NextStmt: case NK::RedoStmt: case NK::EmptyStmt: break;
            default: markEverything("a statement the sweep does not know"); break;
        }
        line = savedLine;
    }
    void sub(const SubDecl* sd) {
        Ctx c(*this, (sd->isMethod ? "method " : "sub ") + (sd->name.empty() ? std::string("<anon>") : sd->name));
        expr(sd->nameExpr.get());
        params(sd->params);
        for (auto& alt : sd->altParams) params(alt);
        for (auto& t : sd->traits) expr(t.arg.get());
        expr(sd->retLiteral.get()); expr(sd->deprecatedWith.get());
        each(sd->immediateArgs);
        expr(sd->nativeLibExpr.get()); expr(sd->nativeSymExpr.get());
        const size_t outerBound = bound.size();
        if (sd->altParams.empty())   // (with several signatures the body runs under any of them)
            for (auto& p : sd->params) if (p.name.size() > 1) bound.push_back(p.name);
        stmts(sd->body);
        bound.resize(outerBound);
    }
};
bool slotTraceOn() {
    static const bool on = [] { const char* e = std::getenv("RAKUPP_SLOT_TRACE"); return e && *e && *e != '0'; }();
    return on;
}
} // namespace

// …and for a unit no pad walk sees whole: an EVAL's or a module's own
// statements, scanned on the thread about to run them, before any of them
// runs. A dynamic-scope reach turns private slots off. An EVAL runs in the
// scope it was called from and reaches names in it by name, so every frame on
// that chain escapes (each enclosing owner's own sweep already marked it, for
// a direct EVAL; this covers `.EVAL` and EVALFILE). A module's unit scope
// chains to the mainline's frame, so a mainline slot named anywhere in the
// module — or every one of them, after a run-time name reach — escapes.
void Interpreter::unitSharingScan(const std::vector<StmtPtr>& stmts, bool module) {
    if (!parallelMode_ || privateSlots_ != 1 || privateSlotsOff_.load(std::memory_order_relaxed)) return;
    ShareSweep sw;
    std::unordered_set<std::string> named;
    if (module) sw.collect = &named;   // every name the module mentions
    sw.stmts(stmts);
    if (sw.off) { privateSlotsOff(sw.offWhy.c_str(), sw.offLine); return; }
    if (!module) { escapeChain(tctx().cur.get()); return; }
    // A `use` can run while the main program is still being parsed, before
    // its layout exists: kept, and applied when the layout is made too.
    {
        std::lock_guard<std::mutex> lk(padMu_);
        moduleNamed_.insert(named.begin(), named.end());
        if (sw.sawAll) moduleNamedAll_ = true;
    }
    applyModuleEscapes();
}

// Every `our` a unit declares gets its package's cell under the published
// name BEFORE any of the unit runs, as Rakudo installs the stash entry at
// compile time (ledger O29). The first run of a nested `our` on a worker
// thread otherwise INSERTED into GLOBAL's name map while the other workers
// read it, and a top-level one, predeclared as a plain slot, could not be
// promoted while workers were live (varCell), so each worker fell back to
// publishing a view and they raced on the map: `await (^8).map: { start {
// for ^200 { our $x //= 0 } } }` crashed about half the time, and always
// before 432a3398. Now a worker's `our` only reads GLOBAL. The FIRST
// declaration of a name in the unit decides, as the first one makes the
// container in Rakudo: where it is one whose starting value only its own run
// can make (`is default`, a container trait, a shape, a parameterized type, a
// coercion), the name is left to that run — `for ^2 { our $d is default(5);
// $d++ }; say our $d` is 7 — and so is a name some other view answers for.
void Interpreter::preinstallOurCells(const Program& prog) {
    if (!global_ || !prog.mayHaveOur) return;   // (most units declare none: no walk)
    ShareSweep sw;
    std::vector<std::pair<const VarExpr*, std::string>> ours;
    sw.ours = &ours;
    sw.pkg = tctx().pkgPrefix;
    sw.stmts(prog.stmts);
    std::unordered_set<std::string> decided;
    for (auto& [ve, pfx] : ours) {
        if (!ourShareable(ve)) continue;
        const VarDeclInfo& vd = ve->d();
        const std::string pub = ourPublishedName(ve->name, pfx);
        if (pfx.empty()) globalPkgVars_.insert(ve->name);   // GLOBAL's: `$*x` finds it (dynMiss)
        if (!decided.insert(pub).second) continue;
        if (vd.declDefault || !vd.containerIs.empty() || vd.declShape || vd.declTypeExpr || !vd.declCoerce.empty())
            continue;
        if (global_->localRaw(pub)) { (void)varCell(global_.get(), pub); continue; }   // (a plain slot becomes the cell)
        noteSymbolMutation("our-declaration install");
        global_->define(pub, Value::cellHolder(makePayload<Value>(declInitial(ve, ve->name[0]))));
    }
}

void Interpreter::applyModuleEscapes() {
    const PadLayout* L = global_ ? global_->layout : nullptr;
    if (!L) return;
    uint64_t mask = 0;
    {
        std::lock_guard<std::mutex> lk(padMu_);
        if (moduleNamedAll_) mask = ~0ull;
        else
            for (auto& n : moduleNamed_) {
                auto it = L->byName.find(n);
                if (it != L->byName.end()) mask |= (uint64_t)1 << it->second;
            }
    }
    uint64_t before = global_->padEscaped.fetch_or(mask, std::memory_order_relaxed);
    if (slotTraceOn())
        for (size_t i = 0; i < L->names.size(); i++)
            if (((mask & ~before) >> i) & 1)
                std::fprintf(stderr, "slot: <mainline> %s escaped — %s\n", L->names[i].c_str(),
                             moduleNamedAll_ ? "a module reaches names at run time" : "named in a module");
}

void Interpreter::escapeRefs(const Expr* e, Env* cur) {
    if (!e || !cur) return;
    switch (e->kind) {
        case NK::VarExpr: {
            auto* v = static_cast<const VarExpr*>(e);
            if (v->viaPseudoPkg || v->pkgSymbol) { escapeChain(cur); return; }
            if (int ps = v->padSlot; ps >= 0) {
                for (Env* pf = cur; pf; pf = pf->parent.get()) {
                    if (!pf->layout) continue;
                    if ((const void*)pf->layout == (const void*)v->padOwner) {
                        pf->padEscaped.fetch_or((uint64_t)1 << ps, std::memory_order_relaxed);
                        return;
                    }
                    if (!pf->layout->inlineBlock) break;
                }
            }
            Env* owner = nullptr;
            if (cur->findRaw(v->name, &owner) && owner) escapeName(owner, v->name);
            return;
        }
        case NK::Index: {
            auto* ix = static_cast<const Index*>(e);
            escapeRefs(ix->base.get(), cur);
            escapeRefs(ix->index.get(), cur);
            return;
        }
        case NK::IntLit: case NK::StrLit: case NK::NumLit: case NK::BoolLit: return;
        default: escapeChain(cur); return;   // anything else: every frame it could reach
    }
}

void Interpreter::escapeChain(Env* e) {
    for (; e; e = e->parent.get())
        if (e->layout && e->padEscaped.load(std::memory_order_relaxed) != ~0ull)
            e->padEscaped.store(~0ull, std::memory_order_relaxed);
}

void Interpreter::privateSlotsOff(const char* why, int line) {
    if (privateSlotsOff_.exchange(true)) return;
    if (slotTraceOn())
        std::fprintf(stderr, "slot: private slots off for the whole program: %s%s\n", why,
                     line > 0 ? (" (line " + std::to_string(line) + ")").c_str() : "");
}

// Pads (PADS-PLAN.md). Build the slot layout for one owner body — params plus
// top-level plain `my` statements — and one for each inline statement block in
// it that declares plain `my`s of its own (Block::padLayout), and annotate the
// owner's DOMINATED variable references with (slot, layout address). Everything here is
// conservative by construction: a reference this pass cannot prove safe is
// simply not annotated and keeps today's map lookup; a construct it does not
// recognise is not descended into. The one rule that is load-bearing for
// correctness rather than speed: never descend into anything whose execution
// can be DEFERRED (closure bodies, gather/start/lazy operands) — a deferred
// body can run inside a DIFFERENT activation of this same owner (a recursion
// sibling), where the frame-identity compare would pass and the slot indexes
// the wrong call's variable. Inline statement blocks cannot cross an
// activation boundary, so they are safe to enter.
std::shared_ptr<const PadLayout> Interpreter::resolvePads(const std::vector<StmtPtr>& stmts,
                                                          const std::vector<Param>* params,
                                                          bool withSelf, const char* who,
                                                          const std::vector<std::string>* placeholders,
                                                          bool topicSlot) {
    std::lock_guard<std::mutex> lk(padMu_);
    auto hit = padLayouts_.find(&stmts);
    if (hit != padLayouts_.end()) return hit->second;
    auto& cacheSlot = padLayouts_[&stmts]; // null until proven useful

    // (`$_`, `@_` and `%_` themselves are NOT, as a declaration or a
    // parameter: the topic is rebound implicitly by `for`, `given`, `with`,
    // `andthen` and the statement modifiers, so a slotted `$_` parameter
    // answered for the loop's topic inside `for 16, 8 ... 0 { … $_ … }`. A
    // bare block's own `$_` has a slot of its own kind: `topicSlot`, below.
    // `$_x` is an ordinary name.)
    auto slottable = [](const std::string& n) {
        return n.size() > 1 && (n[0] == '$' || n[0] == '@' || n[0] == '%') &&
               (nameLetterAt(n, 1) || (n[1] == '_' && n.size() > 2));
    };
    // A declaration this pass may own: a plain lexical `my` with none of the
    // machinery that keys per-scope side tables by name in OTHER structures
    // (shapes, dynamics, coercion types, `is default`, Set/Bag containers).
    auto slottableDecl = [&](const VarExpr* v) {
        return v->declare && v->d().declScope == "my" && slottable(v->name) &&
               !v->d().declDynamic && !v->d().declShape && !v->processScoped &&
               !v->pkgSymbol && !v->viaPseudoPkg && !v->d().declDefault &&
               v->d().containerIs.empty() && v->d().declCoerce.empty() && !v->d().namedBind;
    };
    // The two top-level statement shapes that declare owner-level lexicals:
    // `my $x;` / `my $x = E;` / `my ($a, $b) = E;` (plain `=` only — `:=`
    // binding aliases containers and stays on the map path).
    auto declaredVars = [&](const Stmt* s, std::vector<const VarExpr*>& out) {
        if (s->kind != NK::ExprStmt) return;
        const Expr* e = static_cast<const ExprStmt*>(s)->e.get();
        if (e && e->kind == NK::Assign) {
            auto* a = static_cast<const Assign*>(e);
            if (a->op != "=") return;
            e = a->target.get();
        }
        if (!e) return;
        if (e->kind == NK::VarExpr) {
            auto* v = static_cast<const VarExpr*>(e);
            if (slottableDecl(v)) out.push_back(v);
        }
        else if (e->kind == NK::ListExpr) {
            for (auto& it : static_cast<const ListExpr*>(e)->items)
                if (it && it->kind == NK::VarExpr) {
                    auto* v = static_cast<const VarExpr*>(it.get());
                    if (slottableDecl(v)) out.push_back(v);
                }
        }
    };

    auto layout = std::make_shared<PadLayout>();
    if (params)
        for (auto& p : *params)
            if (slottable(p.name)) {
                // (a TYPED `is copy` parameter is a typed container — Nil resets
                // it to the type and assignment is checked against it — so the
                // simple-assign lane, which knows neither, must not take it)
                const bool typedCopy = p.isCopy && p.sigil == '$' && !p.type.empty() &&
                                       !p.typeCapture && !p.coerce;
                int ps = layout->add(p.name, /*simple=*/!typedCopy);
                p.padSlot = ps;                          // TARG C2: the binder
                p.padOwner = (const void*)layout.get();  // writes slots directly
            }
    // A block's placeholders are its parameters, bound under the BARE name
    // (`$^a` and a later `$a` are one variable): slots after the params, so
    // the binder's define lands in the pad, and a `$^a` read is annotated
    // with the bare name's slot below instead of building that name per read.
    auto bareName = [](const std::string& n) {
        return n.size() > 2 && (n[1] == '^' || n[1] == ':') ? std::string(1, n[0]) + n.substr(2) : n;
    };
    if (placeholders)
        for (auto& pn : *placeholders) {
            std::string bn = bareName(pn);
            if (slottable(bn)) layout->add(bn, /*simple=*/false);
        }
    // A method's `self`: a slot no site is annotated with (reads go through
    // Env::selfSlot), so the per-call define lands in the pad, not the map.
    if (withSelf) layout->add("self");
    // A bare block's `$_`, when its body only reads it (topicReadOnly): bound
    // once a call, by the lean lane straight into the slot (callPlainSub) and
    // by every other binder through Env::define. The slot holds what the
    // FRAME's `$_` is. A read is annotated with it only where nothing between
    // the read and the block binds a topic of its own (`topicOff`, below):
    // such a binder puts its `$_` in a scope inside the frame, or in the
    // frame's name map over the slot, and both are found by name.
    // t/siblings/families/a-bare-block-s-topic-is-the-one-in-force.txt.
    // Shared, always: `m/…/`, `.method` in a `start` block and the like
    // reach the topic with no reference this pass could count.
    const int topicAt = topicSlot ? layout->add(g_topicName) : -1;
    if (topicAt >= 0) layout->markShared(topicAt, "the topic, which is also read by name");
    // The plain `my`s a statement list declares at its own level: the owner's
    // body, or an inline block's.
    auto collectDecls = [&](PadLayout& L, const std::vector<StmtPtr>& ss) {
        for (auto& s : ss) {
            std::vector<const VarExpr*> ds;
            declaredVars(s.get(), ds);
            // (an untyped `my $x where * < 10` checks each store: not simple)
            for (auto* v : ds)
                // (a native's store converts on its own lane; a lowercase name is
                // no native by its case — `class foo_t`, `buf8` — and is checked)
                L.add(v->name, /*simple=*/!v->d().declWhereExpr && (v->d().declType.empty() ||
                    (!nominalDeclType(v->d().declType) && v->d().declType != "atomicint")),
                      /*typedSlot=*/plainTypedDecl(v), v->d().declType);
            if (s->kind == NK::VarDecl) {
                auto* vd = static_cast<const VarDecl*>(s.get());
                if (vd->scope == "my")
                    for (auto& n : vd->names) if (slottable(n)) L.add(n, /*simple=*/true);
            }
        }
    };
    collectDecls(*layout, stmts);
    if (layout->names.size() > 64) {   // cacheSlot stays null
        // no pads here, but the program-wide switch still needs this body's look
        ShareSweep sw;
        if (params) sw.params(*params);
        sw.stmts(stmts);
        if (sw.off) privateSlotsOff(sw.offWhy.c_str(), sw.offLine);
        return nullptr;
    }
    // An owner with no slots of its own still has its inline blocks', so the
    // pass runs; only the owner's frame goes without a layout.
    const bool ownerSlots = !layout->names.empty();

    // An inline statement block that declares plain `my`s gets a pad of its
    // own (Block::padLayout), which execBlock puts on the block's scope: per
    // ENTRY, so a closure made in one loop iteration keeps that iteration's
    // variable, as with the map. A block whose `my`s overflow the mask keeps
    // the map.
    std::vector<std::pair<PadLayout*, int>> blockLayouts;   // (layout, line), for the sharing sweep
    // (`loopNames`: what the loop binds for this body, in its first slots)
    auto blockLayout = [&](Block* b, const std::vector<std::string>* loopNames = nullptr) -> const PadLayout* {
        if (!b) return nullptr;
        auto L = std::make_shared<PadLayout>();
        L->inlineBlock = true;
        if (loopNames)
            for (auto& n : *loopNames) {
                const int at = L->add(n);
                // (`m/…/` and a `.method` in a `start` block reach it with no reference this pass counts)
                if (n == g_topicName) L->markShared(at, "the topic, which is also read by name");
            }
        collectDecls(*L, b->stmts);
        if (L->names.empty() || L->names.size() > 64) return nullptr;
        b->padLayout = L;
        blockLayouts.emplace_back(L.get(), b->line);
        return L.get();
    };

    // ---- annotation: references dominated by their declaration ----
    // `active` maps a name to its slot, and the layout that slot is in, from
    // the declaration point onward; entering an inline block snapshots the
    // modification log so a shadowing inner declaration deactivates the name
    // for that subtree only.
    struct Act { int slot = -1; const PadLayout* L = nullptr; };
    std::unordered_map<std::string, Act> active;
    std::vector<std::pair<std::string, Act>> undo; // (name, previous binding; slot -1 = none)
    auto deactivate = [&](const std::string& n) {
        auto it = active.find(n);
        if (it == active.end()) return;
        undo.emplace_back(n, it->second);
        active.erase(it);
    };
    auto activate = [&](const std::string& n, int slot, const PadLayout* L) {
        auto it = active.find(n);
        undo.emplace_back(n, it == active.end() ? Act{} : it->second);
        active[n] = Act{slot, L};
    };
    auto popTo = [&](size_t mark) {
        while (undo.size() > mark) {
            auto& [n, old] = undo.back();
            if (old.slot < 0) active.erase(n);
            else active[n] = old;
            undo.pop_back();
        }
    };
    if (params)
        for (auto& p : *params) {
            auto it = layout->byName.find(p.name);
            if (it != layout->byName.end()) active[p.name] = Act{it->second, layout.get()};
        }
    if (placeholders)
        for (auto& pn : *placeholders) {
            auto it = layout->byName.find(bareName(pn));
            if (it == layout->byName.end()) continue;
            active[pn] = Act{it->second, layout.get()};
            active[bareName(pn)] = Act{it->second, layout.get()};
        }
    if (topicAt >= 0) active[g_topicName] = Act{topicAt, layout.get()};
    // …and under anything that binds a topic, or may, `$_` is no slot's: a
    // loop or `given` body, the right side of a topicalizing operator, a
    // CATCH, a phaser. A count and not a deactivate(): what turns the topic
    // off is often an expression, and a `my` declared inside one (`if (my $x
    // = f()) == 2 { … }`) must stay declared when the expression ends.
    int topicOff = 0;
    struct TopicOff { int& n; bool on; TopicOff(int& n, bool on = true) : n(n), on(on) { n += on; } ~TopicOff() { n -= on; } };
    // …and a loop whose `$_` has a slot of its own is a binder this pass DOES
    // know: under its body the count starts again from none
    struct TopicOn { int& n; int was; bool on; TopicOn(int& n, bool on) : n(n), was(n), on(on) { if (on) n = 0; } ~TopicOn() { if (on) n = was; } };

    // Unary operators whose operand runs immediately, in this frame. Anything
    // not listed (gather, start, lazy, supply, react, …) is not entered.
    static const std::set<std::string> kNowUnary = {
        "-", "+", "!", "?", "~", "not", "so", "++", "--", "^", "|",
        "ctx$", "ctx@", "ctx%", "ctx%{}", "item", "decont", "?^", "+^", "~^"};

    auto annE = [&](auto&& self, const Expr* e) -> void {
        if (!e) return;
        switch (e->kind) {
            case NK::VarExpr: {
                auto* v = const_cast<VarExpr*>(static_cast<const VarExpr*>(e));
                if (!v->declare && !v->viaPseudoPkg && !v->pkgSymbol && !v->processScoped) {
                    auto it = active.find(v->name);
                    if (it != active.end() && !(topicOff && v->name == g_topicName)) {
                        v->padSlot = it->second.slot;
                        v->padOwner = (const void*)it->second.L;
                    }
                }
                else if (v->declare) {
                    // any inner declaration shadows the owner slot for the rest
                    // of the current scope, whatever its declarator
                    deactivate(v->name);
                }
                if (v->d().declDefault) self(self, v->d().declDefault.get());
                break;
            }
            case NK::Assign: {
                auto* a = static_cast<const Assign*>(e);
                // (`$x andthen= …`, `$x ~~= …`: the operator inside decides)
                TopicOff off(topicOff, a->op != "=" && !(a->op.size() > 1 && a->op.back() == '=' &&
                                                         topicPlainOp(a->op.substr(0, a->op.size() - 1))));
                self(self, a->value.get());
                // `$_ := EXPR` rebinds the `$_` of the block it is written in,
                // which is the slot's owner's only at the owner's own level:
                // the bind and the reads after it in this scope go by name
                // (t/siblings/families/a-bind-to-the-topic-rebinds-the-block-s-own.txt)
                if (a->op == ":=" && a->target && a->target->kind == NK::VarExpr &&
                    static_cast<const VarExpr*>(a->target.get())->name == g_topicName)
                    deactivate(g_topicName);
                self(self, a->target.get());
                break;
            }
            case NK::Binary: {
                auto* b = static_cast<const Binary*>(e);
                TopicOff off(topicOff, !topicPlainOp(b->op));
                self(self, b->lhs.get()); self(self, b->rhs.get());
                break;
            }
            case NK::ChainExpr: {
                auto* c = static_cast<const ChainExpr*>(e);
                bool plain = true;
                for (auto& op : c->ops) plain = plain && topicPlainOp(op);
                TopicOff off(topicOff, !plain);
                for (auto& o : c->operands) self(self, o.get());
                break;
            }
            case NK::Unary: { auto* u = static_cast<const Unary*>(e);
                if (kNowUnary.count(u->op)) self(self, u->operand.get());
                break; }
            case NK::Call: { auto* c = static_cast<const Call*>(e); self(self, c->callee.get()); for (auto& x : c->args) self(self, x.get()); break; }
            case NK::MethodCall: { auto* m = static_cast<const MethodCall*>(e); self(self, m->inv.get()); for (auto& x : m->args) self(self, x.get()); break; }
            case NK::Index: { auto* i = static_cast<const Index*>(e); self(self, i->base.get()); self(self, i->index.get()); break; }
            case NK::Ternary: { auto* t = static_cast<const Ternary*>(e); self(self, t->cond.get()); self(self, t->then.get()); self(self, t->els.get()); break; }
            case NK::ListExpr: for (auto& x : static_cast<const ListExpr*>(e)->items) self(self, x.get()); break;
            case NK::ArrayLit: for (auto& x : static_cast<const ArrayLit*>(e)->items) self(self, x.get()); break;
            case NK::HashLit: for (auto& x : static_cast<const HashLit*>(e)->items) self(self, x.get()); break;
            case NK::InterpStr: for (auto& x : static_cast<const InterpStr*>(e)->parts) self(self, x.get()); break;
            case NK::NqpOp: for (auto& x : static_cast<const NqpOp*>(e)->args) self(self, x.get()); break;
            case NK::Range: { auto* r = static_cast<const RangeExpr*>(e); self(self, r->from.get()); self(self, r->to.get()); break; }
            case NK::Pair: { auto* p = static_cast<const PairExpr*>(e); self(self, p->keyExpr.get()); self(self, p->value.get()); break; }
            default: break; // BlockExpr, RegexLit, SymbolicRef, … — never entered
        }
    };

    // `lvl` is the layout this statement list's own `my`s go into: the owner's
    // at the top, an inline block's own further in, or none (a block with no
    // pad, or one that runs in the scope around it — a statement modifier's
    // body, a CATCH — whose `my`s stay on the map, unannotated). A modifier's
    // are the enclosing scope's, so what they hide stays hidden when the
    // statement ends (leave): `my $n = 9; { my $n = 4 if $y; say $n }` read the
    // outer slot. t/siblings/families/a-modifier-s-my-is-outside.txt.
    auto leave = [&](size_t mark, bool modifier) { if (!modifier) popTo(mark); };
    auto annStmts = [&](auto&& self, const std::vector<StmtPtr>& ss, const PadLayout* lvl) -> void {
        // an inline body that enters a scope of its own, with its own pad
        auto body = [&](Block* b) { self(self, b->stmts, blockLayout(b)); };
        for (auto& sp : ss) {
            Stmt* s = sp.get();
            if (!s) continue;
            switch (s->kind) {
                case NK::ExprStmt: {
                    std::vector<const VarExpr*> ds;
                    if (lvl) declaredVars(s, ds);
                    // RHS first — `my $x = $x + 1` reads the OUTER $x
                    annE(annE, static_cast<const ExprStmt*>(s)->e.get());
                    for (auto* dv : ds) {
                        auto it = lvl->byName.find(dv->name);
                        if (it == lvl->byName.end()) continue;
                        activate(dv->name, it->second, lvl);
                        // the declaration site itself runs slot-direct
                        auto* v = const_cast<VarExpr*>(dv);
                        v->padSlot = it->second;
                        v->padOwner = (const void*)lvl;
                    }
                    break;
                }
                case NK::VarDecl: {
                    auto* vd = static_cast<const VarDecl*>(s);
                    annE(annE, vd->init.get());
                    if (lvl && vd->scope == "my")
                        for (auto& n : vd->names) {
                            auto it = lvl->byName.find(n);
                            if (it != lvl->byName.end()) activate(n, it->second, lvl);
                        }
                    else
                        for (auto& n : vd->names) deactivate(n);
                    break;
                }
                case NK::Block: {
                    auto* b = static_cast<Block*>(s);
                    size_t mark = undo.size();
                    // (the exception is a CATCH's topic, the result a POST's or a KEEP's)
                    TopicOff off(topicOff, b->isCatch || !b->phaser.empty());
                    // a CATCH/CONTROL body runs in the scope that threw
                    if (b->isCatch) self(self, b->stmts, nullptr);
                    else body(b);
                    popTo(mark);
                    break;
                }
                case NK::IfStmt: {
                    auto* is = static_cast<IfStmt*>(s);
                    for (size_t i = 0; i < is->branches.size(); i++) {
                        annE(annE, is->branches[i].first.get());
                        if (!is->branches[i].second) continue;
                        size_t mark = undo.size();
                        deactivate(i == 0 ? is->thenVar
                                          : (i < is->branchVars.size() ? is->branchVars[i] : std::string()));
                        if (i < is->branchParams.size())
                            for (auto& p : is->branchParams[i]) deactivate(p.name);
                        if (is->modifier) self(self, is->branches[i].second->stmts, nullptr);
                        else body(is->branches[i].second.get());
                        leave(mark, is->modifier);
                    }
                    if (is->elseBlock) {
                        size_t mark = undo.size();
                        deactivate(is->elseVar);
                        for (auto& p : is->elseParams) deactivate(p.name);
                        if (is->modifier) self(self, is->elseBlock->stmts, nullptr);
                        else body(is->elseBlock.get());
                        popTo(mark);
                    }
                    break;
                }
                case NK::WhileStmt: {
                    auto* w = static_cast<WhileStmt*>(s);
                    annE(annE, w->cond.get());
                    if (w->body) {
                        size_t mark = undo.size();
                        deactivate(w->var);
                        for (auto& p : w->params) deactivate(p.name);
                        if (w->modifier) self(self, w->body->stmts, nullptr);
                        else body(w->body.get());
                        leave(mark, w->modifier);
                    }
                    break;
                }
                case NK::ForStmt: {
                    auto* f = static_cast<ForStmt*>(s);
                    {   // (`for @a.grep(EXPR)` may run EXPR once an element, under it: peelGrepFilter)
                        TopicOff off(topicOff, f->list && f->list->kind == NK::MethodCall);
                        annE(annE, f->list.get());
                    }
                    if (f->body) {
                        size_t mark = undo.size();
                        // What a plain loop binds once an iteration has a slot in
                        // its body's pad, which execForStmt puts on the iteration's
                        // scope before it binds: each `-> $x`, and `$_` when the
                        // loop names no variable. Not what a loop binds some other
                        // way: by a signature, by reference (`<->`, `is rw`, `is
                        // raw`), unpacked, on a worker, or in the scope around a
                        // statement modifier.
                        // t/siblings/families/a-loop-s-variable-is-this-iteration-s-element.txt.
                        std::vector<std::string> loopNames;
                        bool plain = !f->modifier && !f->hyper && !f->destructure && !f->rwVars && !f->emptyPointy &&
                                     f->params.empty();
                        for (auto t : f->varTraits) if (t) plain = false;
                        if (plain) {
                            for (auto& n : f->vars) if (n[0] == '$' && slottable(n)) loopNames.push_back(n);
                            if (f->vars.empty()) loopNames.push_back(g_topicName);
                        }
                        const PadLayout* L = f->modifier ? nullptr
                                           : blockLayout(f->body.get(), loopNames.empty() ? nullptr : &loopNames);
                        const bool topicIn = L && f->vars.empty() && L->byName.count(g_topicName);
                        TopicOff off(topicOff, !topicIn);
                        TopicOn on(topicOff, topicIn);
                        for (auto& n : f->vars) deactivate(n);
                        for (auto& p : f->params) deactivate(p.name);
                        if (L)
                            for (auto& n : loopNames) {
                                auto it = L->byName.find(n);
                                if (it != L->byName.end()) activate(n, it->second, L);
                            }
                        self(self, f->body->stmts, L);
                        leave(mark, f->modifier);
                    }
                    break;
                }
                case NK::LoopStmt: {
                    auto* l = static_cast<LoopStmt*>(s);
                    size_t mark = undo.size();
                    // `loop (my $i = 0; …)` declares into the loop scope; the
                    // declare VarExpr shadows via annE's deactivate
                    annE(annE, l->init.get());
                    annE(annE, l->cond.get());
                    annE(annE, l->incr.get());
                    if (l->body) body(l->body.get());
                    popTo(mark);
                    break;
                }
                case NK::GivenStmt: {
                    auto* g = static_cast<GivenStmt*>(s);
                    annE(annE, g->topic.get());
                    if (g->body) {
                        size_t mark = undo.size();
                        TopicOff off(topicOff);
                        deactivate(g->var);
                        for (auto& p : g->params) deactivate(p.name);
                        if (g->modifier) self(self, g->body->stmts, nullptr);
                        else body(g->body.get());
                        leave(mark, g->modifier);
                    }
                    if (g->elseBody) {
                        size_t mark = undo.size();
                        TopicOff off(topicOff);
                        deactivate(g->elseVar);
                        for (auto& p : g->elseParams) deactivate(p.name);
                        if (g->modifier) self(self, g->elseBody->stmts, nullptr);
                        else body(g->elseBody.get());
                        popTo(mark);
                    }
                    break;
                }
                case NK::WhenStmt: {
                    auto* w = static_cast<WhenStmt*>(s);
                    TopicOff off(topicOff);   // (a `when` matches its condition against the topic: left to the name)
                    annE(annE, w->cond.get());
                    if (w->body) {
                        size_t mark = undo.size();
                        body(w->body.get());
                        popTo(mark);
                    }
                    break;
                }
                case NK::RepeatStmt: {
                    auto* r = static_cast<RepeatStmt*>(s);
                    if (r->body) {
                        size_t mark = undo.size();
                        body(r->body.get());
                        popTo(mark);
                    }
                    annE(annE, r->cond.get());
                    break;
                }
                case NK::ReturnStmt:
                    annE(annE, static_cast<const ReturnStmt*>(s)->value.get());
                    break;
                default: break; // SubDecl, ClassDecl, Use, … — other owners or no refs
            }
        }
    };
    annStmts(annStmts, stmts, ownerSlots ? layout.get() : nullptr);

    // PARALLEL-SCALING-PLAN P1: which of these slots another thread may reach
    // (see ShareSweep). Here, under padMu_, before any frame of the body runs.
    {
        ShareSweep sw;
        if (ownerSlots) { sw.layouts.push_back(layout.get()); sw.own.insert(layout.get()); sw.ownerL = layout.get(); }
        for (auto& bl : blockLayouts) { sw.layouts.push_back(bl.first); sw.own.insert(bl.first); }
        if (!sw.layouts.empty() || !privateSlotsOff_.load(std::memory_order_relaxed)) {
            if (params) sw.params(*params);
            sw.stmts(stmts);
        }
        if (sw.off) privateSlotsOff(sw.offWhy.c_str(), sw.offLine);
        if (slotTraceOn() && !sw.layouts.empty()) {
            const std::string owner = who && *who ? who : "<block>";
            for (PadLayout* L : sw.layouts) {
                std::string at = owner;
                if (L != layout.get())
                    for (auto& bl : blockLayouts)
                        if (bl.first == L) { at += " block at line " + std::to_string(bl.second); break; }
                for (size_t i = 0; i < L->names.size(); i++) {
                    if (L->names[i] == "self") continue;
                    bool shared = (L->sharedMask >> i) & 1;
                    std::fprintf(stderr, "slot: %s %s %s%s%s\n", at.c_str(), L->names[i].c_str(),
                                 shared ? "shared" : "private", shared ? " — " : "",
                                 shared && i < L->sharedWhy.size() ? L->sharedWhy[i].c_str() : "");
                }
            }
        }
    }

    if (!ownerSlots) return nullptr; // cacheSlot stays null: the frame carries no layout
    cacheSlot = layout;
    return layout;
}

} // namespace rakupp
