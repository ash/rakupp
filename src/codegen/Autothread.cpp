// Which positional parameters of a compiled routine take a Junction argument
// apart (Codegen: the rtAutothread prologue of a sub, a lexical sub, a block).
//
// The interpreter autothreads a call in callCallable: a Junction handed to a
// parameter that does not take it whole runs the routine once per eigenstate
// and answers a junction of the results. A natively compiled routine is a C++
// function the interpreter's call path never sees, so `sub f($v) { … }` got
// the junction itself — Cro's `sub extract($v --> Nil) { @c.push($v) }`,
// called with a parameter's `all(…)` constraints, pushed the junction, and no
// route with a literal segment ever matched. The rule is callCallable's: a
// parameter typed Mu or Junction, a native, a slurpy and (in a block, where an
// untyped parameter is Mu) an untyped one take the junction whole.
#include "../Ast.h"
#include <cstdint>
#include <string>
#include <vector>

namespace rakupp {

bool isNativeTypeName(const std::string& n);

// Does this parameter take a Junction argument whole (no autothreading)?
// The --target=js backend asks the same question of every parameter, named
// ones included (Js.cpp, its autothread prologue).
bool takesJunctionWhole(const Param& p, bool block) {
    return p.slurpy || p.type == "Mu" || p.type == "Junction" || isNativeTypeName(p.type) ||
           (p.type.empty() && block);
}

// "" when no parameter autothreads, else the bit mask of the positional
// parameters that do, as a C++ literal
std::string autothreadMask(const std::vector<Param>& ps, bool block) {
    uint64_t mask = 0;
    unsigned pos = 0;
    for (const Param& p : ps) {
        if (p.named || p.invocant) continue;
        if (p.slurpy || pos >= 64) break;
        if (!takesJunctionWhole(p, block)) mask |= uint64_t(1) << pos;
        pos++;
    }
    return mask ? std::to_string(mask) + "ULL" : std::string();
}

// A multi threads the DISPATCH: each eigenstate picks its own candidate
// (`f(1|"x")` beside `multi f(Int)` and `multi f(Str)`). "" when some candidate
// takes every junction whole, else the statement that does it.
std::string multiAutothread(const std::vector<SubDecl*>& cands, const std::string& fn) {
    uint64_t mask = 0, whole = 0;
    for (const SubDecl* c : cands) {
        unsigned pos = 0;
        for (const Param& p : c->params) {
            if (p.named || p.invocant) continue;
            if (pos >= 64) break;
            if (p.slurpy) { whole |= ~uint64_t(0) << pos; break; }
            (takesJunctionWhole(p, false) && !isNativeTypeName(p.type) ? whole : mask) |= uint64_t(1) << pos;
            pos++;
        }
    }
    mask &= ~whole;
    if (!mask) return std::string();
    const std::string m = std::to_string(mask) + "ULL";
    return "if (rtJunctionArg(__a, " + m + ")) return rtAutothread(__a, " + m +
           ", [&](ValueList& __t) { return " + fn + "(__t); }); ";
}

// An untyped `@`, `%` or `&` parameter is a guard too: without one, the `@n` of
// `multi method m(@n)` took `.m(5)` from the `Int $n` declared after it.
std::string multiSigilGuard(const Param& p, const std::string& arg) {
    if (!p.type.empty() || (p.sigil != '@' && p.sigil != '%' && p.sigil != '&')) return std::string();
    return " && rtSigilFits(" + arg + ", '" + std::string(1, p.sigil) + "')";
}

// Could this candidate's guard let a junction by? The threading goes in front
// of the first that could, so a call the typed ones take pays nothing for it.
bool multiCandLoose(const SubDecl& c) {
    for (const Param& p : c.params)
        if (!p.named && !p.litVal && p.type != "Int" && p.type != "Str" && p.type != "Num" && p.type != "Rat" && p.type != "Bool")
            return true;
    return false;
}

} // namespace rakupp
