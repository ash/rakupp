// What finding a place runs (HeldPlaces.cpp): for the interpreter, which holds
// those values while an operation runs, and for the code generator, which takes
// them into locals first.
#pragma once
#include <vector>
#include "Ast.h"

namespace rakupp {
// The nodes to evaluate once on the way to the place `e` names, in order: keys
// that run code, and the calls the way starts from. `ownKey`: its own as well.
// (`grows`: the container a subscript straight on it makes of an undefined answer.)
struct PlaceNode { Expr* e = nullptr; bool key = false; char grows = 0; };
// (A handful at most, as a rule: those take no allocation.)
struct PlaceNodes {
    PlaceNode few[6];
    std::vector<PlaceNode> rest;
    size_t n = 0;
    void push_back(const PlaceNode& p) { if (n < 6) few[n] = p; else rest.push_back(p); n++; }
    const PlaceNode& operator[](size_t i) const { return i < 6 ? few[i] : rest[i - 6]; }
};
void placeNodes(Expr* e, bool ownKey, PlaceNodes& out);
// Does it name a Scalar, which holds a container it vivifies as an item? (InterpreterCore.cpp)
bool scalarSlotExpr(const Expr* e);
// Can evaluating it twice be told from evaluating it once?
bool quietExpr(const Expr* e);
// Is there any node to hold? 1 on the way, 2 its own key. `calls` counts the invocant of a
// method call (`$o.me.y`) as well, which only some operations read twice.
int placeRuns(const Expr* e, bool calls);
}  // namespace rakupp
