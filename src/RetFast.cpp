// checkRetType's shortcut for a return type that is a PARENT type or a role of
// the core values: `--> Map:D` returning a Hash, `--> Numeric` an Int,
// `--> Positional` an Array, `--> Cool`, `--> Any`.
//
// The shortcut took only the value's own type (`--> Hash`, `--> Int`), so any
// other name went through the full check on every return: the type's name
// qualified against the package, resolved as an alias, looked up as a class, a
// subset, a known type, a native type and a constant, before the matcher was
// asked. That was 300 to 480 ns a call. Math::NIntegrate declares `--> Map:D`
// on its variable transformers, its bounds and its lengths, and pays it a dozen
// times for every point it evaluates.
//
// What the shortcut may accept is decided by asking the matcher the full check
// asks, typeOrSubsetMatches, about one plain value of each kind, once per
// symbol generation (a class, a subset or an augment declared later starts a
// new one). It may then accept a plain value of a kind the matcher said yes to;
// whether a plain value of a kind matches a type depends on nothing but the
// kind. Everything else, every refusal included, still takes the full check.
#include "InterpreterParts.h"

namespace rakupp {

// The plain values: no tag (an allomorph, a Map, an Instant, a native or typed
// array), no enum. One bit each in retFastMask; 0 is "none of them".
enum : unsigned { PK_NONE, PK_STR, PK_INT, PK_NUM, PK_RAT, PK_BOOL, PK_HASH, PK_ARRAY, PK_LIST, PK_COUNT };

unsigned Interpreter::retFastPlainKind(const Value& v) {
    switch (v.t) {
        case VT::Str:  return v.hashKind.empty() && v.enumName().empty() ? PK_STR : PK_NONE;
        case VT::Int:  return v.hashKind.empty() && v.enumName().empty() && v.enumType().empty() ? PK_INT : PK_NONE;
        case VT::Num:  return v.hashKind.empty() ? PK_NUM : PK_NONE;
        case VT::Rat:  return v.hashKind.empty() && !v.fatRat() ? PK_RAT : PK_NONE;
        case VT::Bool: return v.hashKind.empty() && v.enumName().empty() ? PK_BOOL : PK_NONE;
        case VT::Hash: return v.hashKind.empty() && v.hash() && !v.objKeyed && v.ofType().empty() ? PK_HASH : PK_NONE;
        case VT::Array:
            if (!v.hashKind.empty() || !v.enumName().empty() || !v.enumType().empty() || !v.ofType().empty()) return PK_NONE;
            return !v.isList ? PK_ARRAY : v.s.empty() ? PK_LIST : PK_NONE;
        default:       return PK_NONE;
    }
}

// 3 | 10 << 3 with retFastMask set, when `base` is a type the full check would
// ask the matcher about and some plain value matches it; 0 otherwise (the
// full check every time).
unsigned Interpreter::retFastParent(const Callable& c, const std::string& base) {
    // what the full check treats otherwise: its own seven names, a subset, a
    // native, an alias or a package-qualified name, a type capture
    static const std::set<std::string> kRet = {"Int", "Num", "Rat", "Complex", "Str", "Bool", "Junction"};
    if (kRet.count(base) || subsets_.count(base) || !isKnownTypeName(base) || isNativeTypeName(base) ||
        resolveClassAlias(qualifyDeclType(base, c.ci().pkg)) != base)
        return 0;
    if (c.ci().params)
        for (auto& p : *c.ci().params)
            if (p.typeCapture && (p.captureName == base || p.type == base)) return 0;
    Value list = Value::array(); list.isList = true;
    const Value sample[PK_COUNT] = {
        Value::any(), Value::str("x"), Value::integer(1), Value::number(0.5), Value::rat(BigInt(1), BigInt(2)),
        Value::boolean(true), Value::makeHash(), Value::array(), list};
    unsigned mask = 0;
    for (unsigned k = PK_STR; k < PK_COUNT; k++)
        if (retFastPlainKind(sample[k]) == k && typeOrSubsetMatches(sample[k], base)) mask |= 1u << k;
    if (!mask) return 0;
    c.ci().retFastMask = (uint16_t)mask;
    return 3 | 10u << 3;
}

} // namespace rakupp
