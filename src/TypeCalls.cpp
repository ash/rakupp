// `T(args)`: a type applied to arguments, and the coercion it asks for.
//
// ONE RULE FOR EVERY TYPE, as Rakudo's dispatcher and its CoercionHOW have it,
// whoever asks: the name in a call (`Int(5)`, evalCall and compiled code through
// typeCallCore), a type held in a variable or handed back by an expression
// (`$t(5)`, `T.(5)`, callNonCode), a parameter, a variable or an attribute of a
// coercion type (`T() $x`), a return type (`--> T()`) and `T().^coerce`.
//
// The call (typeCall):
//   - a CALL-ME of the type answers, with every argument;
//   - no positional argument: there is nothing to coerce, and no CALL-ME;
//   - a named argument beside a positional one: impossible;
//   - one positional argument is coerced, several are coerced as the List of
//     them (`Str(1, 2)` is `"1 2"`, `Hash(1, 2)` is `{1 => 2}`).
//
// The coercion (coerceToType):
//   - a value that is of the type already is the answer;
//   - a subset coerces to the type it refines, and then checks what came back;
//   - the value's own method of the type's name;
//   - the type's COERCE that takes the value;
//   - the type's constructor, if it takes the value;
//   - else it is impossible, and says which of these it ran out of.
// What a method, a COERCE or a constructor answers has to be of the type.
//
// No type has an arm of its own here. A built-in whose coercion was written
// out by hand (`Duration(120)`, `Blob(1, 2)`, `Version(1, 2)`, `Uni(97)`) is
// reached through its constructor, and one that takes more than the rule
// gives it says so where it is declared: a CALL-ME.
#include "MethodCallSegment.h"
#include "InterpreterParts.h"

