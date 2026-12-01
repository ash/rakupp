// A user `multi infix:<op>` candidate over CORE operands joins the built-in
// operator's own dispatch: `multi infix:<+>(Cool $a, Str $b)` is narrower than
// the core `(\a, \b)` that `1 + "2"` meets, and answers it. Which candidates can
// be that is one test, asked by two: the interpreter, which arms the operator
// for its weighing (noteUserInfixCandidate, InterpreterBinding.cpp), and the
// compiler, which cannot weigh and refuses such a program
// (coreTypedMultiRefusal, codegen/Operators.cpp).
#pragma once
#include "Ast.h"
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rakupp {

bool isKnownTypeName(std::string_view n);   // (Interpreter.h)

// The operators whose built-in candidates are modelled, and whether the
// operator is a string one
inline bool userInfixModelledOp(const std::string& op, bool& stringOp) {
    static const std::unordered_map<std::string, bool> kOps = {
        {"+", false}, {"-", false}, {"*", false}, {"/", false}, {"%", false}, {"**", false},
        {"==", false}, {"!=", false}, {"<", false}, {">", false}, {"<=", false}, {">=", false},
        {"<=>", false}, {"div", false}, {"mod", false},
        {"~", true}, {"eq", true}, {"ne", true}, {"lt", true}, {"gt", true}, {"le", true}, {"ge", true}, {"leg", true},
        // …and the names `*` `/` `-` `<=` `>=` `!=` also go by (uniOpWritten)
        {"\xC3\x97", false}, {"\xC3\xB7", false}, {"\xE2\x88\x92", false},
        {"\xE2\x89\xA4", false}, {"\xE2\x89\xA5", false}, {"\xE2\x89\xA0", false}};
    auto it = kOps.find(op);
    if (it == kOps.end()) return false;
    stringOp = it->second;
    return true;
}

inline bool userInfixCoreType(const std::string& t) {
    return t == "Int" || t == "UInt" || t == "Num" || t == "Rat" || t == "FatRat" || t == "Str" ||
           t == "Bool" || t == "Complex";
}

// The two positional parameters a binary candidate dispatches on, or false
// when it has some other shape (a slurpy, an optional, a named it requires…).
inline bool userInfixParams(const std::vector<Param>* params, const Param*& a, const Param*& b) {
    if (!params) return false;
    const Param* ps[2] = {nullptr, nullptr};
    int n = 0;
    for (auto& p : *params) {
        if (p.invocant) continue;
        if (p.named) { if (p.required) return false; continue; }
        if (p.pastDoubleSemi || p.slurpy || p.optional || p.defaultVal || p.subSig || p.coerce ||
            p.typeCapture || p.sigil != '$' || n == 2)
            return false;
        ps[n++] = &p;
    }
    if (n != 2) return false;
    a = ps[0]; b = ps[1];
    return true;
}

// How a type a candidate's parameter names stands against a core operand:
// Core for a concrete core type or a subset of one; Other where no core
// operand can be narrower than the built-in's own candidate (a broad type, a
// declared class); Undeclared for a name nothing has declared YET — the sub
// is hoisted above the `subset P of Int` or the `class Pt` its parameter
// names, so it may turn out to be either. `t` is left at the name decided on.
// `baseOf(name)` is a subset's base type, or "" for none; `isClass(name)`
// whether the program declares a class of that name.
enum class InfixParamKind { Core, Other, Undeclared };
template <class BaseOf, class IsClass>
InfixParamKind userInfixTypeKindOf(std::string& t, const BaseOf& baseOf, const IsClass& isClass) {
    for (int guard = 0; guard < 16; guard++) {
        std::string b = baseOf(t);
        if (b.empty()) break;
        t = std::move(b);
    }
    if (userInfixCoreType(t)) return InfixParamKind::Core;
    static const std::set<std::string> kBroad = {   // (not Any, Cool, Numeric…: mixed core operands meet the built-in at (Any, Any), which those are narrower than)
        "Positional", "Associative",
        "Callable", "Code", "Iterable", "Junction", "List", "Array", "Hash", "Seq", "Range"};
    if (t.empty() || kBroad.count(t) || isClass(t)) return InfixParamKind::Other;
    return isKnownTypeName(t) ? InfixParamKind::Core : InfixParamKind::Undeclared;
}

} // namespace rakupp
