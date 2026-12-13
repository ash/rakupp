// BindPlan.h — what a signature asks of a call, worked out once per routine
//
// The general binder (Interpreter::bindParams) derives it from the Param list
// on every call: which parameter takes which argument, what the argument has
// to be, what a parameter nobody passed holds. A BindPlan is that, decided once
// and laid out in a row. The lean call lane reads it (callPlainSub), and a sub
// has a plan exactly when its signature is one the plan describes, so the plan
// is that lane's whitelist (plainSubShape, PlainMethod.cpp).
//
// Described so far (BOTTLENECK-PLAN 2.1, step 2): `$` positionals, untyped or
// typed Int, Num, Str, int, num or by a class, `:D` included; `is copy`;
// optional ones, with a literal default or none. A signature with anything
// else has no plan, and a call whose arguments do not fit the plan declines
// it: bindParams binds both, and words every refusal.
//
// RAKUPP_BIND_PLAN=1 prints each plan as it is built (stderr).
#pragma once

#include <string>
#include <vector>

namespace rakupp {

struct Param;
struct Expr;
struct Callable;
class Interpreter;

struct BindParam {
    const Param* p;      // the parameter: its name, type and traits, for the rare arms
    const Expr* dflt;    // its default, a literal (null: none)
    int slot;            // the pad slot it binds
    signed char check;   // a LeanType (CallLanes.h): what its argument must already be
    bool copy;           // `is copy`: a fresh, writable container
    bool copyTyped;      // …that remembers a nominal type (the frame's varDefault)
    bool dfltScoped;     // the default reads its scope (a `-1` asks for prefix:<->)
};

struct BindPlan {
    const std::vector<Param>* sig = nullptr;   // the signature it was built from
    std::vector<BindParam> pos;                // the positionals, in order
    size_t required = 0;                       // how many of them a call must pass
    bool checks = false;                       // some parameter has a check
    std::string describe() const;
};

// The plan of `c`'s signature, or null when it has something a plan does not
// describe. `c`'s pads are settled (padReady) when this is asked.
BindPlan* buildBindPlan(Interpreter* I, Callable& c);

}  // namespace rakupp
