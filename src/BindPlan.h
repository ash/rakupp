// BindPlan.h — what a signature asks of a call, worked out once per routine
//
// The general binder (Interpreter::bindParams) derives it from the Param list
// on every call: which parameter takes which argument, what the argument has
// to be, what a parameter nobody passed holds. A BindPlan is that, decided once
// and laid out in a row. The lean call lane reads it (callPlainSub), and a sub
// has a plan exactly when its signature is one the plan describes, so the plan
// is that lane's whitelist (plainSubShape, PlainMethod.cpp). A pointy block
// has one as a sub has, and a method by its own lane's fourth shape.
// A bare `{ … }` has no signature to describe; its plan says so (`topic`):
// a call's one argument is the block's `$_` as it came, and with no argument
// the block reads the `$_` around it.
//
// Described so far (BOTTLENECK-PLAN 2.1, steps 2 and 3): `$` parameters,
// positional or named, untyped or typed Int, Num, Str or by a class (a
// positional also int or num), `:D` included; `is copy`; optional ones, with
// a literal default or none; a named one required (`:$a!`) or under several
// names (`:a(:$b)`); one without a name; and of a multi's candidate also what
// its dispatch settles (`judged`). A signature with anything else has no plan, and a call
// whose arguments do not fit the plan declines it: bindParams binds both, and
// words every refusal.
//
// RAKUPP_BIND_PLAN=1 prints each plan as it is built (stderr).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rakupp {

struct Param;
struct Expr;
struct Callable;
struct Env;
class Interpreter;

struct BindParam {
    const Param* p;      // the parameter: its name, type and traits, for the rare arms
    const Expr* dflt;    // its default, a literal (null: none)
    int slot;            // the pad slot it binds, or -1: it has no name
    signed char check;   // a LeanType (CallLanes.h): what its argument must already be
    bool copy;           // `is copy`: a fresh, writable container
    bool copyTyped;      // …that remembers a nominal type (the frame's varDefault)
    bool dfltScoped;     // the default reads its scope (a `-1` asks for prefix:<->)
};

// A name a named parameter answers to (`:a(:$b)` has two)
struct BindName {
    std::string name;
    unsigned char param;   // its index in BindPlan::named
};

struct BindPlan {
    const std::vector<Param>* sig = nullptr;   // the signature it was built from
    std::vector<BindParam> pos;                // the positionals, in order
    std::vector<BindParam> named;              // the named ones (at most 64)
    std::vector<BindName> names;               // …and the names a call may pass
    size_t required = 0;                       // how many positionals a call must pass
    uint64_t requiredNamed = 0;                // …and which named ones, a bit each
    bool checks = false;                       // some parameter has a check
    bool judged = false;                       // a multi's candidate, with a parameter this plan does not check by
                                               // itself: a `where`, a literal, a core type that is no LeanType
                                               // (`Any`, `Real`). The dispatch has (Interpreter::planJudged)
    bool block = false;                        // a block's: a parameter nobody passed is Mu
    bool topic = false;                        // a bare block's: `pos` is one optional entry that stands for its `$_`
    bool topicWrites = false;                  // …and its body may write `$_`, which then goes back to the argument (rawTopicArg)
    int topicSlot = -1;                        // …and the pad slot its `$_` is bound in (topicReadOnly), or -1: the name map
    std::string describe() const;
    // The named parameter that answers to `name`, or -1
    int nameIndex(std::string_view name) const {
        for (auto& n : names) if (n.name == name) return n.param;
        return -1;
    }
};

// The plan of `c`'s signature, or null when it has something a plan does not
// describe. `c`'s pads are settled (padReady) when this is asked.
BindPlan* buildBindPlan(Interpreter* I, Callable& c);

// `$_`, the name a bare block's topic is bound under: its argument as it
// came, in a pad slot when the block only reads it (topicReadOnly) and in
// the frame's name map when not. With no argument the block reads the `$_`
// around it.
extern const std::string g_topicName;
// A bare block, called with its one argument as `$_`, whose body only reads
// that topic: resolvePads gives such a block's `$_` a pad slot. A block that
// may write it keeps the name map, where the write-back looks.
bool topicReadOnly(Interpreter* I, Callable& c);
// An infix that evaluates both its operands under the topic it was reached
// with. `~~`, `andthen`, `orelse` and `notandthen` bind the left side as
// the right side's `$_`, and an operator this does not know may: a `$_`
// under one of those is looked up by name (resolvePads).
bool topicPlainOp(const std::string& op);

// A parameter the call did not pass, bound into `env`'s pad (BindPlan.cpp)
void bindUnpassed(Interpreter& I, const BindParam& b, std::shared_ptr<Env>& env, bool block);

}  // namespace rakupp
