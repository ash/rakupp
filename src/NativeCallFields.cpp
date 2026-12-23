// NativeCallFields.cpp — an element of a struct's own CArray member, reached directly
//
// One of the parts InterpreterParts.h lists; what they share is declared there.
#include "InterpreterParts.h"

namespace rakupp {
// `$m.values[$i]`, where `$m` is a struct in native memory and `values` one of
// its `has CArray[num64]` members: the element is at an address the struct's
// layout gives. The general path does not know that. It calls the accessor,
// which builds a handle for the array (a Hash of `addr` and `of`), then reads
// both keys back out of the handle and works the element's width out from the
// type's name, for one eight-byte load or store. Math::SparseMatrix::Native
// fills every matrix it makes that way, an element at a time:
//
//     for ^$nnz -> $i {
//         self.values[$i] = $values[$i].Num;
//         self.col_index[$i] = $col_index[$i];
//     }
//
// Answers the array's address and its element type. False leaves the subscript
// to the general path, with nothing evaluated but the invocant, which is a
// variable or `self`: a member that is not a CArray of a native number, a NULL
// one, a class that has a method of the member's name, an object that is not
// in native memory.
bool Interpreter::ncMemberArray(Expr* base, long long& addr, std::string& of) {
    if (!base || base->kind != NK::MethodCall) return false;
    auto* mc = static_cast<MethodCall*>(base);
    if (!mc->args.empty() || mc->meta || mc->hyper || mc->maybe || mc->allMode || mc->bang || mc->mutate ||
        mc->methodExpr || !mc->methodQual.empty() || !mc->inv ||
        (mc->inv->kind != NK::VarExpr && mc->inv->kind != NK::SelfTerm))
        return false;
    Value inv = eval(mc->inv.get());
    if (inv.t != VT::Object || !inv.obj() || !inv.obj()->cls) return false;
    ClassInfo* ci = inv.obj()->cls.get();
    if (ci->repr != "CStruct" && ci->repr != "CPPStruct" && ci->repr != "CUnion") return false;
    auto np = inv.obj()->attrs.find("__native_ptr");
    if (np == inv.obj()->attrs.end()) return false;
    std::string type;
    const long long off = ncFieldOffset(ci, mc->method, type);
    if (off < 0 || type.compare(0, 6, "CArray") != 0) return false;
    if (type.size() == 6) of = "int64";   // a bare CArray, as ncMakeLiveCArray reads it
    else if (type[6] == '[' && type.back() == ']') of.assign(type, 7, type.size() - 8);
    else return false;
    bool sgn, flt;
    if (!ncScalarWidth(of, sgn, flt) || ci->findMethod(mc->method)) return false;
    void* p;
    std::memcpy(&p, (void*)(intptr_t)(np->second.toInt() + off), sizeof p);
    addr = (long long)(uintptr_t)p;
    return p != nullptr;
}

// `$m.values[$i] = $v`: the store, in the order the general path keeps (the
// member's pointer is read, then the subscript, then the value). A subscript
// that is not one Int is a slice, which the member's handle stores
// (ncKeyedAssign): the accessor is a field read, free to ask for now.
bool Interpreter::ncMemberElemAssign(Index* ix, Expr* value, Value& out) {
    long long addr; std::string of;
    if (ix->isHash || !ix->index || !ncMemberArray(ix->base.get(), addr, of)) return false;
    const Value kv = subscriptKey(ix->index.get());
    out = evalValueOf(value);
    if (kv.t != VT::Int) { Value handle = eval(ix->base.get()); if (ncKeyedAssign(handle, kv, out)) return true; }
    if (kv.toInt() >= 0) ncWriteElem(addr, of, kv.toInt(), out);
    return true;
}

// `$m.values[$i]` read. Only a subscript that is free to evaluate again, a
// variable or an integer literal: one that turns out not to be an Int (a Range
// slices) goes back to the general path, which evaluates it itself.
bool Interpreter::ncMemberElemRead(Index* idx, Value& out) {
    if (idx->isHash || idx->multiDim || idx->zen || idx->semicolonSub || !idx->adverb.empty() || !idx->index ||
        (idx->index->kind != NK::VarExpr && idx->index->kind != NK::IntLit))
        return false;
    long long addr; std::string of;
    if (!ncMemberArray(idx->base.get(), addr, of)) return false;
    Value k = subscriptKey(idx->index.get());
    if (k.t != VT::Int) return false;
    out = ncReadElem(addr, of, k.toInt());
    return true;
}

// `S.new` and `S.CREATE` of a CStruct, CPPStruct or CUnion: an object over
// zeroed native memory of the struct's size, its own to free.
Value Interpreter::ncAllocStruct(const std::shared_ptr<ClassInfo>& ci) {
    const long long size = ncStructSize(ci.get());
    void* mem = calloc(1, size ? (size_t)size : 1);
    auto od = makePayload<ObjectData>();
    od->cls = ci;
    od->attrs["__native_ptr"] = Value::integer((long long)(uintptr_t)mem);
    od->attrs["__cstruct_owned"] = Value::boolean(true);
    return Value::object(od);
}

// `$attr.set_value($struct, $v)`: a field of an object in native memory is
// written there. False for any other object, and for an inline member (`HAS`),
// which is the outer struct's own bytes and has no value to replace.
bool Interpreter::ncAttrSet(Value& obj, const std::string& name, const Value& v) {
    if (obj.t != VT::Object || !obj.obj() || !obj.obj()->cls || obj.obj()->cls->repr.empty() ||
        !obj.obj()->attrs.count("__native_ptr")) return false;
    std::string type;
    const long long off = ncFieldOffset(obj.obj()->cls.get(), name, type);
    if (off < 0 || type.rfind("HAS ", 0) == 0) return false;
    ncStoreStructField(obj, name, type, off, v);
    return true;
}
} // namespace rakupp
