// PlainMethod.cpp — which routines take the lean call lanes: a sub
// callPlainSub (plainSubShape), a method callPlainMethod (plainMethodShape)
//
// invokeMethod (InterpreterCore.cpp) is written for everything a method may
// be: a native call, a wrapped routine, a multi's dispatcher, a body with
// phasers, a CATCH, `state`, nested subs, an `is rw` return, a signature of
// named, optional, slurpy, typed and attributive parameters. A method that is
// none of that — `method len2() { … }`, `method shift($d) { … }`, a multi
// candidate `(Int $x where * > 0)` its dispatcher has already judged — needs
// a frame, `self`, its arguments in their slots and its statements run:
// callPlainMethod. This is the test it is taken by, decided once per routine
// after a first call through the full path has settled what that path decides
// (the pads, the CATCH and phaser scans, the hoisting, `@_`).
#include "CallLanes.h"
#include "BindPlan.h"

namespace rakupp {

// A PLAIN SUB: a named or anonymous routine (not a block, method, multi,
// builtin or native) whose signature has a bind plan (BindPlan.h: `$x`
// positionals, with a literal default, `is copy`, a LeanType or a class) and
// whose body has no phaser, CATCH, CONTROL, nested named sub or hoisted `my`,
// and no `is rw` or `-->` but a LeanType on the routine. Most of callCallableRaw exists for what such
// a sub does not have. Decided once, after the first call has settled what it
// decides (pads, the CATCH scan, hoistNeed, the arity bounds); until then -1
// keeps the full path. 2 when a type is named (callPlainSub's typed arms).
// A POINTY BLOCK called as a Callable (`$f(1)`, `.map(-> $x { … })`) is plain
// on the same terms, with no `-->` at all; callPlainSub leaves out for it what
// makes a routine a routine (see there). So is a bare `{ … }`, whose plan is
// its topic (BindPlan::topic). A WhateverCode is a builtin, and never here.
// (A CodeInfo copied from a plain sub's has the flag and no plan: it decides again.)
bool declinesLent(ExecContext& tcx, Callable& c, const ValueList& args) {
    const BindPlan* bp = plainSubShape(c) ? c.ci().bindPlan.get() : nullptr;
    if (!bp || bp->sig != c.ci().params) return false;
    if (bp->topic && (bp->topicWrites || (tcx.topicWriteback && !(args.size() == 1 && args[0].sameRep(*tcx.topicWriteback)))))
        return false;
    tcx.topicWriteback = nullptr; tcx.topicWritebackGuard = {};
    return true;
}

signed char plainSubShape(Callable& c) {
    signed char v = c.ci().plainShape;
    if (v == 0 || (v > 0 && c.ci().bindPlan.get())) return v;
    // (only a call the program writes asked for the arity's shape: a sub that
    // is handed to `.map` or `.sort` and never called by name was never settled)
    if (!c.ci().isBlock && c.ci().arityShape.get() < 0) decideArityShape(c);
    if (c.ci().padReady != 1 || c.ci().catchScan.get() < 0 || c.ci().controlScan.get() < 0 ||
        (signed char)c.ci().hoistNeed < 0 || (!c.ci().isBlock && c.ci().arityShape.get() < 0))
        return false;                                   // not settled yet
    // a bare `{ … }` that reads no `@_` or `%_`: its one argument is its `$_`
    const bool bare = c.ci().isBlock && !c.ci().hadSig && !c.ci().isSigLiteral && g_cbInterp &&
                      (!c.ci().params || c.ci().params->empty()) && !g_cbInterp->blockTakesAtArgs(c);
    bool plain = !c.ci().isMethod && !c.ci().builtin && !c.cold().isNative && !c.ci().isMultiDispatcher &&
                 !c.ci().isMultiCandidate && !c.ci().isProto && !c.ci().isWhateverCode && !c.ci().isRegexRoutine &&
                 !c.cold().deprecated && !c.ci().testAssertion && !c.ci().isCached && c.ci().body &&
                 (c.ci().hadSig ? c.ci().params != nullptr : bare) &&
                 c.ci().placeholders.empty() && !c.ci().usesArgs && !c.ci().implicitArgs && !c.cold().hasPrimed &&
                 !c.ci().retLiteral && !c.ci().retRw && (bare || c.ci().padLayout) &&
                 bodyEntryWork(c) == 0 && c.ci().catchScan.get() == 0 && c.ci().controlScan.get() == 0 &&
                 (signed char)c.ci().hoistNeed == 0 &&
                 (c.ci().isBlock ? c.cold().retType.empty() : c.ci().arityShape.get() == 1 && !c.ci().arityUnbounded);
    // (a type name a user class took is no lean core type: the full path asks the scope)
    if (plain && touched(Touch::CoreName)) { if (ownNameTaken(c.cold().retType)) plain = false; if (c.ci().params) for (auto& p : *c.ci().params) if (ownNameTaken(p.type)) plain = false; }
    const signed char ret = plain ? leanTypeOf(c.cold().retType, true) : 0;
    bool typed = ret > 0;
    if (ret < 0) plain = false;
    // The plan is built before the flag that publishes it; of two threads
    // making the sub's first calls at once, one plan stays.
    const BindPlan* bp = plain ? buildBindPlan(g_cbInterp, c) : nullptr;
    if (bp) {
        const BindPlan* none = nullptr;
        if (!c.ci().bindPlan.p.compare_exchange_strong(none, bp, std::memory_order_release, std::memory_order_acquire)) {
            bindPlanFree(bp);
            bp = none;
        }
        if (bp->checks) typed = true;
    }
    else plain = false;
    c.ci().leanRet = ret > 0 ? ret : 0;
    c.ci().plainShape = !plain ? 0 : typed ? 2 : 1;
    return c.ci().plainShape;
}

// 0: the full path. 1: plain. 2: plain, and a parameter names a core type the
// argument must already be (leanArgFits). 3: the same with a `where` on a
// parameter, for a call whose dispatch has run it (whereVerified). 4: a
// signature those three do not take and a bind plan describes (BindPlan.h: a
// default, `is copy`, a class type, a named parameter); the lane binds by it.
signed char plainMethodShape(Callable& c) {
    signed char v = c.ci().plainMeth;
    if (v >= 0 && (v != 4 || c.ci().bindPlan.get())) return v;   // (a copy of a routine has the flag and no plan: it decides again)
    if (c.ci().padReady != 1 || c.ci().catchScan.get() < 0 || c.ci().controlScan.get() < 0 ||
        c.ci().phaserScan.get() < 0 || (signed char)c.ci().hoistNeed < 0)
        return 0;                                       // not settled yet
    const bool noSig = !c.ci().params || c.ci().params->empty();
    if (noSig && (signed char)c.ci().atArgsScan < 0) return 0;
    bool plain = c.ci().isMethod && !c.ci().subAsMethod && !c.ci().isBlock && !c.ci().builtin && !c.cold().isNative &&
                 !c.ci().isMultiDispatcher && !c.ci().isProto && !c.ci().isProtoBody && !c.ci().isWhateverCode &&
                 !c.ci().isRegexRoutine && !c.ci().isStub && !c.cold().deprecated && !c.ci().testAssertion &&
                 !c.ci().isCached && c.ci().body && c.ci().placeholders.empty() && !c.ci().usesArgs &&
                 !c.ci().implicitArgs && !c.cold().hasPrimed && !c.ci().retLiteral && !c.ci().retRw &&
                 c.cold().retType.empty() && c.ci().padLayout && bodyEntryWork(c) == 0 &&
                 c.ci().catchScan.get() == 0 && c.ci().controlScan.get() == 0 && c.ci().phaserScan.get() == 0 &&
                 (signed char)c.ci().hoistNeed == 0 && (!noSig || (signed char)c.ci().atArgsScan == 0);
    if (plain && !noSig && touched(Touch::CoreName)) for (auto& p : *c.ci().params) if (ownNameTaken(p.type)) plain = false;   // (as plainSubShape)
    signed char shape = 1;
    if (plain && !noSig)
        for (auto& p : *c.ci().params) {
            const signed char k = leanTypeOf(p.type, false);
            if (p.sigil != '$' || p.named || p.slurpy || p.optional || p.invocant || p.isCopy || p.isRw ||
                p.isRaw || p.defaultVal || p.subSig || p.litVal || p.defConstraint || p.coerce ||
                p.typeCapture || p.codeSig || !p.captureName.empty() || k < 0 || k == LeanNum || k == LeanInt ||
                p.padSlot < 0 || (const void*)p.padOwner != (const void*)c.ci().padLayout.get() ||
                (p.name.size() > 2 && (p.name[1] == '!' || p.name[1] == '.'))) { shape = 4; break; }
            p.leanType = k;
            if (k && shape < 2) shape = 2;
            if (p.whereExpr || p.hadWhere) shape = 3;
        }
    if (plain && shape == 4) {   // (published as plainSubShape publishes a sub's)
        const BindPlan* bp = buildBindPlan(g_cbInterp, c);
        const BindPlan* none = nullptr;
        if (bp && !c.ci().bindPlan.p.compare_exchange_strong(none, bp, std::memory_order_release, std::memory_order_acquire))
            bindPlanFree(bp);
        plain = bp != nullptr;
    }
    c.ci().plainMeth = plain ? shape : 0;
    return c.ci().plainMeth;
}

}  // namespace rakupp
