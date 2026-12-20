// CallLanes.h — what the call paths share: the frame pool, the lean lanes'
// parameter types, a body's entry work
//
// callCallableRaw, callPlainSub and invokeMethod (InterpreterCore.cpp) and
// callPlainMethod (PlainMethod.cpp) take their frames, and decide what a lean
// lane may bind, by these.
#pragma once

#include "BindPlan.h"
#include "InterpreterParts.h"

namespace rakupp {

// A per-thread pool of call frames — see the note at its first user; the frames
// themselves are the thread's ExecContext::framePool. It lives at
// file scope because BOTH call paths need it: subs come through callCallableRaw,
// methods through invokeMethod, and only the first one had it. That asymmetry was
// the whole difference between a sub call at ~2x Rakudo and a method call at
// 5.8x — every method allocated a control block, an Env and its hash buckets, and
// destroyed them again, per call (DISPATCH-PERF-PLAN.md). An `if`/`else` branch
// takes its scope from the same pool, which made one Env per branch entered.
struct FramePool {
    std::vector<std::shared_ptr<Env>>& free;
    std::shared_ptr<Env> acquire() {
        if (free.empty()) return makeSlabShared<Env>();
        auto e = std::move(free.back());
        free.pop_back();
        return e;
    }
    void release(std::shared_ptr<Env>&& e) {
        if (!e || e.use_count() != 1 || free.size() >= 32) {
            if (e && e.use_count() != 1) e->cycleNoteKeptSlots();   // a closure kept the frame
            e.reset();
            cycleMaybeCollect();
            return;
        }
        e->cycleNoteSlots();
        e->vars.clear();          // keeps the bucket array — the next call's
        e->selfSlot = nullptr;    // …and the recorded `self` dies with them
        e->vars.resetWalked();    // a fresh scope no `$*x` walk has passed
        e->parent.reset();        // "$_" insert does not rehash
        // every flag back to a fresh Env's: a pooled frame is also a block's
        // scope (an `if` branch), and a `no strict` or a `use fatal` inside
        // one must not outlive it
        e->routineFrame = e->staticSeeded = e->unitFrame = e->packageFrame = false;
        e->evalFrame = e->stateFrame = e->loopFrame = false;
        e->btBlock = e->callEnv = e->btCalled = e->btThunk = false;
        e->btLine = 0; e->ownMagic = false;
        e->routineFrameId = 0;
        e->strictPragma = e->fatalPragma = 0;
        e->declStmts = nullptr;
        e->ex.reset();
        e->layout = nullptr;        // pads: next call re-attaches its own layout;
        e->pad.clear();           // clear() keeps the vector's capacity, the
        e->padLive.store(0, std::memory_order_relaxed); // same trick the bucket array plays above
        e->padEscaped.store(0, std::memory_order_relaxed); // use_count 1: nothing kept an alias
        free.push_back(std::move(e));
        cycleMaybeCollect();
    }
};
// Hands out a pooled frame that returns itself on scope exit. A frame anything
// captured — a closure, an rwLink, a stateEnv chain — fails the use_count test in
// release() and is simply dropped instead of reused.
struct PooledFrame {
    FramePool pool;
    std::shared_ptr<Env> env;
    explicit PooledFrame(ExecContext& t) : pool{t.framePool}, env(pool.acquire()) {}
    ~PooledFrame() { pool.release(std::move(env)); }
};

// The core types a plain sub's parameters and return may name and still take
// the lean path (Param::leanType, CodeInfo::leanRet). A parameter of one binds
// an argument already of that type as the general binder does — typeCheckBind
// passes it, bindNativeParam makes a native of it — and any other argument
// declines the lean path for the call, so the general binder answers it. A
// return of a value of the type, native or boxed, is what the check passes, and
// anything else goes to checkRetType (`--> int` refuses a Str, as Rakudo's unbox does).
// (LeanCls: a parameter typed by a class, which only a bind plan names: its
// argument fits by Interpreter::paramObjAccepts, not by leanArgFits)
enum LeanType : signed char { LeanNone = 0, LeanNum = 1, LeanInt = 2, LeanBoxNum = 3, LeanBoxInt = 4,
                              LeanStr = 5, LeanCls = 6, LeanBool = 7 };
inline signed char leanTypeOf(const std::string& t, bool ret) {
    if (t.empty()) return LeanNone;
    if (t == "num" || t == "num64") return LeanNum;
    if (t == "int" || t == "int64") return LeanInt;
    if (ret && t == "str") return LeanStr;
    if (t == "Num") return LeanBoxNum;
    if (t == "Int") return LeanBoxInt;
    if (t == "Str") return LeanStr;
    if (t == "Bool") return LeanBool;
    return -1;
}
// …and the call-time half: an argument the lean binder takes for `k`
inline bool leanArgFits(const Value& v, signed char k) {
    if (k == LeanNone) return true;
    if (!v.hashKind.empty() || !v.enumName().empty()) return false;
    switch (k) {
        case LeanNum: case LeanBoxNum: return v.t == VT::Num;
        case LeanInt:                  return v.t == VT::Int && !v.big();
        case LeanBoxInt:               return v.t == VT::Int;
        case LeanStr:                  return v.t == VT::Str;
        case LeanCls:                  return false;
        case LeanBool:                 return v.t == VT::Bool;
        default:                       return true;
    }
}
// run `let` restorations for the current env — only on UNSUCCESSFUL exits
inline void runLetRestoresOf(const std::shared_ptr<Env>& e) {
    if (!e || !e->ex || e->ex->letRestores.empty()) return;
    for (auto it = e->ex->letRestores.rbegin(); it != e->ex->letRestores.rend(); ++it) (*it)();
    e->ex->letRestores.clear();
}

// What a routine's body needs done on entry and exit (stmtsEntryWork's bits),
// decided once on its Callable (InterpreterCore.cpp)
int bodyEntryWork(Callable& c);
bool bodyWhenHome(const Callable& c);   // InterpreterCore.cpp: the body has a `when` of its own
// Whether a sub takes callCallableRaw's lean lane (PlainMethod.cpp)
bool ownNameTaken(const std::string& name);   // a core type name some user class took (MethodCallEntry.cpp)
// The one value an Any-constrained parameter refuses. Cheap enough to ask on
// every bind: the first comparison is false for every ordinary value, so only
// an actual type object ever reaches the string compare.
static inline bool isMuTypeObject(const Value& v) {
    // (the JUNCTION type object is no Any either: `sub foo($) {}; foo(Junction)`
    // refuses it rather than autothreading over nothing)
    return v.t == VT::Type && (v.s == "Mu" || v.s == "Junction") && v.ofType().empty();
}

signed char plainSubShape(Callable& c);
void decideArityShape(Callable& c);   // (InterpreterCalls.cpp)
// A call may be lent something to write through: the element a list method
// offers as the way back for `$_` (ExecContext::topicWriteback), and the
// invocant of the method call it runs in (rwInvocantExpr, which `@a.map(…)`
// leaves in place for as long as it runs). Either kept the call off the lean
// lane. True when `c`, which is no builtin, can use neither, with the offer of
// the element taken back: a routine or block whose bind plan describes its signature
// (which is then without `is rw`, a raw parameter or an invocant), other than
// a bare block that may write its topic (BindPlan::topicWrites).
bool declinesLent(struct ExecContext& tcx, Callable& c);
inline bool lentDeclined(ExecContext& tcx, const Value& code) {   // (a WhateverCode writes through what it is lent)
    return !code.code()->ci().builtin && declinesLent(tcx, *code.code());
}
void refuseBlockArgs(const ValueList& args, bool bare);   // BindPlan.cpp: what a block refuses of a written call
// Whether a method takes invokeMethod's lean lane, and under which test of the call (PlainMethod.cpp)
signed char plainMethodShape(Callable& c);

// --- binding by a routine's bind plan (BindPlan.h): the lean lane's two
// steps, here so that callCallableRaw and callPlainSub have them inline

// Whether a call's arguments are ones the plan binds as they are: each
// positional has a parameter and each named one a parameter that answers to
// it, once; none is a Junction (it would autothread), Mu (refused) or a
// Buf/Blob (snapshotted for copy-back); each is already what its parameter's
// type asks; and nothing required is missing. Anything else is bindParams'.
// (A bare block's plan is one optional positional, so the same test serves:
// nothing or one positional, no named argument. BindPlan::topic.)
RAKUPP_ALWAYS_INLINE bool Interpreter::planTakes(const BindPlan& bp, const ValueList& args) {
    size_t npos = 0;
    uint64_t seen = 0;
    for (auto& a : args) {
        const Value* v = &a;
        const BindParam* b;
        if (isNamedArg(a)) {
            const int k = bp.nameIndex(a.s.str());
            if (k < 0 || (seen >> k & 1) || !(v = a.pairVal())) return false;
            seen |= (uint64_t)1 << k;
            b = &bp.named[k];
        }
        else if (npos < bp.pos.size()) b = &bp.pos[npos++];
        else return false;
        if ((v->t == VT::Array && isJunction(*v)) || isMuTypeObject(*v) || (v->t == VT::Str && !v->hashKind.empty()))
            return false;
        if (b->check && !(b->check == LeanCls ? paramObjKind(*b->p) == 1 && paramObjAccepts(*b->p, *v)
                                              : leanArgFits(*v, b->check)))
            return false;
    }
    return npos >= bp.required && (seen & bp.requiredNamed) == bp.requiredNamed;
}

// …and whether the lane takes this call of `c`: its plan does (one built from
// the signature `c` has), and no argument is a written `(…)`, whose List keeps
// its variables' containers (keepListContainers, after the general binder), so
// `f(($a, 2))` writes $a. `judged`: a dispatch has matched the arguments with
// the signature, which the plan of a multi's candidate may ask for
// (BindPlan::judged).
RAKUPP_ALWAYS_INLINE bool Interpreter::laneTakes(const BindPlan& bp, Callable& c, const ValueList& args,
                                                 const std::vector<ExprPtr>* rwArgs, bool judged) {
    if (bp.sig != c.ci().params || !planTakes(bp, args)) return false;
    if (bp.judged && !planJudged(bp, c, args, judged)) return false;
    if (rwArgs)
        for (auto& ae : *rwArgs)
            if (ae && ae->kind == NK::ListExpr && static_cast<const ListExpr*>(ae.get())->parenned) return false;
    return true;
}

// The arguments of a call planTakes took, bound into `env`'s pad as
// bindParams' simple path binds them, and every parameter the call left out.
// Answers the pad slots it filled. (Not for a bare block's plan: callPlainSub
// binds its topic.)
RAKUPP_ALWAYS_INLINE uint64_t Interpreter::bindByPlan(const BindPlan& bp, ValueList& args, std::shared_ptr<Env>& env) {
    uint64_t live = 0, seen = 0;
    size_t npos = 0;
    Env& e = *env;
    const bool anyNamed = !bp.named.empty();
    for (auto& a : args) {
        const BindParam* b;
        if (anyNamed && isNamedArg(a)) {
            const int k = bp.nameIndex(a.s.str());
            seen |= (uint64_t)1 << k;
            b = &bp.named[k];
            Value v = *a.pairVal();   // a copy: the Pair may be somebody's (`f(|%h)`)
            a = std::move(v);
        }
        else b = &bp.pos[npos++];
        if (b->check == LeanNum) wrapNative(a, 64, true, /*isFloat=*/true);   // bindNativeParam's
        else if (b->check == LeanInt) wrapNative(a, 64, true);
        else if (a.natBits()) dropNativeTags(a);   // a boxed parameter takes the VALUE
        paramTakesValue(*this, a);
        a.readonly = !b->copy;
        if (b->copy) { a.immutableBind = false; if (b->copyTyped) e.x().varDefault[b->p->name] = Value::typeObj(b->p->type); }
        itemizeScalar(a);
        if (b->slot < 0) continue;   // (`$` or a literal: nothing can read it)
        e.pad[b->slot] = std::move(a);
        live |= (uint64_t)1 << b->slot;
    }
    for (size_t i = npos; i < bp.pos.size(); i++) {
        bindUnpassed(*this, bp.pos[i], env, bp.block);
        if (bp.pos[i].slot >= 0) live |= (uint64_t)1 << bp.pos[i].slot;
    }
    for (size_t k = 0; k < bp.named.size(); k++)
        if (!(seen >> k & 1)) { bindUnpassed(*this, bp.named[k], env, bp.block); live |= (uint64_t)1 << bp.named[k].slot; }
    return live;
}

}  // namespace rakupp
