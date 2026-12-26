// CompiledAttrs.cpp — `$!x` in natively compiled code: what Codegen's attribute
// reads, assignments and attributive parameters call.
#include "InterpreterParts.h"
#include "AttrLayout.h"

#include <cstring>

namespace rakupp {

extern std::atomic<int> g_attrInitWatchers;   // InterpreterOperators.cpp: construction is noting
void noteAttrInit(const ObjectData* od, const Value* slot);   // …the attribute slots it writes

// Attribute access on `self` for native codegen ($!x / $.x inside a method).
// `owner` is the class whose method says it: where two classes of the object's
// chain declare the name, each one's methods reach their own (ownAttrIn).
// Every other object pays the test of one flag, so the key is made out of line.
static inline bool rtAttrShared(const ObjectData* od, const char* owner) {
    return RAKUPP_UNLIKELY(od->cls && (unsigned char)od->cls->shadowsAttrs > 1) && *owner && attrsShadowed(od->cls.get()) == 2;
}
RAKUPP_NOINLINE static std::string rtOwnAttrKey(const ObjectData* od, const std::string& name, const char* owner) {
    const bool twin = name.size() > 1 && std::strchr("@%&", name[0]);
    std::string buf;
    return ownAttrIn(od->cls.get(), owner, twin ? name[0] : '$', std::string_view(name).substr(twin), buf) ? buf : name;
}
Value rtAttrGet(const Value& self, const std::string& name, const char* owner) {
    if (self.t == VT::Object && self.obj()) {
        auto it = rtAttrShared(self.obj(), owner) ? self.obj()->attrs.find(rtOwnAttrKey(self.obj(), name, owner)) : self.obj()->attrs.find(name);
        if (it != self.obj()->attrs.end()) return it->second;
    }
    return Value::any();
}
Value& rtAttrRef(Value& self, const std::string& name, const char* owner) {
    if (self.t != VT::Object || !self.obj()) { // shouldn't happen; keep it safe
        self = Value::object(makePayload<ObjectData>());
    }
    Value& slot = rtAttrShared(self.obj(), owner) ? self.obj()->attrs[rtOwnAttrKey(self.obj(), name, owner)] : self.obj()->attrs[name];
    // (a write while the object is constructed counts for `is required`)
    if (g_attrInitWatchers.load(std::memory_order_relaxed)) noteAttrInit(self.obj(), &slot);
    return slot;
}

// An ATTRIBUTIVE parameter (`submethod BUILD(:$!type = Any)`) ASSIGNS to the
// attribute, so Nil resets it to the attribute's default the way `$x = Nil`
// already did for an ordinary container. The value's own class says what that
// default is: an untyped attribute goes back to Any, a typed one to its type.
// Any other value is assigned too, so the PARAMETER's readonly mark (every
// plain `$` parameter has one, and `method set($!x)` is one) stays behind.
// (The interpreter's binder and native code's rtAttrParam both use it.)
Value nilResetForAttrSlot(const Value& v, const Value& self, const std::string& an, const std::string& owner) {
    if (v.t != VT::Nil) { Value r = v; r.readonly = r.immutableBind = false; return r; }
    if (self.t == VT::Object && self.obj() && self.obj()->cls)
        if (const ClassAttr* at = Interpreter::attrDeclOf(self.obj()->cls.get(), '$', an, owner))
            if (nominalDeclType(at->type))
                return Value::typeObj(at->type);
    return Value::any();
}

// `$!x = Nil` in native code: Nil resets a `$` attribute as the interpreter's
// assignment does, where storing the Nil itself made `.x` answer Nil
Value rtAttrNil(const Value& self, const std::string& name, const char* owner, Value v) {
    return v.t == VT::Nil ? nilResetForAttrSlot(v, self, name, owner) : v;
}
Value rtAttrStore(Interpreter& I, const Value& self, const std::string& name, const char* owner, Value v, int fast) {
    if (rtTypedFast(v, fast)) return v;
    const bool wasNil = v.t == VT::Nil;
    Value av = nilResetForAttrSlot(v, self, name, owner);
    I.checkAttrParamStore(av, self, name, wasNil, owner);
    return av;
}

// A natively compiled routine's attributive parameter (`submethod
// BUILD(:$!t)`, `method set($!x)`, `*%!opts`), bound as the interpreter's
// binder binds one: a passed value, or the parameter's default, is assigned
// to the attribute (an `@`/`%` one coerced, a `$` one Nil-reset, then
// type-checked). A named one with nothing passed leaves the slot as it is
// but has still initialized it, for the `is required` check under way.
void rtAttrParam(Interpreter& I, const Value& self, const std::string& pname, const char* owner, const Value& v, bool passed) {
    if (self.t != VT::Object || !self.obj()) return;
    if (!passed) {
        if (g_attrInitWatchers.load(std::memory_order_relaxed)) I.attrParamRef(self.obj(), pname, owner);
        // (…and what it is given is Any, which a typed one refuses)
        if (pname[0] == '$') { Value none = Value::any(); I.checkAttrParamStore(none, self, pname.substr(2), false, owner); }
        return;
    }
    const std::string bare = pname.substr(2);
    Value av = v;
    if (pname[0] == '@') av = coerceArray(av);
    else if (pname[0] == '%') av = coerceHash(av);
    else av = nilResetForAttrSlot(av, self, bare, owner);
    I.checkAttrParamStore(av, self, bare, v.t == VT::Nil, owner);
    I.attrParamRef(self.obj(), pname, owner) = std::move(av);
}

}  // namespace rakupp
