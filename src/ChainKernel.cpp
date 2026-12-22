// ChainKernel.cpp — SPEED-PLAN S3a: a `.map`/`.grep` chain over an integer
// Range, read whole, run as one loop kernel. See ChainKernel.h.
#include "ChainKernel.h"
#include "AstSerial.h"
#include "InterpreterParts.h"
#include "Lexer.h"
#include "Parser.h"

#include <climits>

namespace rakupp {

namespace {

// An operator a `*` beside it makes a WhateverCode of (Rakudo curries these),
// and which means the same over machine integers in a kernel and on the walk.
// `&&`, `||`, `//` and the like do not curry a `*`, so they are left out.
bool curryingOp(const std::string& op) {
    static const char* const ops[] = {"+", "-", "*", "div", "%", "mod", "%%", "**", "==", "!=", "<", "<=",
                                      ">", ">=", "+&", "+|", "+^", "+<", "+>", "gcd", "lcm", "min", "max"};
    for (const char* o : ops) if (op == o) return true;
    return false;
}

// An expression a stage may be: literals, plain reads of variables, and the
// operators above (in a block, `&&`, `||`, `and`, `or` and `!` too), with
// exactly the `*`s `whatevers` counts — nothing that writes, calls, or makes
// a closure. The kernel still decides whether it compiles; this decides that
// running it eagerly, in a loop, cannot be told from the chain.
bool stageExpr(const Expr* e, bool inBlock, int& whatevers) {
    if (!e) return false;
    switch (e->kind) {
        case NK::IntLit: return true;
        case NK::Whatever: whatevers++; return !inBlock;
        case NK::VarExpr: {
            auto* v = static_cast<const VarExpr*>(e);
            return !v->declare && !v->viaPseudoPkg && !v->pkgSymbol && !v->processScoped && v->attrBare.empty() &&
                   v->name.size() >= 2 && v->name[0] == '$';
        }
        case NK::Binary: {
            auto* b = static_cast<const Binary*>(e);
            if (b->curryClosed) return false;
            const bool logic = b->op == "&&" || b->op == "||" || b->op == "and" || b->op == "or";
            if (!curryingOp(b->op) && !(inBlock && logic)) return false;
            return stageExpr(b->lhs.get(), inBlock, whatevers) && stageExpr(b->rhs.get(), inBlock, whatevers);
        }
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(e);
            if (u->postfix || !(u->op == "-" || (inBlock && (u->op == "!" || u->op == "not")))) return false;
            return stageExpr(u->operand.get(), inBlock, whatevers);
        }
        default: return false;
    }
}

// `.map(ARG)` / `.grep(ARG)` with a block or a WhateverCode written there
bool stageOf(const MethodCall* m, ChainStage& out) {
    if (!(m->method == "map" || m->method == "grep") || m->args.size() != 1 || !m->inv || m->meta || m->hyper ||
        m->bang || m->methodExpr || !m->methodQual.empty() || m->maybe || m->mutate || m->allMode)
        return false;
    out.grep = m->method == "grep";
    const Expr* a = m->args[0].get();
    int whatevers = 0;
    if (a->kind == NK::BlockExpr) {
        auto* b = static_cast<const BlockExpr*>(a);
        if (b->isSub || b->isMethodTerm || b->isSubmethodTerm || !b->termName.empty() || !b->retType.empty() ||
            b->retRw || !b->userTraits.empty() || !b->phaser.empty() || b->params.size() > 1 || b->body.size() != 1 ||
            b->body[0]->kind != NK::ExprStmt)
            return false;
        if (b->params.empty()) {
            if (b->isPointy) return false;   // (`-> { … }` takes no argument)
            out.param = "$_";
        }
        else {
            const Param& p = b->params[0];
            if (p.name.size() < 2 || p.name[0] != '$' || !p.type.empty() || p.whereExpr || p.litVal || p.defaultVal ||
                p.named || p.slurpy || p.optional || p.invocant || p.coerce || p.isRw || p.isCopy || p.isRaw ||
                !p.userTraits.empty() || p.subSig || p.codeSig || p.typeCapture || !p.shapeDims.empty())
                return false;
            out.param = p.name;
        }
        out.expr = static_cast<ExprStmt*>(b->body[0].get())->e.get();
        return stageExpr(out.expr, true, whatevers) && whatevers == 0;
    }
    out.param.clear();
    out.expr = const_cast<Expr*>(a);
    return stageExpr(a, false, whatevers) && whatevers == 1;
}

// A Range written at the call: `A .. B` (either end open) or `^N`, the ends
// literals or variables — read again, to the same answer, if the kernel declines
bool pureEnd(const Expr* e) {
    if (!e) return false;
    if (e->kind == NK::IntLit) return true;
    if (e->kind == NK::Unary && static_cast<const Unary*>(e)->op == "-" && !static_cast<const Unary*>(e)->postfix)
        return static_cast<const Unary*>(e)->operand && static_cast<const Unary*>(e)->operand->kind == NK::IntLit;
    int w = 0;
    return e->kind == NK::VarExpr && stageExpr(e, true, w);
}
bool rangeOf(const Expr* e) {
    if (!e) return false;
    if (e->kind == NK::Range) {
        auto* r = static_cast<const RangeExpr*>(e);
        return pureEnd(r->from.get()) && pureEnd(r->to.get());
    }
    if (e->kind == NK::Unary) {
        auto* u = static_cast<const Unary*>(e);
        return u->op == "^" && !u->postfix && pureEnd(u->operand.get());
    }
    return false;
}

// The plan for `mc`, or null: `.sum` of a chain, or a chain (its last stage
// being `mc`) whose value an `@x =` reads whole
ChainPlan* planFor(MethodCall* mc) {
    bool sum = false;
    const Expr* top = mc;
    if (mc->method != "sum" && !mc->eagerList) return nullptr;   // (a chain not read whole stays the lazy Seq it is)
    if (mc->method == "sum") {
        if (!mc->args.empty() || mc->meta || mc->hyper || mc->bang || mc->methodExpr || !mc->methodQual.empty() ||
            mc->maybe || mc->mutate || mc->allMode || !mc->inv || mc->inv->kind != NK::MethodCall)
            return nullptr;
        sum = true;
        top = mc->inv.get();
    }
    std::vector<ChainStage> stages;
    const Expr* e = top;
    while (e && e->kind == NK::MethodCall) {
        ChainStage st;
        if (!stageOf(static_cast<const MethodCall*>(e), st)) return nullptr;
        stages.insert(stages.begin(), st);
        e = static_cast<const MethodCall*>(e)->inv.get();
    }
    if (stages.empty() || !rangeOf(e)) return nullptr;
    auto p = std::make_unique<ChainPlan>();
    p->stages = std::move(stages);
    p->range = const_cast<Expr*>(e);
    p->sum = sum;
    p->key = std::make_unique<ForStmt>();
    p->key->line = e->line ? e->line : mc->line;
    Lexer lx(sum ? "$__chain_acc += $__chain_v;" : "@__chain_res.push($__chain_v);");
    Parser ps(lx.tokenize());
    p->consumer = std::make_unique<Program>(ps.parseProgram());
    if (p->consumer->stmts.size() != 1) return nullptr;
    return p.release();
}

}  // namespace

