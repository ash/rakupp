// A native array as an argument of a NativeCall sub.
//
// `my num64 @a` given for an `array[num64]` parameter is its elements side by
// side, and what C writes there is in the array afterwards, for every variable
// that holds it. callNative had no arm for an Array, so the integer one passed
// the NUMBER OF ELEMENTS as the address, and `memcmp(@a, @a, 2)` read from
// address 2. A list given to a `CArray`, `Blob` or `Pointer` parameter went the
// same way; that is refused here, as Rakudo refuses it.
//
// A full-width array that is packed (PackedArr) keeps its elements just so, and C
// gets the words themselves: no copy, and good for as long as the array is and
// nobody makes it longer. Any other keeps a Value per element. C gets a copy at
// the element's width, and what it changed there goes back into the elements,
// not through the call's argument expressions: they are what every copy of the
// array shares.
#include "InterpreterParts.h"

namespace rakupp {

// What a value is to C: its representation, and its type's name
std::pair<std::string, std::string> nativeReprOf(Interpreter& I, const Value& v) {
    if (isJunction(v)) return {"P6opaque", "Junction"};
    std::string repr = "P6opaque", name;
    if (v.t == VT::Object && v.obj() && v.obj()->cls && !v.obj()->cls->repr.empty()) repr = v.obj()->cls->repr;
    else if (v.hashKind == "Buf" || v.hashKind == "Blob") repr = "VMArray";
    else if (v.hashKind == "CArray") repr = "CArray";
    else if (v.hashKind == "Pointer") repr = "CPointer";
    else if (!I.nativeElemTypeOf(v).empty()) repr = v.shape() ? "MultiDimArray" : "VMArray";
    try { name = I.methodCall(v, "^name", {}).toStr(); } catch (...) { name = v.typeName(); }
    return {repr, name};
}

void NcArrayArgs::refuse(size_t i, const std::string& base) {
    const auto [repr, name] = nativeReprOf(I, args[i]);
    const std::string arg = "Native call expected argument " + std::to_string(i + 1);
    if (repr == "VMArray" && base != "CArray" && base != "Pointer")   // (it is one, of another kind)
        throw RakuError{Value::typeObj("X::AdHoc"), arg + " to be a " + base + ", but got " + name};
    throw RakuError{Value::typeObj("X::AdHoc"),
        arg + " with " + (base == "CArray" ? "CArray" : base == "Pointer" ? "CPointer" : "VMArray") +
        " representation, but got a " + repr + " (" + name + ")"};
}

// `base` is the parameter's type without its brackets, `array` of `array[num64]`;
// `sigil`: the parameter is an `@a`. True: argument i goes to C as the address `at`.
bool NcArrayArgs::take(size_t i, const std::string& base, bool sigil, void*& at) {
    const Value& v = args[i];
    const bool list = v.t == VT::Array || v.t == VT::Range;
    const bool arr = sigil || base == "array";
    if (!list) {
        if (arr && isDefined(v) && v.hashKind != "Blob" && v.hashKind != "Buf" && v.hashKind != "utf8") refuse(i, base);
        return false;
    }
    if (arr) {
        const std::string et = v.shape() ? std::string() : I.nativeElemTypeOf(v);
        if (et.empty() || et == "str") refuse(i, base);
        at = address(i, et);
        return true;
    }
    const bool sized = (base.rfind("blob", 0) == 0 || base.rfind("buf", 0) == 0) && isdigit((unsigned char)base.back());   // (`blob8`, `buf16`)
    if (sized || base == "CArray" || base == "Pointer" || base == "Blob" || base == "Buf" || base == "utf8") refuse(i, base);
    return false;
}

void* NcArrayArgs::address(size_t i, std::string et) {
    const Value& v = args[i];
    const bool live = v.packedLive();
    const void* body = live ? (const void*)v.packed() : (const void*)v.arr();
    for (auto& a : given) if (a.body == body) return live ? (void*)v.packed()->w.data() : (void*)a.buf.data();
    bool sgn, flt;
    if (!ncScalarWidth(et, sgn, flt)) et = "int64";   // (atomicint)
    given.push_back({body, i, et, Interpreter::ncElemSize(et), live, {}, {}});
    if (live) return v.packed()->w.data();
    Given& a = given.back();
    const ValueList& els = *v.arr();
    a.buf.resize((els.size() * (size_t)a.width + 7) / 8);
    for (size_t k = 0; k < els.size(); k++)
        Interpreter::ncWriteElem((long long)(uintptr_t)a.buf.data(), et, (long long)k, I.deproxy(els[k]));
    a.sent = a.buf;
    return a.buf.data();
}

// After the call: what C changed in a copy. An array that C had the words of has
// it already, unless a callback asked it for Values meanwhile. Those were made
// from the words, so what C wrote after that is still to be stored.
void NcArrayArgs::back() {
    for (auto& a : given) {
        const Value& v = args[a.arg];
        if (a.words && v.packedLive()) continue;
        ValueList& els = *v.arr();
        const char* got = a.words ? (const char*)v.packed()->w.data() : (const char*)a.buf.data();
        const char* was = (const char*)a.sent.data();
        const size_t w = (size_t)a.width;
        const size_t n = std::min(els.size(), a.words ? v.packed()->w.size() : a.buf.size() * 8 / w);
        for (size_t k = 0; k < n; k++) {
            if (!a.words && std::memcmp(got + k * w, was + k * w, w) == 0) continue;
            Value nv = Interpreter::ncReadElem((long long)(uintptr_t)got, a.et, (long long)k);
            if (els[k].t == VT::Hash && els[k].hashKind == "Proxy") I.proxyStore(Value(els[k]), nv);   // (a bound element)
            else els[k] = std::move(nv);
        }
    }
}

} // namespace rakupp