namespace rakupp {

namespace {

// A constructor asked for a coercion that does not take the value: Rakudo asks
// `.cando` first, and here the constructor of a built-in is asked by calling
// it. Any other error is the constructor's own answer (`Instant(5)` is
// X::Cannot::New, `Blob("a")` a type check, `Hash(5)` an odd number).
bool constructorRefused(const RakuError& e) {
    const Value& p = e.payload;
    std::string name;
    if (p.t == VT::Type) name = p.s.copyText();
    else if (p.t == VT::Object && p.obj() && p.obj()->cls) name = p.obj()->cls->name;
    if (name == "X::Constructor::Positional" || name == "X::Multi::NoMatch") return true;
    if (name == "X::Method::NotFound") return e.message.find("'new'") != std::string::npos;   // (a type with no `new`)
    return name == "X::AdHoc" && (e.message.rfind("Too many positionals", 0) == 0 ||
                                  e.message.rfind("Too few positionals", 0) == 0);
}

}   // namespace

// What a built-in's constructor does not take, said in one place for the arms
// that build without asking: `Channel.new(5)` built a Channel, `Pair.new(5)` a
// Pair with no value, `Date.new(5)` the first of January of the year 5. The
// coercion's last route is the constructor, so one that takes anything would
// make `Channel(5)` a Channel where it is impossible.
void Interpreter::refuseCtorArgs(const Value& type, const ValueList& args) {
    size_t positional = 0;
    const Value* first = nullptr;
    for (auto& a : args) if (!(a.t == VT::Pair && a.namedArg)) { if (!first) first = &a; positional++; }
    const std::string_view n = type.s;
    if (auto cit = classes_.find(n); cit != classes_.end() && cit->second && cit->second->decl) return;   // a user's class
    auto noMatch = [&] {
        std::string got;
        for (auto& a : args) if (!(a.t == VT::Pair && a.namedArg)) got += ", " + a.typeName() + (rtIsDefined(a) ? ":D" : ":U");
        throwTypedV("X::Multi::NoMatch", {},
                    "Cannot resolve caller new(" + std::string(n) + ":U:" + (got.empty() ? "" : got.substr(1)) +
                    "); none of these signatures matches");
    };
    auto arity = [&](size_t want) {   // (a method's own count includes its invocant)
        throw RakuError{Value::typeObj("X::AdHoc"),
                        std::string(positional > want ? "Too many" : "Too few") + " positionals passed; expected " +
                        std::to_string(want + 1) + " argument" + (want ? "s" : "") + " but got " +
                        std::to_string(positional + 1)};
    };
    // …exactly two: a key and a value, two end points, a number and its string
    if (n == "Pair" || n == "Range") { if (positional != 2 && !(n == "Pair" && !positional)) noMatch(); return; }
    if (n == "IntStr" || n == "NumStr" || n == "RatStr" || n == "ComplexStr") { if (positional != 2) arity(2); return; }
    if (!positional) return;
    // …two defined Reals
    if (n == "Complex") {
        bool ok = positional == 2;
        for (auto& a : args)
            if (ok && !(a.t == VT::Pair && a.namedArg))
                ok = a.t == VT::Int || a.t == VT::Num || a.t == VT::Rat || a.t == VT::Bool ||
                     (a.t == VT::Object && typeOrSubsetMatches(a, "Real"));
        if (!ok) noMatch();
        return;
    }
    // …one that is a date already, or the text of one
    if (n == "Date" && positional == 1) {
        const Value& a = *first;
        const bool dateLike = a.t == VT::Str || typeOrSubsetMatches(a, "Date") ||
                              typeOrSubsetMatches(a, "DateTime") || typeOrSubsetMatches(a, "Instant");
        if (!dateLike) noMatch();
        return;
    }
    if (n == "DateTime" && positional == 1) {
        if (first->t == VT::Array || first->t == VT::Range || first->t == VT::Pair ||
            (first->t == VT::Hash && first->hashKind.empty()))
            noMatch();
        return;
    }
    // …named arguments only: the default constructor, and a `new` declared with none
    static const std::set<std::string_view> kDefault = {
        "Mu", "Any", "Cool", "Str", "Match", "Exception", "Capture", "Signature", "Channel", "Parameter",
        "Compiler", "Collation", "Proc", "Lock::Async", "Code", "Block", "Sub", "Method", "Submethod", "Routine",
        "Regex", "Macro", "Numeric", "Real", "Grammar", "Cursor", "Whatever", "HyperWhatever", "WhateverCode",
        "Supplier", "Thread", "Cancellation", "Kernel", "Distro", "VM", "Variable", "StrDistance",
        "ForeignCode", "IO::Handle", "IO::Spec", "IO::Pipe", "IO::Socket::INET"};
    static const std::set<std::string_view> kNamedOnly = {
        "Attribute", "Label", "Lock", "Lock::ConditionVariable", "Promise", "Proxy", "PseudoStash",
        "Supplier::Preserving", "ThreadPoolScheduler"};
    if (kNamedOnly.count(n)) arity(0);
    if (kDefault.count(n) || n.rfind("X::", 0) == 0 || n.rfind("CX::", 0) == 0 || n.rfind("Pod::", 0) == 0)
        throwTypedV("X::Constructor::Positional", {{"type", type}},
                    "Default constructor for '" + std::string(n) + "' only takes named arguments");
}

Value Interpreter::typeCall(const Value& type, ValueList args, const std::vector<ExprPtr>* rwArgs) {
    const std::string name = type.s.copyText();
    // (a built-in's name with no class behind it has no CALL-ME to look for:
    // two probes, where `Int($x)` in a loop would pay for the alias walk)
    const bool builtin = isKnownTypeName(name) && !classes_.count(name);
    if (!builtin) {
        const std::string& reg = resolveClassAlias(name);
        if (auto cit = classes_.find(reg); cit != classes_.end() && cit->second)
            if (Value* cm = cit->second->findMethod("CALL-ME")) {
                Value self = type;
                if (reg != name) self = Value::typeObj(reg);
                return invokeMethod(*cm, self, std::move(args), rwArgs);
            }
    }
    size_t positional = 0;
    const Value* first = nullptr;
    bool named = false;
    for (auto& a : args) {
        if (a.t == VT::Pair && a.namedArg) { named = true; continue; }
        if (!first) first = &a;
        positional++;
    }
    // A core enumeration answers by value, as a declared one does (enumCall):
    // `Order(1)` is More, and a value none of its members has is a Failure.
    // It is Enumeration's CALL-ME, so it is asked before the arguments are.
    if (bool known = false; builtin && type.ofType().empty()) {
        const bool whole = first && positional == 1 && (first->t == VT::Int || first->t == VT::Bool ||
                           (first->t == VT::Str && [&] {
                               std::string_view d = first->s.str();
                               if (!d.empty() && (d[0] == '-' || d[0] == '+')) d.remove_prefix(1);
                               return !d.empty() && d.find_first_not_of("0123456789") == std::string_view::npos; }()));
        const Value* m = coreEnumMemberByValue(name, whole ? first->toInt() : 0, known);
        if (known) {
            if (positional != 1)
                throw RakuError{Value::typeObj("X::AdHoc"), std::string(positional ? "Too many" : "Too few") +
                                " positionals passed; expected 2 arguments but got " + std::to_string(positional + 1)};
            if (m && whole) return *m;
            Value f = rakuppNewFailure();
            const std::string msg = "No value '" + first->toStr() + "' found in enum " + name;
            (*f.hash())["exception"] = makeTypedEx("X::Enum::NoValue", {{"type", type}, {"value", *first}}, msg);
            (*f.hash())["message"] = Value::str(msg);
            return f;
        }
    }
    if (!positional)
        throwTypedV("X::Method::NotFound",
                    {{"typename", Value::str(type.typeName())}, {"method", Value::str("CALL-ME")}, {"invocant", type}},
                    "No such method 'CALL-ME' for invocant of type '" + type.typeName() + "'");
    if (named)
        throwTypedV("X::Coerce::Impossible",
                    {{"target-type", type}, {"from-type", Value::typeObj(first->typeName())},
                     {"hint", Value::str("named arguments passed")}},
                    "Impossible coercion from '" + first->typeName() + "' into '" + type.typeName() + "': named arguments passed");
    // A parameterized type is built by the type object itself, which carries
    // its parameters (`Blob[uint16](1, 2)`, `Array[Int](1, 2)`).
    Value all;
    if (positional > 1) {
        all = Value::list(std::move(args));
        // (A SHORTCUT, Pristine.h: the List of them is the answer for `List`, and
        // for `Array` it is that list as an Array, which its `.Array` would copy out)
        if (builtin && type.ofType().empty() && pristineBut(Touch::PlainValue | Touch::Reports)) {
            if (name == "List") return all;
            if (name == "Array") { all.isList = false; return all; }
        }
    }
    const Value& v = positional == 1 ? *first : all;
    return coerceToType(v, name, "", type.ofType().empty() ? nullptr : &type, builtin && type.ofType().empty());
}

// An enumeration's type object applied to arguments: Enumeration's CALL-ME,
// which takes one value and answers the member that has it. `ty` is the type
// object, written by name (evalCall) or held in a variable (callNonCode).
Value Interpreter::enumCall(const Value& ty, const ValueList& args) {
    size_t positional = 0;
    const Value* first = nullptr;
    for (auto& a : args) if (!(a.t == VT::Pair && a.namedArg)) { if (!first) first = &a; positional++; }
    if (positional != 1)
        throw RakuError{Value::typeObj("X::AdHoc"),
                        std::string(positional ? "Too many" : "Too few") +
                        " positionals passed; expected 2 arguments but got " + std::to_string(positional + 1)};
    return enumCoerce(ty, *first);
}

Value Interpreter::coerceToType(const Value& v, const std::string& type, const std::string& coercion,
                                const Value* parameterized, bool knownBuiltin) {
    // THE SHORT WAY for `Int($x)`, `Str($x)` in a loop: the caller knows the
    // name is a built-in's with no class behind it, so none of the questions
    // about aliases, captures, subsets and enums below can say anything.
    if (knownBuiltin) {
        // A SHORTCUT (Pristine.h): a plain machine Int or Num to Int, Num, Str
        // or Bool is what its method answers, without the walk to the method.
        if ((v.t == VT::Int || v.t == VT::Num) && !v.big() && !v.x_ && rtQueryPlain(v) &&
            pristineBut(Touch::PlainValue | Touch::Reports)) {
            const bool isInt = v.t == VT::Int;
            if (type == "Int") { if (isInt) return v; if (v.n > -9.2e18 && v.n < 9.2e18) return Value::integer((long long)v.n); }
            else if (type == "Num") { if (isInt) return Value::number((double)v.i); return v; }
            else if (type == "Bool") return Value::boolean(isInt ? v.i != 0 : v.n != 0);
            else if (type == "Str" && isInt) return Value::str(std::to_string(v.i));
        }
        if (type == "Mu" || type == "Any" || typeOrSubsetMatches(v, type)) return v;
        if (type != "Hash" && type != "UInt" && v.t != VT::Type) {
            Value r = methodCall(v, type, ValueList{}, nullptr, false, true);
            // (a plain value's built-in method answers its type, unless one was added or wrapped)
            if (!isNoMethod(r) && v.t != VT::Object && pristineBut(Touch::PlainValue)) return r;
        }
    }
    // A parameterized type takes what is of it, parameters and all, and builds
    // the rest: the value's own `.Array` knows nothing of `[Int]`.
    if (parameterized) {
        if (typeOrSubsetMatches(v, type) && v.ofType() == parameterized->ofType()) return v;
        return methodCall(*parameterized, "new", ValueList{v});
    }
    // (…and one named as text, `Hash[Int]() $x`, is that type object)
    if (size_t lb = type.find('['); lb != std::string::npos && lb > 0 && type.back() == ']' &&
        isKnownTypeName(std::string_view(type).substr(0, lb)) && !classes_.count(type)) {
        Value pt = Value::typeObj(type.substr(0, lb));
        pt.ofTypeM() = type.substr(lb + 1, type.size() - lb - 2);
        return coerceToType(v, type.substr(0, lb), coercion, &pt);
    }
    // A Map is not a Hash. Both are one VT here, so the nominal check below
    // calls a Map a Hash and the coercion never ran — `my Hash() %o = %defaults`
    // left Text::Table::Simple's inner Maps immutable and its `.append` built an
    // Array. Rakudo's Map is Hash's PARENT (`Map ~~ Hash` is False here too),
    // and the same holds for the set family, so ask `.Hash`.
    if (type == "Hash" && v.t == VT::Hash && !v.hashKind.empty() && v.hashKind != "Hash")
        return methodCall(v, "Hash", ValueList{});
    // A value that IS already the target type is not coerced at all — Rakudo's
    // coercion protocol only runs when it has to. Without this, `Mu:D(Int) $a`
    // (a way of saying "take anything, definite") died looking for a `.Mu`
    // method on an Int.
    if (type == "Mu" || type == "Any" || typeOrSubsetMatches(v, type)) return v;
    // The type is looked up under its registered name: an exported nested class
    // (`class N-Error is export` inside `unit class Gnome::Glib::T-error`) is
    // spelled `N-Error()` by its importer and registered as
    // Gnome::Glib::T-error::N-Error (#90).
    // (a built-in's name with no class behind it is itself: the walks below
    // are for a name that may be an alias, a capture, a subset or an enum)
    const bool builtin = isKnownTypeName(type) && !classes_.count(type);
    const std::string& reg = builtin ? type : resolveClassAlias(type);
    // …or under the name a scope bound it to (`my constant Alias = Plain`, a
    // role's type capture): a real type of the name answers for itself.
    if (!builtin && !classes_.count(reg) && !subsets_.count(reg))
        if (Value bt; capturedType(*this, tctx().cur.get(), type, bt) && bt.s != type)
            return coerceToType(v, bt.s.copyText(), coercion);
    auto impossible = [&](const std::string& why) {
        throwTypedV("X::Coerce::Impossible",
            {{"target-type", Value::typeObj(type)}, {"from-type", Value::typeObj(v.typeName())},
             {"hint", Value::str(why)}},
            "Impossible coercion from '" + v.typeName() + "' into '" + type + "': " + why);
    };
    auto isFailure = [](const Value& r) { return r.t == VT::Hash && r.hashKind == "Failure"; };
    auto isOfType = [&](const Value& r) { return typeOrSubsetMatches(r, type) || r.typeName() == type; };
    auto returned = [&](const std::string& method, const Value& r) {
        return "method " + method + " returned " + (rtIsDefined(r) ? "an instance" : "a type object") + " of " +
               r.typeName();
    };

    // A subset coerces to the type it refines, and then checks what came back:
    // `Even("56")` is 56, `Even(5)` is impossible, "method Int returned an
    // instance of Int".
    if (builtin ? reg == "UInt" : subsets_.count(reg) > 0) {
        std::string base = reg;
        for (int hop = 0; hop < 32; hop++) {
            auto it = subsets_.find(base);
            if (it == subsets_.end()) break;
            base = it->second.base;
        }
        if (base == "UInt") base = "Int";
        if (base.empty() || base == "Any" || base == "Mu") impossible("no acceptable coercion method found");
        Value cv = coerceToType(v, base, coercion);
        if (isFailure(cv)) return cv;
        bool accepts = false;
        try { accepts = boolify(smartmatchValue("~~", cv, Value::typeObj(reg))); } catch (RakuError&) {}
        if (!accepts) impossible(returned(base, cv));
        return cv;
    }

    // An enumeration answers by value: `A() $x` given 0 is the member whose
    // value is 0, what `A(0)` answers.
    if (!builtin && enumPairs_.count(reg))
        if (Value* ev = tctx().cur ? tctx().cur->find(reg) : nullptr;
            ev && ev->t == VT::Array && !ev->enumType().empty())
            return enumCoerce(*ev, v);

    // The value's own method of the type's name. A missing one comes back
    // unthrown (noMethodBack) and is the next route; one that ran and refused
    // (`"a".Date`, `"a".Int`) is the answer.
    // (A SHORTCUT, Pristine.h: a plain built-in value has no method named after a
    // user's class unless one was added to its type, so the walk that would
    // find none is not made)
    const bool noSuchMethod = !builtin && v.t != VT::Object && v.t != VT::Type && rtQueryPlain(v) && !v.x_ &&
                              pristineBut(Touch::PlainValue | Touch::Reports);
    if (!noSuchMethod) {
        Value r;
        bool has = false;
        try {
            r = methodCall(v, type, ValueList{}, nullptr, false, true);
            has = !isNoMethod(r);
        }
        catch (RakuError& e) {
            // (an `Int()` given a type object says so in Rakudo's own words)
            const Value& p = e.payload;
            if (type == "Int" && v.t == VT::Type && p.t == VT::Object && p.obj() && p.obj()->cls &&
                p.obj()->cls->name == "X::Parameter::InvalidConcreteness")
                throw RakuError{Value::typeObj("X::AdHoc"),
                                "Cannot create an Int from a '" + v.typeName() + "' type object"};
            if (!maybeOwnMiss(p, v, type)) throw;
        }
        if (has) {
            if (isFailure(r) || isOfType(r)) return r;
            impossible(returned(type, r));
        }
    }

    // The type's COERCE that takes the value, then a `new` of its own that does.
    auto ci = builtin ? classes_.end() : classes_.find(reg);
    ClassInfo* cls = ci != classes_.end() ? ci->second.get() : nullptr;
    if (cls) {
        Value r;
        if (coerceThroughType(v, reg, coercion, r)) return r;
        // (a `new` of its own that does not take the value: nothing is left)
        if (cls->findMethod("new")) impossible("no acceptable coercion method found");
        // A class deriving a boxed built-in holds that value: `class Symbol
        // is Str` is built from a string, and from nothing else.
        checkBoxedStrSource(cls, v);
    }

    // The constructor the type has or inherits. The default one takes named
    // arguments only, and says so: that is the impossible coercion.
    // THE TYPES THAT ARE NOT ASKED: a constructor that takes a native value
    // (Rakudo's `.cando` refuses a boxed one for it, so `Semaphore(5)` is
    // impossible although `Semaphore.new(5)` is a Semaphore).
    static const std::set<std::string_view> kNativeCtor = {"Semaphore", "ObjAt", "ValueObjAt", "CallFrame"};
    if (!kNativeCtor.count(reg)) {
        Value r;
        bool built = false;
        auto frame = makeSlabShared<Env>();
        frame->parent = tctx().cur;
        frame->define("$*COERCION-TYPE", Value::typeObj(coercion.empty() ? type + "(Any)" : coercion));
        auto saved = tctx().cur;
        tctx().cur = frame;
        try { r = methodCall(Value::typeObj(reg), "new", ValueList{v}); built = true; }
        catch (RakuError& e) { tctx().cur = saved; if (!constructorRefused(e)) throw; }
        catch (...) { tctx().cur = saved; throw; }
        tctx().cur = saved;
        if (built) {
            if (isFailure(r) || isOfType(r)) return r;
            impossible(returned("new", r));
        }
    }
    impossible("no acceptable coercion method found");
    return Value::any();
}

// A parameter written as a bare enum MEMBER — `multi f(a)`, `sub g(E::b)`,
// `-> Less { }` — is a literal too: it takes that member. The parser cannot
// know (`sub f(Int)` reads the same, and the enum may come from a module), so
// the name is looked up where the signature was written, once per parameter.
// It was read as a type name nothing resolved: `sub one(a)` took b, and
// `multi f(a)` lost to `multi f(E $e)`.
bool Interpreter::memberParam(const Param& p, Env* from, Value& member) {
    if (p.type.empty() || p.memberLit == 0) return false;
    if (p.memberLit < 0 &&
        (p.litVal || p.typeCapture || p.typeFromCapture || p.coerce || p.name.size() > 1 || p.sigil != '$' ||
         p.slurpy || p.named || p.defConstraint || p.subSig || p.codeSig || classes_.count(p.type) ||
         subsets_.count(p.type) || isKnownTypeName(p.type) || isNativeTypeName(p.type))) {
        p.memberLit = 0;
        return false;
    }
    const Value* v = from ? from->find(p.type) : nullptr;
    if (!v && tctx().cur) v = tctx().cur->find(p.type);
    const Value* core = v ? nullptr : coreEnumValueRef(p.type);
    if (!v) v = core;
    const bool is = v && (v->t == VT::Bool ? core != nullptr
                                           : v->t != VT::Array && !v->enumName().empty() && !v->enumType().empty());
    // (a name that resolves to something else is a type for good; one that does
    // not resolve at all may be a member seen from elsewhere, and is asked again)
    if (is || v) p.memberLit = is ? 1 : 0;
    if (is) member = *v;
    return is;
}

}   // namespace rakupp