void markEagerChains(Program& prog) {
    struct V : AstVisitor {
        void expr(Expr& e) override {
            if (e.kind != NK::Assign) return;
            auto& a = static_cast<Assign&>(e);
            if (a.op == "=" && a.target && a.target->kind == NK::VarExpr && a.value && a.value->kind == NK::MethodCall) {
                auto* v = static_cast<VarExpr*>(a.target.get());
                // (a `constant @C = …` keeps the list it is given, and `my @a is Blob = …`
                // builds its own value: neither reads the chain into an Array)
                if (v->declare && (v->d().declScope == "constant" || !v->d().containerIs.empty())) return;
                if (v->name.size() > 1 && v->name[0] == '@') static_cast<MethodCall*>(a.value.get())->eagerList = true;
            }
        }
    } v;
    walkAst(prog, v);
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
Value Interpreter::chainOrCall(MethodCall* mc) {
    Value r;
    if (tryChainKernel(mc, mc->chainPlan.get(), r)) return r;
    return fatalCheckedMethodCall(mc);
}

bool Interpreter::tryChainKernel(MethodCall* mc, void* plan, Value& out) {
    // (`plan` is read again by the caller: another thread may have published
    // the "no chain" mark since eval looked, so the mark is checked here too)
    if (plan == noChainPlan()) return false;
    if (!plan) {
        void* made = planFor(mc);
        if (!made) made = noChainPlan();
        plan = mc->chainPlan.publish(made);
        if (plan != made && made != noChainPlan()) delete static_cast<ChainPlan*>(made);   // (another thread's won)
        if (plan == noChainPlan()) return false;
    }
    auto* p = static_cast<ChainPlan*>(plan);
    ExecContext& t = tctx();
    // the Range, as a `for` over one written in place hands its kernel the ends
    const Value rv = eval(p->range);
    if (rv.t != VT::Range || rv.itemized || rv.rNum() || rv.ext() || rv.big() || rv.ofType() == "Str") return false;
    const long long lo = rv.rFrom() + (rv.rExFrom() ? 1 : 0), hi = rv.rTo() - (rv.rExTo() ? 1 : 0);
    if (rv.rFrom() == LLONG_MIN || rv.rTo() == LLONG_MAX || lo > hi) return false;   // (an endless one is lazy)
    auto env = makeSlabShared<Env>();
    env->parent = t.cur;
    if (p->sum) env->define("$__chain_acc", Value::integer(0));
    else env->define("@__chain_res", Value::array());
    auto saved = t.cur;
    t.cur = env;
    bool ran = false;
    try { ran = tryLoopKernel(p->key.get(), std::string(), lo, hi, p); }
    catch (...) { t.cur = saved; throw; }
    t.cur = saved;
    if (!ran) return false;
    if (p->sum) {
        out = *env->find("$__chain_acc")->deref();
        return true;
    }
    const Value* res = env->find("@__chain_res")->deref();
    out = Value::seq(res->arr() ? *res->arr() : ValueList{});
    return true;
}

// A chain of natively compiled code (`--exe`), handed to the chain kernel by
// the bridge Codegen puts in front of it (codegen/KernelBridge.cpp): `e` is
// the call, serialized into the binary and read back once, and the native
// locals its stages and its Range read are copied into a scope of their own.
// The stages only read them, so nothing is copied back. False when the
// kernel declines: the native call runs instead.
bool rtKernelChain(Interpreter& I, Expr* e, bool eager, const char* const* names, Value** slots, size_t n, Value& out) {
    if (!e || e->kind != NK::MethodCall) return false;
    auto* mc = static_cast<MethodCall*>(e);
    void* plan = mc->chainPlan.get();
    if (plan == noChainPlan()) return false;
    if (eager && !plan) mc->eagerList = true;   // (markEagerChains' mark is not serialized)
    ExecContext& t = I.tctx();
    auto scope = makeSlabShared<Env>();
    scope->parent = t.cur;
    for (size_t i = 0; i < n; i++) scope->define(names[i], *slots[i]);
    struct Restore { ExecContext& t; std::shared_ptr<Env> s; ~Restore() { t.cur = std::move(s); } } rs{t, t.cur};
    t.cur = scope;
    return I.tryChainKernel(mc, plan, out);
}

}  // namespace rakupp
