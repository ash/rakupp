// An assignment answers its CONTAINER, read when it is used: from `my $n = 1`,
// `($n += 2) * ($n += 2)` is 5 * 5. The interpreter reads such an operand again
// through its target once the later operands have run (rereadAssigned in
// InterpreterCore.cpp); these build the same thing for the C++ backend. Free
// functions, kept apart from Codegen.cpp, which is at its size ceiling
// (tools/source-helpers/budget.txt).
#include "../Ast.h"
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace rakupp {

Expr* assignRereadTarget(Expr* e);   // InterpreterCore.cpp: the target, or null

// A method that takes values out of a Seq and neither answers the Seq itself
// nor hands it to the program: `$t.words.elems` reads a Seq nobody else can, so
// the call that made it gives it no read-once mark (rtCallMethodTemp). Not
// `cache`, `list`, `Seq`, `eager`, `flat`, `item`: what they answer may be it.
bool codegenOnlyReads(const std::string& m) {
    static const std::set<std::string> names = {
        "elems", "end", "sum", "min", "max", "join", "head", "tail", "first", "sort", "map", "grep",
        "reverse", "unique", "squish", "keys", "values", "kv", "pairs", "antipairs", "skip", "pick", "roll",
        "reduce", "classify", "categorize", "Set", "Bag", "Mix", "Hash", "Array", "Bool", "Str", "gist", "Int", "Numeric"};
    return names.count(m) > 0;
}

// `$x = …` / `$x op= …` / `$x .= m`: an operand that answers a container
bool assignOperand(const Expr* e) {
    if (e->kind == NK::Assign) {
        auto* a = static_cast<const Assign*>(e);
        return a->op != ":=" && a->op != "::=";
    }
    return e->kind == NK::MethodCall && static_cast<const MethodCall*>(e)->mutate;
}

// An infix that takes both operands eagerly, with an assignment on the left.
// The short-circuits, the thunky `xx` and `ff`, the smartmatch and container
// identity keep their own handling.
bool rereadInfix(const std::string& op, const Expr* lhs) {
    static const std::set<std::string> kEager = {
        "+", "-", "*", "/", "%", "**", "div", "mod", "gcd", "lcm", "~", "x",
        "==", "!=", "<", ">", "<=", ">=", "<=>", "cmp", "leg", "eq", "ne", "lt", "gt", "le", "ge",
        "max", "min", "eqv", "===", "before", "after",
        "+&", "+|", "+^", "+<", "+>", "~&", "~|", "~^"};
    return kEager.count(op) && assignOperand(lhs);
}

// `var = <target read again>`, unless the value is a native's (no container)
static std::string rereadInto(const std::string& var, Expr* e, const std::function<std::string(Expr*)>& read) {
    Expr* t = assignRereadTarget(e);
    return t ? " if (!" + var + ".natBits()) " + var + " = (" + read(t) + ");" : "";
}

// `L op R` with an assignment L: L into a local, R into another, L read again
// through its target, then `applied` — the operator over `__rl` and `__rr`.
// The two locals also fix the order, which C++ leaves open between arguments.
std::string rereadOperands(Expr* lhs, const std::string& lc, const std::string& rc,
                           const std::function<std::string(Expr*)>& read, const std::string& applied) {
    return "([&]()->Value{ Value __rl = (" + lc + "); Value __rr = (" + rc + ");" +
           rereadInto("__rl", lhs, read) + " return " + applied + "; }())";
}

// `code` builds a list from `items` in order: a ValueList when `vl`, else a
// Value holding the array. Each item before the last that is an assignment is
// read again where it sits, once every item has run. A slip moves the positions
// after it, so nothing from the first slip on is touched.
std::string rereadItems(const std::vector<ExprPtr>& items, const std::string& code, bool vl,
                        const std::function<std::string(Expr*)>& read) {
    std::string fix;
    for (size_t i = 0; i + 1 < items.size(); i++) {
        Expr* e = items[i].get();
        if (e->kind == NK::Unary && static_cast<Unary*>(e)->op == "|") break;
        if (!assignOperand(e) || !assignRereadTarget(e)) continue;
        const std::string k = std::to_string(i);
        fix += vl ? rereadInto("__l[" + k + "]", e, read)
                  : " if (__l.arr() && __l.arr()->size() > " + k + ")" + rereadInto("(*__l.arr())[" + k + "]", e, read);
    }
    if (fix.empty()) return code;
    return std::string("([&]()->") + (vl ? "ValueList" : "Value") + "{ auto __l = " + code + ";" + fix + " return __l; }())";
}

// An array composer `[a, b]` composes each item as it is evaluated. When an
// item before the last is an assignment, every item's code is held in a local
// in `pre` (which runs before the composing) and the held assignments are read
// again once the last has run; the composer then takes the locals.
std::string rereadHold(const std::vector<ExprPtr>& items, size_t i, const std::string& code, std::string& pre,
                       const std::function<std::string(Expr*)>& read) {
    bool needed = false;
    for (size_t k = 0; k + 1 < items.size(); k++)
        if (assignOperand(items[k].get()) && assignRereadTarget(items[k].get())) needed = true;
    if (!needed) return code;
    const std::string h = "__h" + std::to_string(i);
    pre += " Value " + h + " = (" + code + ");";
    if (i + 1 == items.size())
        for (size_t k = 0; k + 1 < items.size(); k++)
            if (assignOperand(items[k].get())) pre += rereadInto("__h" + std::to_string(k), items[k].get(), read);
    return h;
}

}  // namespace rakupp
