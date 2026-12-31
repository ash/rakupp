#pragma once
// SupplySteps.h — Supply combinators written once, as steps that take one
// value at a time (SupplySteps.cpp). A live Supply (a Supplier's, or a
// kind-based one such as Supply.interval) runs them as it emits; a Supply made
// from a list runs the same steps over its values. Before they were shared,
// a live Supply had no `min`, `rotor` or `sort` at all and fell through to
// the methods of a plain Hash.
#include "Value.h"
#include <string_view>

namespace rakupp {
class Interpreter;
struct RakuError;

// Whether `$supply.m(|args)` is one of these steps.
bool supplyStepOp(std::string_view m, const ValueList& args);
// The step for a transform chain: {op, arg, args, the adverbs, state}.
Value makeSupplyStep(std::string_view m, const ValueList& args);
// Whether a chain step of this op is run here, not by applyTapChain itself.
bool supplyStepKnown(std::string_view op);
// One value through the step; `complete` when the step wants nothing more.
void supplyStepValue(Interpreter& I, Value& step, const Value& v, ValueList& next, bool& complete);
// The source is done: what the step held back.
void supplyStepFlush(Interpreter& I, Value& step, ValueList& next);
// Whether a list-made Supply runs `$supply.m(|args)` as a step over its values
// (`srcQuit`: it quits after them, and a method of the list would not know).
bool supplyListRuns(std::string_view m, const ValueList& args, bool srcQuit);
// A list-made Supply of what came before `e`, which it quits with.
Value supplyQuitWith(Interpreter& I, ValueList values, const RakuError& e);
// A &by: a key with one parameter, a comparison with two.
long long supplyByArity(const Value& c);

} // namespace rakupp
