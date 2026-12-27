// DeclaredContainer.cpp — the container a declaration names
//
// `has @.a is List`, `has %.v is Map`, `has @.s is Set`, `has @.b is Buf` and
// `has @.x is MyArray`: the attribute holds one of that type, empty until it is
// given something and filled from what it is given. `my @s is Set = …` and
// `my @x is MyArray = …` are filled the same way.
#include "InterpreterParts.h"
#include "BuiltinsShared.h"
#include "Construct.h"

namespace rakupp {

bool isBlobTypeName(const std::string& t) {
    const size_t n = t.rfind("blob", 0) == 0 ? 4 : t.rfind("buf", 0) == 0 ? 3 : 0;
    if (!n) return t == "Blob" || t == "Buf";
    const std::string w = t.substr(n);
    return w == "8" || w == "16" || w == "32" || w == "64";
}

// The container `type` names for a variable of that sigil, holding `given`
// (null: nothing yet). False when `type` is no container of its own here: an
// Array for `@`, a Hash for `%`, a name that is no type, or a user type that
// neither has a STORE nor is an Array or a Hash and is given a value.
bool declaredContainer(Interpreter& I, const std::string& type, char sigil, const Value* given, Value& out) {
    if (kQuantHashKinds.count(type)) {
        out = makeBaggy(given ? given->flatten() : ValueList{}, type);
        return true;
    }
    if (sigil == '@' && type == "List") {
        // a List has the items themselves, where an Array makes a container of each
        if (given && given->t == VT::Array && given->arr() && !given->itemized && given->hashKind.empty() &&
            given->enumType().empty() && given->isList && !given->ext()) {
            out = Value::array();
            for (auto& e : *given->arr()) out.arr()->push_back(e.isCell() ? *e.deref() : e);
        }
        else out = given ? coerceToSigil(*given, '@') : Value::array();
        out.isList = true;
        return true;
    }
    if (sigil == '%' && type == "Map") {
        out = I.methodCall(Value::typeObj("Map"), "new", given ? ValueList{*given} : ValueList{});
        return true;
    }
    if (sigil == '@' && isBlobTypeName(type)) {
        out = I.methodCall(Value::typeObj(type), "new", given ? given->flatten() : ValueList{});
        return true;
    }
    auto cls = I.classes_.find(type);
    if ((sigil != '@' && sigil != '%') || cls == I.classes_.end() || !cls->second) return false;
    Value made = I.methodCall(Value::typeObj(type), "new", ValueList{});
    if (given) {
        if (cls->second->findMethod("STORE")) {
            Value init = Value::pair("INITIALIZE", Value::boolean(true));
            init.namedArg = true;
            I.methodCall(made, "STORE", ValueList{*given, init});
        }
        else if (!fillBoxedContainer(I, made, *given, sigil)) return false;
    }
    out = std::move(made);
    return true;
}

// `@a = …` where @a is an object of a class that is an Array (or `%h = …`, a
// Hash): the assignment fills the container the object has, whose elements
// are of the type the class gives it (`class Ints is Array[Int]`).
bool fillBoxedContainer(Interpreter& I, Value& obj, const Value& given, char sigil) {
    if (obj.t != VT::Object || !obj.obj() || !obj.obj()->hasBoxed) return false;
    Value& box = obj.obj()->boxed();
    if (box.t != (sigil == '@' ? VT::Array : VT::Hash)) return false;
    Value nv = coerceToSigil(given, sigil, box.objKeyed);
    if (nv.t != box.t) return false;
    if (const std::string want = I.elemTypeOf(box); !want.empty()) {
        if (nv.t == VT::Array && nv.arr()) { for (auto& el : *nv.arr()) I.checkElemType(want, el, ""); }
        else if (nv.hash()) { for (auto& kv : *nv.hash()) I.checkElemType(want, kv.second, ""); }
    }
    if (sigil == '@' && nv.arr()) box.setArr(nv.arrS());
    if (sigil == '%' && nv.hash()) box.setHash(nv.hashS());
    return true;
}

} // namespace rakupp
