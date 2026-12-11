// An element of a NativeCall CArray, as a container.
//
// `$c[$i]` on a CArray names a place in native memory. Reading it and
// `$c[$i] = v` each had their own arm (evalIndex, evalAssignInner), and
// nothing else knew the place: lvalue() answered the variable itself for
// index 0, or replaced the handle with a fresh Array, so `$c[$i] += 1` and
// `$c[$i]++` stored nowhere, or died turning the whole array into a number.
//
// lvalue() now asks ncElemPlace, which answers a Proxy onto the element: its
// FETCH reads the native memory and its STORE writes it. Everything that
// takes a container and already knows a Proxy (`op=`, `++`, `.=`, a bind, an
// `is rw` parameter, a list assignment) reaches the element through it, for a
// byte-backed array, a live handle and a struct's member alike.
//
// What must stay true: the Proxy finds the array through itself (a copy of
// the handle, or of the byte-backed Value, whose bytes every copy shares), so
// it is good for as long as anything holds it. The array is grown to the
// element BEFORE the copy is taken, through the variable's own slot: a copy
// that grew would grow alone.
#include "InterpreterParts.h"

namespace rakupp {

namespace {

const ProxyKey& kNcArr() { static const ProxyKey k("nc-arr"); return k; }
const ProxyKey& kNcIdx() { static const ProxyKey k("nc-idx"); return k; }

// The array and the index an element Proxy was built over.
bool ncProxyParts(const Value& proxy, Value*& arr, long long& idx) {
    if (proxy.t != VT::Hash || !proxy.hash()) return false;
    ValueHash& h = *proxy.hash();
    arr = const_cast<Value*>(h.findPre(kNcArr().s, kNcArr().h));
    const Value* i = h.findPre(kNcIdx().s, kNcIdx().h);
    if (!arr || !i) return false;
    idx = i->i;
    return true;
}

// The element type of a CArray of either kind, and the address of a live one.
std::string ncOfType(const Value& arr, long long* addr = nullptr) {
    if (arr.t == VT::Str) return arr.enumName().empty() ? std::string("int64") : arr.enumName().str();
    ValueHash& h = *arr.hash();
    if (addr) { auto ai = h.find("addr"); *addr = ai != h.end() ? ai->second.toInt() : 0; }
    auto oi = h.find("of");
    return oi != h.end() ? oi->second.toStr() : std::string("int64");
}

// What a native element takes through its container. Rakudo hands out a
// native reference there (IntPosRef, NumPosRef), and a store through one
// unboxes: an integer element takes an Int that fits 64 bits (signed for a
// signed element; an unsigned one takes no negative bigint), a num element
// takes a Num, and anything else dies. What fits is then cut to the element's
// width. (`$c[$i] = 1.5` is ASSIGN-POS, which coerces: that arm is
// evalAssignInner's, and is not this one.)
Value ncUnboxFor(const std::string& of, const Value& v) {
    bool sgn, flt;
    if (!ncScalarWidth(of, sgn, flt)) return v;   // a Str, a pointer, a struct: stored as `=` stores it
    const char* what = flt ? "number" : "integer";
    if (v.t == VT::Type || v.t == VT::Any || v.t == VT::Nil)
        throw RakuError{Value::typeObj("X::AdHoc"),
            "Cannot unbox a type object (" + v.typeName() + ") to " + (flt ? "num" : "int") + "."};
    if (flt ? v.t == VT::Num : (v.t == VT::Int || v.t == VT::Bool)) {
        if (v.t != VT::Int || !v.big()) return v;
        if (!sgn && v.big()->sign < 0)
            throw RakuError{Value::typeObj("X::AdHoc"), "Cannot unbox negative bigint into native unsigned integer"};
        if (v.big()->bitLength() > (sgn ? 63 : 64))
            throw RakuError{Value::typeObj("X::AdHoc"),
                "Cannot unbox " + std::to_string(v.big()->bitLength()) +
                " bit wide bigint into native integer. Did you mix int and Int or literals?"};
        return Value::integer((long long)v.big()->toU64Wrap());   // (a uint64 past 2**63: its bits)
    }
    throw RakuError{Value::typeObj("X::AdHoc"),
        std::string("This type cannot unbox to a native ") + what + ": P6opaque, " + v.typeName()};
}

// The store itself, as `=` makes it: the value becomes the element's type.
void ncStoreAt(Interpreter& I, Value& arr, long long i, const Value& v) {
    if (arr.t == VT::Str) { I.ncLocalAssign(arr, i, v); return; }   // (in range: ncElemPlace grew it)
    long long addr = 0;
    const std::string of = ncOfType(arr, &addr);
    Interpreter::ncWriteElem(addr, of, i, v);
}

// FETCH and STORE of every element Proxy, built once: they find the element
// through the Proxy, which deproxy hands FETCH and proxyStore hands a
// two-parameter STORE (the shape cellProxyFetch and cellProxyStore have).
const Value& ncElemFetch() {
    static const Value k = [] {
        Value f; f.t = VT::Code; f.setCode(makePayload<Callable>());
        f.code()->ciM().builtin = [](Interpreter& I, ValueList& a) -> Value {
            Value* arr; long long i;
            return !a.empty() && ncProxyParts(a[0], arr, i) ? I.ncElemAt(*arr, i) : Value::any();
        };
        return f;
    }();
    return k;
}
const Value& ncElemStore() {
    static const Value k = [] {
        Value st; st.t = VT::Code; st.setCode(makePayload<Callable>());
        static const std::vector<Param> kTwo(2);
        st.code()->ciM().params = &kTwo;
        st.code()->ciM().builtin = [](Interpreter& I, ValueList& a) -> Value {
            Value* arr; long long i;
            if (a.size() < 2 || !ncProxyParts(a[0], arr, i)) return a.empty() ? Value::any() : a.back();
            ncStoreAt(I, *arr, i, ncUnboxFor(ncOfType(*arr), a[1]));
            return I.ncElemAt(*arr, i);   // what the element holds now: a narrow one wrapped
        };
        return st;
    }();
    return k;
}

// The Proxy onto element `i` of `arr`. `owner` is what owns the memory when
// the array itself does not (a struct, for a field of it): kept with the
// Proxy, so a bound field outlives the variable the struct was in.
Value ncProxyOnto(Value arr, long long i, const Value* owner) {
    Value place = Value::makeHash(); place.hashKind = proxyKind();
    ValueHash& h = *place.hash();
    h.addFresh(kNcArr().s, kNcArr().h, std::move(arr));
    h.addFresh(kNcIdx().s, kNcIdx().h, Value::integer(i));
    h.addFresh(proxyKeyFetch().s, proxyKeyFetch().h, ncElemFetch());
    h.addFresh(proxyKeyStore().s, proxyKeyStore().h, ncElemStore());
    if (owner) { static const ProxyKey k("nc-owner"); h.addFresh(k.s, k.h, *owner); }
    return place;
}

// A place is handed out in a one-element list that lastLvalueElemArr names.
// A caller that runs code before it stores keeps the list (ElemHome), and the
// next place then gets a list of its own; a list nobody kept is used again
// where it is, so a pointer handed out earlier never dangles.
Value* ncHeld(Interpreter& I, Value place) {
    static thread_local Value hold;
    if (hold.t != VT::Array || !hold.arr() || !hold.payloadUnique()) hold = Value::array();
    if (hold.arr()->empty()) hold.arr()->push_back(std::move(place));
    else (*hold.arr())[0] = std::move(place);
    I.tctx().lastLvalueElemIdx = 0; I.tctx().lastLvalueElemArr = &*hold.arr();
    return &(*hold.arr())[0];
}

} // namespace

// Write `val` at addr[index] of type ofType. A NUMBER slot takes a number:
// what is not one of its kind already, ncElemNumber converts or refuses. Only
// a POINTER slot (ncScalarWidth answers 0: `CArray[Str]`, an opaque field)
// takes a Str's address; a CArray[int32] did too, and read "12" as 1073735688.
void Interpreter::ncWriteElem(long long addr, const std::string& ofType, long long index, const Value& v0) {
    if (!addr) return;
    bool sgn, isFlt; int w = ncScalarWidth(ofType, sgn, isFlt);
    Value conv;
    const Value& val = !w || (isFlt ? v0.t == VT::Num : v0.t == VT::Int && !v0.big()) ? v0
                     : (conv = liveTarget()->ncElemNumber(v0, sgn, isFlt));
    if (w == 0) w = (int)sizeof(void*);
    char* base = (char*)(intptr_t)addr + index * w;
    if (isFlt) {
        if (w == 4) { float x = (float)val.toNum(); std::memcpy(base, &x, 4); }
        else        { double x = val.toNum();       std::memcpy(base, &x, 8); }
        return;
    }
    // a byte-backed CArray/Buf value stores the ADDRESS of its bytes — through
    // ncRawAddr, which promotes and RETAINS the storage: `$out[0] =
    // CArray[uint8].new(…)` inside an OpenSSL ALPN callback must outlive the
    // statement that wrote it, since the library reads the protocol name after
    // the callback returns
    long long v = val.t == VT::Object || val.t == VT::Hash ? Interpreter::ncRawAddr(val)
                : val.t == VT::Str && (val.hashKind == "CArray" || val.hashKind == "Buf" || val.hashKind == "Blob")
                    ? Interpreter::ncRawAddr(val)
                : val.t == VT::Str ? (long long)(uintptr_t)val.s.c_str() : val.toInt();
    switch (w) {
        case 1: { int8_t  x = (int8_t)v;  std::memcpy(base, &x, 1); break; }
        case 2: { int16_t x = (int16_t)v; std::memcpy(base, &x, 2); break; }
        case 4: { int32_t x = (int32_t)v; std::memcpy(base, &x, 4); break; }
        default:{ std::memcpy(base, &v, 8); break; }
    }
}

// `$c[$i]` read, for a CArray of either kind: evalIndex's answer.
Value Interpreter::ncElemAt(const Value& arr, long long i) {
    if (arr.t == VT::Str) return ncLocalAt(arr, i);
    long long addr = 0;
    const std::string of = ncOfType(arr, &addr);
    Value el = ncReadElem(addr, of, i);
    if (arr.hashKind == "CArray") el = ncClassElem(std::move(el), nullptr, of, i);
    if (ncIsPointerElem(of) && el.t == VT::Int) return ncMakeLiveCArray(of, (void*)(intptr_t)el.toInt());
    return el;
}

bool Interpreter::ncIsPlace(const Value& v) {
    Value* arr; long long i;
    return v.t == VT::Hash && v.hashKind == proxyKind() && ncProxyParts(v, arr, i);
}

// `$c[$i] = v`, when `$c[$i]` was named through ncElemPlace (a base the `=`
// arms of evalAssignInner do not take: `%h<c>[0] = v`, `$obj.a[0] = v`): the
// subscript's own assignment is ASSIGN-POS, which coerces where a store
// through the container unboxes. False for any other Proxy, with nothing done.
bool Interpreter::ncElemAssign(const Value& proxy, const Value& v) {
    Value* arr; long long i;
    if (!ncProxyParts(proxy, arr, i)) return false;
    ncStoreAt(*this, *arr, i, v);
    return true;
}

// The container `base[index]` names when `base` is a CArray (byte-backed, or
// a live CArray or Pointer handle); null for any other base, with nothing
// evaluated. `base` is the variable's own slot when there is one, which is
// what lets a byte-backed array grow to the element, as `=` grows it.
// `reach` is a caller on its way INTO the element (`$c[0].x = 1`): it gets
// what the element holds, a struct or a pointer being its own place.
Value* Interpreter::ncElemPlace(Value* base, Expr* index, bool reach) {
    if (!base || !index) return nullptr;
    const bool local = base->t == VT::Str && base->hashKind == "CArray";
    if (!local && !(base->t == VT::Hash && base->hash() && base->hash()->count("addr") &&
                    (base->hashKind == "CArray" || base->hashKind == "Pointer")))
        return nullptr;
    const std::string of = ncOfType(*base);
    // a live CArray[Str] has nowhere to keep the string a slot would point at
    // (see the `=` arm): left as it was
    if (!local && of == "Str") return nullptr;
    // the array is held before the subscript runs: `base` may be a hold that
    // the subscript's own code uses again (`$m.cols[$n.cols[0]++] += 1`)
    if (local) base->s.promote();   // (one buffer for every copy, however short)
    Value arr = *base;
    Value kv = subscriptKey(index);
    if (kv.t == VT::Code && kv.code() && kv.code()->ci().isWhateverCode)
        kv = whateverPos(kv, local ? (long long)(arr.s.size() / (size_t)ncElemSize(of)) : 0);
    const long long i = kv.toInt();
    if (i < 0) negIndexThrow(i);
    if (local) {
        // grown through the slot, when it still is the array that was named
        Value* slot = base->t == VT::Str && base->s.data() == arr.s.data() ? base : &arr;
        const size_t need = (size_t)(i + 1) * (size_t)ncElemSize(of);
        if (slot->s.size() < need && !reach) slot->s.resize(need, '\0');
        // …and what a Str or a struct slot points at is kept on the array
        bool sgn, flt;
        if (!ncScalarWidth(of, sgn, flt)) ncCArrayKeepInit(*slot);
        if (slot != &arr) arr = *slot;
    }
    return ncHeld(*this, reach ? ncElemAt(arr, i) : ncProxyOnto(std::move(arr), i, nullptr));
}

// A CStruct's members live in the struct's native memory, and the object's
// attribute table has no copy of them: lvalue() answered a slot of that table,
// which nothing reads. What `$s.member` and `$!member` name instead:
//
// - `reach`, a caller on its way INTO the member (`$s.cols[1] += 2`,
//   `$o.inner.x = 1`): what the accessor reads, for a CArray, a Pointer or a
//   struct, embedded or pointed at. (The hold is good until the next member
//   is asked for: ncElemPlace copies a handle out before it runs anything.)
// - otherwise, for a NUMBER field: a Proxy onto the field, which is the
//   element Proxy over the one number at the field's address. `.=`, an
//   `is rw` parameter, a list assignment, `op=` and `++` all store through
//   it, and unbox as they do for an element.
//
// Null for anything else, with nothing run: another object or attribute, and
// a field a method of the class shadows. From outside the class (`priv` is
// `$!x` and `$obj!x`) a field without `is rw` is a value, and is refused.
Value* Interpreter::ncMemberPlace(const Value& obj, const std::string& name, bool reach, bool priv) {
    ClassInfo* ci = obj.obj()->cls.get();
    if (!ci || ci->repr.empty() || (ci->repr != "CStruct" && ci->repr != "CPPStruct" && ci->repr != "CUnion")) return nullptr;
    auto np = obj.obj()->attrs.find("__native_ptr");
    std::string type;
    const long long off = np == obj.obj()->attrs.end() ? -1 : ncFieldOffset(ci, name, type);
    if (off < 0) return nullptr;
    bool sgn, flt;
    const bool number = ncScalarWidth(type, sgn, flt) != 0;
    if (reach) {
        if (number || type == "Str") return nullptr;
        static thread_local Value hold;
        Value self = obj;
        hold = methodCall(self, name, {});
        return hold.t == VT::Object || hold.t == VT::Hash || hold.hashKind == "CArray" ? &hold : nullptr;
    }
    if (!number || (!priv && ci->findMethod(name))) return nullptr;
    if (!priv) ncFieldWritable(obj, name);
    Value field = Value::makeHash(); field.hashKind = "Pointer";
    (*field.hash())["addr"] = Value::integer(np->second.toInt() + off);
    (*field.hash())["of"] = Value::str(type);
    return ncHeld(*this, ncProxyOnto(std::move(field), 0, &obj));
}

// `$s.x = v` from outside the class asks for `is rw`, as an accessor of any
// class does: the arm of `=` that stores a field stored it regardless.
void Interpreter::ncFieldWritable(const Value& obj, const std::string& name) {
    for (auto& at : obj.obj()->cls->attrs)
        if (at.name == name && !(at.pub && at.rw)) throwImmutable(methodCall(obj, name, {}));
}

} // namespace rakupp
