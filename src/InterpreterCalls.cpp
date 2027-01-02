// InterpreterCalls.cpp — calls, method invocation, lvalues and the assignment helpers
//
// One of the parts InterpreterParts.h lists; what they share is declared there.
#include "InterpreterParts.h"
#include "ElemNode.h"
#include "PlainValue.h"
#include "CallLanes.h"
#include "HeldPlaces.h"
#include "Construct.h"
#include <charconv>
#include <map>
#include <mutex>
#include <tuple>

namespace rakupp {

// What a NUMBER element of a CArray stores for `val`, as Rakudo's ASSIGN-POS
// candidates have it. A signed integer element takes an Int, and `.Int` of
// anything else defined ("12" is 12, 2.7 is 2, an object answers its own
// `.Int`); a num element a Num, and `.Num` of anything else. An unsigned
// element only unboxes: an Int or a Bool, never a Str or a Rat. Refused, as an
// X::AdHoc: a type object, a Str that is no number (its `.Int` is a Failure),
// an Int no machine word holds. A value that IS native memory (a Pointer, a
// CArray, a struct, a Buf) comes back as it is, and is stored as its address.
Value Interpreter::ncElemNumber(const Value& val, bool sgn, bool isFlt) {
    if (val.t == VT::Hash ? val.hashKind == "Pointer" || val.hashKind == "CArray"
        : val.t == VT::Object ? val.obj() && val.obj()->attrs.count("__native_ptr")
        : val.t == VT::Str && (val.hashKind == "CArray" || val.hashKind == "Buf" || val.hashKind == "Blob"))
        return val;
    const NatKind k = isFlt ? NatKind::Num : sgn ? NatKind::Int : NatKind::UInt;
    // (a plain Rat or Num truncates into a signed element as `.Int` does, and
    // any plain number is its own Num, so neither pays for a method call)
    const bool asIs = k != NatKind::UInt && val.hashKind.empty() && val.isNumeric();
    Value n = val;
    if (!asIs && !nativeParamTakes(val, k)) {
        if (k == NatKind::UInt || !isDefined(val) || isJunction(val)) throwNativeUnbox(val, k);
        n = methodCall(val, isFlt ? "Num" : "Int", {});
        if (!nativeParamTakes(n, k)) throwNativeUnbox(n, k);
    }
    if (!isFlt && n.t == VT::Int && n.big()) {   // the low 64 bits, not toInt's saturated value
        if (sgn ? !n.big()->fitsLL() : n.big()->bitLength() > 64) throwNativeTooWide(n);
        n = Value::integer((long long)n.big()->toU64Wrap());
    }
    return n;
}

// A WhateverCode subscript of a CArray built here counts from its end, where
// the array knows it: `$a[*-1]` numified the code, and read and stored element 0.
long long Interpreter::ncLocalIndex(const Value& arr, const Value& key) {
    if (!(key.t == VT::Code && key.code() && key.code()->ci().isWhateverCode)) return key.toInt();
    const std::string et = arr.enumName().empty() ? std::string("int64") : arr.enumName().str();
    return whateverPos(key, (long long)(arr.s.size() / (size_t)ncElemSize(et))).toInt();
}

// `$a[0, 1] = 5, 6`, `$a[^3] = @v`: a store by a LIST of indices puts each
// value in its own element. Both `=` arms numified the two lists, and stored
// how many values there were at the index that is how many keys there were.
// Each element takes its value as a native variable does (in Rakudo a slice
// assigns to the elements' own containers, which unbox): a Str, a Rat and a
// value that is missing are refused. `arr` is a CArray of either kind. False,
// with nothing stored: `key` is one index, or the elements are not numbers.
bool Interpreter::ncKeyedAssign(Value& arr, const Value& key, const Value& v) {
    if (key.t != VT::Range && !(key.t == VT::Array && key.arr())) return false;
    const bool local = arr.t == VT::Str;
    std::string of = local ? arr.enumName().str() : std::string();
    long long addr = 0;
    if (!local) {
        auto ai = arr.hash()->find("addr"), oi = arr.hash()->find("of");
        if (ai == arr.hash()->end() || !(addr = ai->second.toInt())) return false;
        if (oi != arr.hash()->end()) of = oi->second.toStr();
    }
    if (of.empty()) of = "int64";
    bool sgn, isFlt; const int w = ncScalarWidth(of, sgn, isFlt);
    if (!w) return false;
    const ValueList ks = key.flatten();
    const ValueList vs = v.t == VT::Range ? v.flatten() : v.t == VT::Array && v.arr() ? *v.arr() : ValueList{v};
    for (size_t k = 0; k < ks.size(); k++) {
        const long long i = ks[k].toInt();
        if (i < 0) negIndexThrow(i);
        const Value el = k < vs.size() ? deproxy(vs[k]) : Value::nil();
        if (!isDefined(el)) throwNativeUnbox(el, isFlt ? NatKind::Num : sgn ? NatKind::Int : NatKind::UInt);
        nativeAssignCheck(el, w * 8, isFlt, "", sgn);
        if (local) ncLocalAssign(arr, i, el); else ncWriteElem(addr, of, i, el);
    }
    return true;
}

// `$s.n += 10`, `$!n++`, `$s.n max= 3` on a number field of a CStruct or
// CUnion, for the two spellings a loop steps a field by: `$!n` and `$.n` in a
// method, and the accessor on a variable or on `self`. lvalue() names such a
// field for every target (ncMemberPlace: a Proxy onto the field), and this
// answers what going through that Proxy answers, without building it: a third
// of the time for `$s.n++`. The field is read AFTER the right side has run
// (`$s.n += ($s.n .= succ)`), stored through ncStoreStructField, so the result
// unboxes as `$s.n = v` does (`~=` and `/=` are refused, as in Rakudo), and
// refused through an accessor that is not `is rw`. `op` is the operator as
// written (`+=`); a null `rhsE` steps by one. False, having run nothing with a
// side effect, when `target` is no such field: a method of that name wins, as
// it does for `=`.
bool Interpreter::ncFieldUpdate(const Expr* target, const std::string& op, const Expr* rhsE, bool postfix, Value& out) {
    Value obj; std::string name;
    bool priv = false;
    if (target->kind == NK::VarExpr) {
        auto* ve = static_cast<const VarExpr*>(target);
        if (ve->name.size() < 3 || ve->name[0] != '$' || (ve->name[1] != '!' && ve->name[1] != '.')) return false;
        Value* self = tctx().cur->findSelf();
        if (!self) return false;
        obj = *self; name = ve->attrBare; priv = ve->name[1] == '!';
    }
    else if (target->kind == NK::MethodCall) {
        auto* mc = static_cast<const MethodCall*>(target);
        if (!mc->args.empty() || mc->meta || mc->hyper || mc->bang || mc->methodExpr ||
            (mc->inv->kind != NK::VarExpr && mc->inv->kind != NK::SelfTerm)) return false;
        obj = eval(mc->inv.get()); name = mc->method;
    }
    else return false;
    if (obj.t != VT::Object || !obj.obj() || !obj.obj()->cls) return false;
    ClassInfo* ci = obj.obj()->cls.get();
    if (ci->repr.empty() || (ci->repr != "CStruct" && ci->repr != "CPPStruct" && ci->repr != "CUnion")) return false;
    auto np = obj.obj()->attrs.find("__native_ptr");
    if (np == obj.obj()->attrs.end() || (!priv && ci->findMethod(name))) return false;
    if (op.size() < 2 || op == ".=" || op[0] == 'Z' || op[0] == 'X' || op[0] == 'R' || op[0] == '[') return false;
    std::string type; const long long off = ncFieldOffset(ci, name, type);
    bool sgn, isFlt;
    if (off < 0 || !ncScalarWidth(type, sgn, isFlt)) return false;
    if (!priv) ncFieldWritable(obj, name);
    const long long at = np->second.toInt() + off;
    const std::string bop = op.substr(0, op.size() - 1);
    Value cur = ncReadElem(at, type, 0);
    // (a short-circuit form keeps its right side unevaluated; a number is always defined)
    const bool keep = bop == "//" || bop == "orelse" || ((bop == "||" || bop == "or") && cur.truthy()) ||
                      ((bop == "&&" || bop == "and") && !cur.truthy());
    if (!keep) {
        const Value rhs = rhsE ? eval(const_cast<Expr*>(rhsE)) : Value::integer(1);
        if (rhsE) cur = ncReadElem(at, type, 0);
        ncStoreStructField(obj, name, type, off, rhsE ? applyBinOp(bop, cur, rhs) : applyArith(bop, cur, rhs));
    }
    out = postfix ? cur : ncReadElem(at, type, 0);
    return true;
}

bool argIsNeverContainer(const Expr* e) {
    if (!e) return false;
    switch (e->kind) {
        case NK::Ternary: {
            auto* t = static_cast<const Ternary*>(e);
            return argIsNeverContainer(t->then.get()) && argIsNeverContainer(t->els.get());
        }
        case NK::Binary: {
            auto* b = static_cast<const Binary*>(e);
            if (b->op == "||" || b->op == "&&" || b->op == "//" ||
                b->op == "or" || b->op == "and")
                return argIsNeverContainer(b->lhs.get()) && argIsNeverContainer(b->rhs.get());
            return true;
        }
        case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit:
        case NK::InterpStr: case NK::AllomorphLit: case NK::ChainExpr: case NK::Range:
            return true;
        // an ADVERBED subscript answers values, never the element's container:
        // `@a[0]:exists`, `%h<k>:v`, `@a[0;1]:kv` bound to `\x` cannot be assigned
        case NK::Index:
            return !static_cast<const Index*>(e)->adverb.empty();
        default: return false;
    }
}

// An `is rw` parameter is part of the SIGNATURE, so a candidate that wants one
// does not match an argument that can never be a container: `H.new("")` must
// reach `multi new(Str $s)` and not die inside `multi new(Str $s is rw)`.
// Text::CSV's in-memory handle is declared with exactly that pair, and the
// throw left `Text::IO::String.new(…)` answering a plain FileHandle.
//
// Only the first dispatch of a call is judged: a callwith/nextwith replaces the
// argument VALUES, and the expressions no longer describe them.
// Definedness as the LANGUAGE asks it, which is not always the representation.
// `with`, `without`, `//` and `orelse` all go through `.defined`, and a class
// may declare its own: Array::Sorted::Util reports "not found" as an
// `Int`-derived object whose `method defined(--> False)` is the entire signal,
// and `without finds(@a, $x) { … }` is how a caller reads it.
//
// Only a DECLARED method counts. Asking every object would put a dispatch on
// the hot path of every `//` in every program, so the class table is consulted
// first and the call happens only for the rare class that overrides it.
// `DEFINITE` and `so` are NOT routed here — Rakudo keeps both on the
// representation, and the probe in t/regression/lizmat-nqp-ops.raku pins that.
bool Interpreter::topicDefined(const Value& v) {
    // (a container is asked for what it holds: `with $!a` where `$!a` has an alias)
    if (v.t == VT::Hash && v.hashKind == proxyKind() && v.hash()) return topicDefined(deproxy(v));
    // A junction answers by collapsing: `with (1, Any).all` is not taken, and
    // `(Any, Any).any // 5` is 5 (Rakudo).
    if (v.t == VT::Array && v.arr() &&
        (v.enumName() == "any" || v.enumName() == "all" ||
         v.enumName() == "one" || v.enumName() == "none")) {
        JunctionCollapse jc(v.enumName());
        for (auto& e : *v.arr()) { jc.feed(topicDefined(e)); if (jc.done()) break; }
        return jc.verdict();
    }
    // A TYPE OBJECT can override `defined` as much as an instance can, and
    // `andthen`/`orelse`/`with` are exactly where that override is observable —
    // S03-operators/andthen.t counts the calls.
    if (v.t == VT::Type) {
        auto ci = classes_.find(v.s.str());
        if (ci != classes_.end() && ci->second)
            for (ClassInfo* c = ci->second.get(); c; c = c->parent.get())
                if (c->methods.count("defined")) {
                    ValueList noArgs;
                    try { return methodCall(v, "defined", noArgs).truthy(); }
                    catch (...) { break; }
                }
    }
    if (v.t == VT::Object && v.obj() && v.obj()->cls) {
        for (ClassInfo* c = v.obj()->cls.get(); c; c = c->parent.get()) {
            auto it = c->methods.find("defined");
            if (it != c->methods.end()) {
                ValueList noArgs;
                try { return methodCall(v, "defined", noArgs).truthy(); }
                catch (...) { break; }   // a throwing override falls back to the representation
            }
        }
    }
    // testing a Failure's definedness (with/without/andthen/orelse/`//`)
    // handles it, as `.defined` does
    if (v.t == VT::Hash && v.hashKind == "Failure" && v.hash()) {
        (*const_cast<Value&>(v).hash())["handled"] = Value::boolean(true);
        return false;
    }
    return rtIsDefined(v);
}

bool Interpreter::methodMayYieldContainer(const std::string& name) {
    // the engine's own container accessors
    if (name == "AT-POS" || name == "AT-KEY" || name == "VAR" ||
        name == "BIND-POS" || name == "BIND-KEY" || name == "nl-in" || name == "nl-out")
        return true;
    for (auto& kv : classes_) {
        if (!kv.second) continue;
        for (auto& a : kv.second->attrs)
            if (a.pub && a.rw && a.name == name) return true;   // `has $.v is rw`
        auto mit = kv.second->methods.find(name);
        if (mit != kv.second->methods.end() && mit->second.code() && mit->second.code()->ci().retRw)
            return true;                                        // `method m() is rw`
    }
    return false;
}

bool Interpreter::rwCandidateBinds(const Value& cand, const std::vector<ExprPtr>* rwArgs) {
    if (!rwArgs || !cand.code() || !cand.code()->ci().params) return false;
    size_t pi = 0;
    for (auto& p : *cand.code()->ci().params) {
        if (p.invocant) continue;
        if (p.slurpy) break;
        if (p.named) continue;
        while (pi < rwArgs->size() && syntacticNamedPair((*rwArgs)[pi].get())) pi++;   // no position
        if (pi >= rwArgs->size()) break;
        const Expr* ae = (*rwArgs)[pi].get();
        if (!ae || ae->kind == NK::Pair || (ae->kind == NK::Unary && static_cast<const Unary*>(ae)->op == "|")) break;
        if (p.isRw && ae->kind == NK::VarExpr) return true;
        pi++;
    }
    return false;
}

bool Interpreter::rwCandidateRejects(const Value& cand, size_t nargs,
                                     const std::vector<ExprPtr>* rwArgs, const ValueList* vals) {
    (void)nargs;
    if (!rwArgs || !cand.code() || !cand.code()->ci().params) return false;
    size_t pi = 0;
    for (auto& p : *cand.code()->ci().params) {
        if (p.invocant) continue;
        if (p.slurpy) break;      // mirrors setupRwLinks' positional indexing
        if (p.named) continue;
        // a named argument is no position, wherever it is written; `|%init`
        // flattens, and after it expressions and positions stop lining up
        // (`self.new($s.Str, |%init)`)
        while (pi < rwArgs->size() && syntacticNamedPair((*rwArgs)[pi].get())) pi++;
        if (pi >= rwArgs->size()) break;
        if (const Expr* a0 = (*rwArgs)[pi].get()) {
            if (a0->kind == NK::Pair) break;
            if (a0->kind == NK::Unary && static_cast<const Unary*>(a0)->op == "|") break;
        }
        Expr* ae = (*rwArgs)[pi].get();
        // …and a METHOD CALL whose name cannot name a container is a value too.
        // Rakudo decides this on the thing actually passed: `f($obj.rwattr)`
        // reaches an `is rw` candidate and `f($str.Str)` does not.
        bool neverCont = argIsNeverContainer(ae) ||
                         (ae && ae->kind == NK::MethodCall &&
                          !static_cast<MethodCall*>(ae)->meta &&
                          !static_cast<MethodCall*>(ae)->methodExpr &&
                          !static_cast<MethodCall*>(ae)->hyper &&
                          !methodMayYieldContainer(static_cast<MethodCall*>(ae)->method));
        // …and so is a SIGILLESS name bound to a bare value (`my \d =
        // DateTime.new(…)`), where one bound to a variable is that variable's
        // container (`my \x = $y`) and stays eligible
        if (p.isRw && !neverCont && ae && ae->kind == NK::NameTerm && tctx().cur)
            if (const Value* bv = tctx().cur->find(static_cast<const NameTerm*>(ae)->name))
                neverCont = bv->readonly && bv->immutableBind;
        if (p.isRw && neverCont) return true;
        // a NATIVE `is rw` parameter binds only a native container: `int $rw is rw`
        // does not take an Int variable (it could not write back through it)
        if (p.isRw && vals && pi < vals->size() && !p.type.empty() && p.type != "str" &&
            ascii::islower((unsigned char)p.type[0]) && isNativeScalarName(p.type) &&
            !(*vals)[pi].natBits() && !(*vals)[pi].natFloat)
            return true;
        pi++;
    }
    return false;
}

// Rakudo hands a method call's invocant over as it is, container and all, and a
// sub called in its place takes it as its first argument: `sub up($s is rw)`
// called as `$d.&up` assigns `$d`, and DateTime::Timezones' fallbacks upgrade a
// `$dt` to a time-zone-aware DateTime that way. The expressions are only LENT
// (the AST owns them): taken back before the vector goes.
Value Interpreter::callInvocantFirst(const Value& code, const Value& inv, const ValueList& args,
                                     Expr* invExpr, const std::vector<ExprPtr>* argExprs) {
    ValueList ca; ca.reserve(args.size() + 1);
    ca.push_back(inv);
    for (auto& a : args) ca.push_back(a);
    // (a METHOD takes its invocant's expression from tctx(), not from rwArgs)
    if (!invExpr || code.t != VT::Code || !code.code() || code.code()->ci().isMethod)
        return callCallable(code, std::move(ca));
    struct Borrow {
        std::vector<ExprPtr> v;
        ~Borrow() { for (auto& p : v) (void)p.release(); }
    } b;
    b.v.emplace_back(invExpr);
    if (argExprs) for (auto& e : *argExprs) b.v.emplace_back(e.get());
    return callCallable(code, std::move(ca), &b.v);
}

// …and the tctx() invocant expression a method call left, when it is THIS
// invocant's: a built-in that dispatches a method of its own leaves the outer
// call's in place. A variable must still hold this very value; anything else
// is lent only when it can be no container, which can only refuse an `is rw`
// candidate. nullptr when neither holds.
Expr* Interpreter::liveInvocantExpr(const Value& inv) {
    Expr* ie = tctx().rwInvocantExpr;
    if (!ie || argIsNeverContainer(ie)) return ie;
    if (ie->kind == NK::MethodCall) {
        auto* imc = static_cast<MethodCall*>(ie);
        return !imc->meta && !imc->methodExpr && !imc->hyper && !methodMayYieldContainer(imc->method) ? ie : nullptr;
    }
    if ((ie->kind == NK::VarExpr || ie->kind == NK::NameTerm) && tctx().cur) {
        const std::string nm = ie->kind == NK::VarExpr ? std::string(static_cast<VarExpr*>(ie)->name)
                                                       : std::string(static_cast<NameTerm*>(ie)->name);
        if (const Value* held = tctx().cur->find(nm))
            if (whichOf(*held->deref()) == whichOf(inv)) return ie;
    }
    return nullptr;
}

// A DateTime meeting a plain NUMBER is its Instant, as in Rakudo: `$dt + 60`
// is Instant:70, `$dt * 2` a Num, `$dt == 10` asks the Instant. The native arm
// of evalBinary numified it to 0 (and `+` moved it by seconds); only a
// Duration moves one. And an object of a class DERIVING DateTime
// (DateTime::Timezones' own) takes Rakudo's operators as they are written,
// through its OWN methods: a move is `$a.new($a.Instant ± $b).in-timezone(
// $a.timezone)`, so its class builds the answer, and a difference or a
// comparison goes by the Instants — `$dt - $day` was a Num. nullopt when the
// operands are none of these, or the operator is not a numeric one.
std::optional<Value> Interpreter::dateTimeArith(const std::string& op, const Value& l, const Value& r) {
    static const std::unordered_set<std::string> kNumeric = {
        "+", "-", "*", "/", "%", "**", "==", "!=", "<", ">", "<=", ">=", "<=>"};
    auto dtObj = [](const Value& v) {
        return v.t == VT::Object && v.obj() && v.obj()->cls && v.obj()->boxed().hashKind == "DateTime";
    };
    auto isDT = [&](const Value& v) { return (v.t == VT::Hash && v.hashKind == "DateTime") || dtObj(v); };
    auto real = [](const Value& v) { return v.t == VT::Int || v.t == VT::Num || v.t == VT::Rat; };
    auto number = [&](const Value& v) { return real(v) && v.hashKind != "Duration" && v.hashKind != "Instant"; };
    // `eqv` with a DateTime of a subclass: the same class, and the same moment
    // (Rakudo's `$a.WHAT =:= $b.WHAT && $a == $b`)
    if (op == "eqv" && (dtObj(l) || dtObj(r))) {
        auto cls = [&](const Value& v) { return dtObj(v) ? v.obj()->cls->name : std::string("DateTime"); };
        if (!isDT(l) || !isDT(r) || cls(l) != cls(r)) return Value::boolean(false);
        return applyBinOp("==", methodCall(l, "Instant", ValueList{}), methodCall(r, "Instant", ValueList{}));
    }
    if (!kNumeric.count(op)) return std::nullopt;
    if ((isDT(l) && number(r)) || (isDT(r) && number(l))) {
        const Value a = isDT(l) ? methodCall(l, "Instant", ValueList{}) : l;
        const Value c = isDT(r) ? methodCall(r, "Instant", ValueList{}) : r;
        Value res = applyBinOp(op, a, c);
        tagTemporal(op, a, c, res);   // (as evalBinary's Instant algebra tags it)
        return res;
    }
    const bool lo = dtObj(l), ro = dtObj(r);
    if (!lo && !ro) return std::nullopt;
    // the Instant as a bare number, as the native arm reads it, so that what
    // is computed is tagged only once, at the end
    auto inst = [&](const Value& v) { Value i = methodCall(v, "Instant", ValueList{}); i.hashKind = ""; return i; };
    auto move = [&](const Value& dt, const Value& by, const std::string& how) {
        Value b = by; b.hashKind = "";
        Value at = applyArith(how, inst(dt), b);
        at.hashKind = "Instant";
        // …built by the object's CLASS, not by the DateTime it boxes
        Value moved = methodCall(Value::typeObj(dt.obj()->cls->name), "new", ValueList{at});
        return methodCall(moved, "in-timezone", ValueList{methodCall(dt, "timezone", ValueList{})});
    };
    if ((op == "+" || op == "-") && lo && real(r) && r.hashKind == "Duration") return move(l, r, op);
    if (op == "+" && ro && real(l) && l.hashKind == "Duration") return move(r, l, "+");
    if (!isDT(l) || !isDT(r)) return std::nullopt;
    if (op == "-") {
        Value diff = applyArith("-", inst(l), inst(r));
        if (diff.t == VT::Num && std::isfinite(diff.n)) diff = methodCall(diff, "Rat", ValueList{});
        diff.hashKind = "Duration";
        return identify(diff);
    }
    if (op == "+" || op == "*" || op == "/" || op == "%" || op == "**") return std::nullopt;
    return applyBinOp(op, inst(l), inst(r));
}

// A DateTime that a subclassed DateTime's own methods answer is one of the
// subclass (DateTime::Timezones' `.later(:1day)` is one of its DateTimes):
// Rakudo clones the invocant for these five, attributes and all, and makes a
// bare one of the class for `.later` and `.earlier`. `r` as it is otherwise.
Value Interpreter::rewrapDerivedDateTime(const Value& inv, const std::string& m, Value r) {
    if (r.t != VT::Hash || r.hashKind != "DateTime" || inv.obj()->boxed().hashKind != "DateTime") return r;
    const bool clones = m == "in-timezone" || m == "utc" || m == "local" || m == "truncated-to" || m == "clone";
    if (!clones && m != "later" && m != "earlier") return r;
    auto od = makePayload<ObjectData>();
    if (clones) *od = *inv.obj();
    else od->cls = inv.obj()->cls;
    od->hasBoxed = true;
    od->boxed() = r;
    return Value::object(od);
}

// `DateTime.^find_method('in-timezone').wrap(…)`. A BUILT-IN method has no
// Callable for the wrap to go on — its dispatch is C++, and the method object
// `^find_method` answers is made on the spot — so the wrap went on that object
// and nothing ever called it. The wrapped method is one made for the purpose
// and parked in builtinExt_, where dispatch looks for a built-in type's methods
// ahead of its own (augment's table), so every DateTime sees the wrap, as in
// Rakudo. Its body is the built-in, reached past that table with skipOwn: a
// callsame in the wrapper lands on the core method, not back in the wrapper.

Value Interpreter::wrapBuiltinMethod(const std::string& type, const std::string& name, const Value& wrapper) {
    Value& slot = extMethodsFor(type)[name];
    if (slot.t != VT::Code || !slot.code()) {
        Value code; code.t = VT::Code; code.setCode(makePayload<Callable>());
        code.code()->ciM().name = name; code.code()->ciM().isMethod = true; code.code()->ciM().pkg = type;
        code.code()->ciM().builtin = [name](Interpreter& I, ValueList& a) -> Value {
            if (a.empty()) return Value::any();
            Value inv = a[0]; ValueList rest(a.begin() + 1, a.end());
            return I.methodCall(inv, name, rest, nullptr, /*skipOwn=*/true);
        };
        slot = code;
    }
    slot.code()->coldM().wrappers.push_back(wrapper);
    g_anyWrap.store(true, std::memory_order_relaxed);
    noteSymbolMutation("routine .wrap of a built-in method");
    Value h = Value::makeHash(); h.hashKind = "WrapHandle";
    (*h.hash())["routine"] = slot;     // what .unwrap / .restore take it off again
    (*h.hash())["wrapper"] = wrapper;
    return h;
}

// A raw/rw SLURPY's elements, re-made as the arguments' containers: a `$x`
// argument gives $x's cell, an `@a` argument its elements' slots, in order.
// Only when every remaining argument is one of those (or a plain value that
// stays one element): anything that could flatten to an unknown count leaves
// the slurpy holding values, as before.
void Interpreter::bindSlurpyContainers(const Param& p, std::shared_ptr<Env>& env,
                                       const std::vector<ExprPtr>* rwArgs, size_t from) {
    Value* sv = env->local(p.name);
    if (!sv || sv->t != VT::Array || !sv->arr()) return;
    ValueList els = *sv->arr();
    size_t k = 0;
    bool any = false;
    for (size_t i = from; i < rwArgs->size(); i++) {
        const Expr* ae = (*rwArgs)[i].get();
        if (!ae) return;
        if (ae->kind == NK::Pair) continue;                     // a named argument
        if (ae->kind == NK::Unary && static_cast<const Unary*>(ae)->op == "|") return;
        if (ae->kind == NK::VarExpr) {
            const std::string& n = static_cast<const VarExpr*>(ae)->name;
            if (n.size() > 1 && n[0] == '@') {
                Value* av = tctx().cur->find(n);
                if (!av || av->t != VT::Array || !av->arr() || av->isList || av->ext()) return;
                auto arr = av->arrS();
                for (size_t j = 0; j < arr->size(); j++, k++) {
                    if (k >= els.size()) return;
                    els[k] = makeArraySlotProxy(arr, j);
                }
                any = any || !arr->empty();
                continue;
            }
            if (n.size() > 1 && n[0] == '$') {
                if (k >= els.size()) return;
                Value c;
                if (containerElemFor(ae, c)) { els[k] = std::move(c); any = true; }
                k++;
                continue;
            }
            return;                                             // `%h` and the rest spread
        }
        if (ae->kind == NK::IntLit || ae->kind == NK::StrLit || ae->kind == NK::NumLit ||
            ae->kind == NK::InterpStr || ae->kind == NK::Index || ae->kind == NK::MethodCall) {
            Value c;
            if (k < els.size() && quietContainer(ae, c)) { els[k] = std::move(c); any = true; }
            else if (ae->kind == NK::MethodCall) return;        // (a call: unknown count)
            k++;
            continue;
        }
        return;                                                 // a call, a range: unknown count
    }
    if (!any || k != els.size()) return;
    *sv->arr() = std::move(els);
    sv->markHoldsContainers();
}

// `*@l` bound from arguments that are all plain VALUES — literals, operator
// and call results, nothing to flatten — keeps them as they came: each element
// is a value, not a container, and writing one dies (see setupRwLinks). One
// variable or list among them and Rakudo builds the slurpy afresh, every
// element in a container of its own; so it is all or nothing, never per
// element (`f($x, 2)` may write `@l[1]`, `f(1, 2)` may not).
void Interpreter::markSlurpyLiterals(const Param& p, std::shared_ptr<Env>& env,
                                     const std::vector<ExprPtr>* rwArgs, size_t from) {
    Value* sv = env->local(p.name);
    if (!sv || sv->t != VT::Array || !sv->arr() || sv->arr()->empty()) return;
    size_t count = 0;
    for (size_t i = from; i < rwArgs->size(); i++) {
        const Expr* ae = (*rwArgs)[i].get();
        if (!ae) return;
        switch (ae->kind) {
            case NK::Pair: continue;                            // a named argument
            case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit:
            case NK::InterpStr: case NK::AllomorphLit: case NK::Binary:
            case NK::ChainExpr: case NK::Ternary:
                break;
            case NK::Unary: {
                const std::string& op = static_cast<const Unary*>(ae)->op;
                if (op == "|" || op.rfind("ctx", 0) == 0) return;
                break;
            }
            case NK::Call:
                if (static_cast<const Call*>(ae)->callee) return;
                break;
            default: return;                                    // a variable, an element, a list…
        }
        count++;
    }
    // …and nothing flattened: one element per argument
    if (count != sv->arr()->size()) return;
    for (auto& e : *sv->arr()) {
        if ((e.t == VT::Array || e.t == VT::Hash) && !e.isList) return;   // a container after all
        if (e.t == VT::Array && e.arr() && e.isList && !e.itemized) return;
    }
    for (auto& e : *sv->arr()) { e.readonly = true; e.immutableBind = true; }
}

// ---- arguments flattened with `|` (FlatRw, InterpreterParts.h) -------------
FlatRw::FlatRw(Interpreter& I, const std::vector<ExprPtr>* rwArgs, const ValueList* args, size_t argOff)
    : I_(I), rw_(rwArgs), args_(args), argOff_(argOff), scope_(Interpreter::tctx().cur.get()) {
    if (!rwArgs) return;
    size_t lead = kNone;   // a named pair written ahead of the slip shifts the positions too
    for (size_t i = 0; i < rwArgs->size(); i++) {
        const Expr* a = (*rwArgs)[i].get();
        if (!a) continue;
        if (a->kind == NK::Unary && static_cast<const Unary*>(a)->op == "|") { from_ = std::min(lead, i); return; }
        if (lead == kNone && syntacticNamedPair(a)) lead = i;
    }
    lead_ = lead;
}
size_t FlatRw::writtenAfter(size_t pi) const {
    if (pi < lead_) return pi;
    size_t at = lead_;   // (`lead_` positionals stand before it)
    for (size_t k = lead_; at < rw_->size(); at++)
        if (!syntacticNamedPair((*rw_)[at].get()) && k++ == pi) break;
    return at;
}
FlatRw::FlatRw(Interpreter& I, const std::vector<ExprPtr>* rwArgs, Env* scope, size_t nPositional)
    : I_(I), rw_(rwArgs), args_(nullptr), argOff_(0), scope_(scope), have_(nPositional) {}

// Every argument in order: positionals in pos_, named ones in named_. A slip
// of unknown length (a call, a slice, a Range) is sized from the count
// of positionals the call was handed, when it is the only one; past a second,
// nothing is known.
void FlatRw::expand() {
    if (expanded_ || !rw_) return;
    expanded_ = true;
    size_t unknownAt = kNone;
    bool stop = false;
    for (auto& ep : *rw_) {
        Expr* a = ep.get();
        if (a && syntacticNamedPair(a)) {
            Src s;
            s.expr = static_cast<PairExpr*>(a)->value.get();
            s.key = static_cast<PairExpr*>(a)->key;
            named_.push_back(std::move(s));
        }
        else if (a && a->kind == NK::Unary && static_cast<Unary*>(a)->op == "|")
            slip(static_cast<Unary*>(a)->operand.get(), unknownAt, stop);
        else { Src s; s.expr = a; pos_.push_back(std::move(s)); }
        if (stop) break;
    }
    const bool counted = args_ || have_ != kNone;
    size_t have = have_ != kNone ? have_ : 0;
    if (args_) for (size_t i = argOff_; i < args_->size(); i++) if (!isNamedArg((*args_)[i])) have++;
    if (unknownAt == kNone) {
        // the call's own count is the check: a list item that was a Slip, or an
        // Empty, moved the positions, and then none past the slip is known
        if (counted && have != pos_.size()) pos_.resize(std::min(from_, pos_.size()));
        return;
    }
    if (!stop && counted && have >= pos_.size()) pos_.insert(pos_.begin() + (long)unknownAt, have - pos_.size(), Src{});
    else pos_.resize(unknownAt);
}

// What `|x` hands the call, part by part, as spreadSlipArg spreads it — read
// from the variable x names, so nothing is evaluated twice.
void FlatRw::slip(const Expr* x, size_t& unknownAt, bool& stop) {
    // `|($a, @b[0], 5)`: a List literal hands over its items, each one argument
    // (a Pair among them stays positional); `|` inside it slips further
    if (x && x->kind == NK::ListExpr) {
        for (auto& it : static_cast<const ListExpr*>(x)->items) {
            if (it && it->kind == NK::Unary && static_cast<const Unary*>(it.get())->op == "|")
                slip(static_cast<const Unary*>(it.get())->operand.get(), unknownAt, stop);
            else { Src s; s.expr = it.get(); pos_.push_back(std::move(s)); }
            if (stop) return;
        }
        return;
    }
    // `|\(@a[0], k => $x)`: a Capture literal is an argument list too
    if (x && x->kind == NK::Unary && static_cast<const Unary*>(x)->op == "capture") {
        auto part = [&](const Expr* it) {
            Src s;
            if (it && syntacticNamedPair(it)) {
                s.key = static_cast<const PairExpr*>(it)->key;
                s.expr = static_cast<const PairExpr*>(it)->value.get();
                named_.push_back(std::move(s));
            }
            else if (it && it->kind == NK::Unary && static_cast<const Unary*>(it)->op == "|")
                slip(static_cast<const Unary*>(it)->operand.get(), unknownAt, stop);
            else { s.expr = const_cast<Expr*>(it); pos_.push_back(std::move(s)); }
        };
        const Expr* in = static_cast<const Unary*>(x)->operand.get();
        if (in && in->kind == NK::ListExpr && !static_cast<const ListExpr*>(in)->parenned) {
            for (auto& it : static_cast<const ListExpr*>(in)->items) { part(it.get()); if (stop) return; }
        }
        else part(in);
        return;
    }
    const Value* v = nullptr;
    const std::string* name = x && x->kind == NK::VarExpr ? &static_cast<const VarExpr*>(x)->name
                            : x && x->kind == NK::NameTerm ? &static_cast<const NameTerm*>(x)->name : nullptr;
    if (name && scope_) v = scope_->find(*name);
    auto unknown = [&] { if (unknownAt != kNone) stop = true; else unknownAt = pos_.size(); };
    if (!v) return unknown();
    if (v->t == VT::Array && v->hashKind == "Capture" && !v->holdsContainers() && v->arr() && forwarded(*name, *v))
        return;
    if (v->t == VT::Whatever || v->t == VT::Code) { pos_.emplace_back(); return; }   // held: one argument
    if (v->t == VT::Array) {
        if (!v->arr() || v->ext()) return unknown();   // a lazy one: what it reifies is not known here
        // an element of a plain Array may be given a container of its own; a
        // List's, a typed or shaped array's, or one with a default may not
        const bool plain = !v->isList && v->hashKind.empty() && v->ofType().empty() && !v->elemDefault() &&
                           !(v->shape() && !v->shape()->empty());
        const ValueList& els = *v->arr();
        for (size_t j = 0; j < els.size(); j++) {
            const Value& e = els[j];
            Src s;
            if (isNamedArg(e)) {   // a Capture's named part
                s.key = e.s.str();
                if (e.pairLive()) s.cell = e.pairValS();
                named_.push_back(std::move(s));
                continue;
            }
            if (PRef<Value> c = cellOfProxy(&e)) s.cell = std::move(c);
            else if (e.isCell()) s.cell = e.cellS();
            else if (plain) { s.arr = v->arrS(); s.idx = j; }
            pos_.push_back(std::move(s));
        }
        return;
    }
    if (v->t == VT::Hash && v->hash() && (v->hashKind.empty() || v->hashKind == "Map")) {
        const bool plain = v->hashKind.empty() && v->ofType().empty() && !v->objKeyed;
        for (auto& kv : *v->hash()) {
            Src s;
            s.key = kv.first;
            if (plain) s.map = v->hashS();
            named_.push_back(std::move(s));
        }
        return;
    }
    if (v->t == VT::Pair) {
        Src s;
        s.key = v->s.str();
        if (v->pairLive()) s.cell = v->pairValS();
        named_.push_back(std::move(s));
        return;
    }
    if (v->t == VT::Object && v->obj() && v->obj()->hasBoxed && v->obj()->boxed().t == VT::Hash &&
        v->obj()->boxed().hash() && v->obj()->boxed().hashKind.empty()) {
        for (auto& kv : *v->obj()->boxed().hash()) { Src s; s.key = kv.first; named_.push_back(std::move(s)); }
        return;
    }
    // a Range and a Blob slip their elements: how many is the call's to say
    if (v->t == VT::Range || (v->t == VT::Str && (v->hashKind == "Blob" || v->hashKind == "Buf"))) return unknown();
    pos_.emplace_back();   // anything else slips as itself
}

// `|c` where c is a routine's `|c` capture: its parts are what that routine's
// own call was handed (past the positionals its signature took first, and the
// named ones it claimed), so their containers are where that call's arguments
// were. Its frame on callFrames names the expressions and the scope they were
// written in; a variable among them is found there, a flattened one as above.
bool FlatRw::forwarded(const std::string& name, const Value& cap) {
    Env* own = nullptr;
    if (!scope_->findRaw(name, &own) || !own) return false;
    const auto& frames = Interpreter::tctx().callFrames;
    const ExecContext::CallSite* cs = nullptr;
    for (size_t i = frames.size(); i-- > 0;)
        if (frames[i].calleeEnv == own) { cs = &frames[i]; break; }
    if (!cs || !cs->args || !cs->callerEnv || !cs->code || !cs->code->code() || !cs->code->code()->ci().params)
        return false;
    size_t before = 0;   // the positionals the signature took ahead of the capture
    bool found = false;
    for (auto& p : *cs->code->code()->ci().params) {
        if (p.invocant || p.named) continue;
        if (p.slurpy) { found = p.sigil == '\\' && p.slurpyKind == 0 && p.name == name; break; }
        before++;
    }
    if (!found) return false;
    size_t npos = 0;
    for (auto& e : *cap.arr()) if (!isNamedArg(e)) npos++;
    FlatRw outer(I_, cs->args, cs->callerEnv, before + npos);
    outer.expand();
    if (outer.pos_.size() != before + npos) return false;
    auto inOuter = [&](Src s) {   // an expression of the outer call is read in ITS scope, now
        if (!s.expr) return s;
        if (Value own; I_.varHoldsPlace(s.expr, outer.scope_, own)) {
            s.arr = makePayload<ValueList>(ValueList{std::move(own)});
            s.idx = 0;
            s.expr = nullptr;
            return s;
        }
        s.cell = I_.exprVarCell(s.expr, nullptr, outer.scope_);
        if (!s.cell && s.key.empty() && s.expr->kind == NK::Index) elementIn(outer.scope_, static_cast<Index*>(s.expr), s);
        s.expr = nullptr;
        return s;
    };
    for (size_t k = before; k < outer.pos_.size(); k++) pos_.push_back(inOuter(outer.pos_[k]));
    for (auto& e : *cap.arr()) {
        if (!isNamedArg(e)) continue;
        Src s;
        s.key = e.s.str();
        for (auto& o : outer.named_) if (o.key == s.key) s = o;   // the binder takes the last
        named_.push_back(inOuter(std::move(s)));
    }
    return true;
}

// `@a[0]`, `%h<k>` as an argument of the call `c` captured: the element there
void FlatRw::elementIn(Env* scope, Index* ix, Src& s) {
    if (!ix->base || !ix->index || ix->multiDim || ix->zen || !ix->adverb.empty() || !quietExpr(ix)) return;
    struct CurG { ExecContext& t; std::shared_ptr<Env> was; ~CurG() { t.cur = std::move(was); } } g{I_.tctx(), I_.tctx().cur};
    g.t.cur = std::shared_ptr<Env>(std::shared_ptr<Env>(), scope);   // (the frame is live: no owner needed)
    const Value b = I_.deproxy(I_.eval(ix->base.get())), k = I_.eval(ix->index.get());
    if (!b.ofType().empty() || b.elemDefault() || !b.hashKind.empty()) return;   // (as slip: a checked one stays a value)
    if (!ix->isHash && b.t == VT::Array && b.arr() && !b.isList && !b.ext() && !b.shape() && k.t == VT::Int && k.toInt() >= 0) {
        s.arr = b.arrS(); s.idx = (size_t)k.toInt();
    }
    else if (ix->isHash && b.t == VT::Hash && b.hash() && !b.objKeyed && (k.t == VT::Str || k.t == VT::Int)) {
        s.map = b.hashS(); s.key = hashSubKey(k, &b);
    }
}

// The container a source names. An element or entry that has none yet is
// given one, as `@a[0] := $x` leaves it: its value moves into a cell the slot
// then proxies, so the slot and whatever binds the cell are one container.
PRef<Value> FlatRw::cellOf(Src& s, bool make) {
    if (s.cell || s.expr) return s.cell;
    Value* sl = nullptr;
    if (s.arr) { if (s.idx < s.arr->size()) sl = &(*s.arr)[s.idx]; }
    else if (s.map) { auto it = s.map->find(s.key); if (it != s.map->end()) sl = &it->second; }
    if (!sl) return nullptr;
    if (PRef<Value> c = cellOfProxy(sl)) return s.cell = c;
    if (sl->isCell()) return s.cell = sl->cellS();
    if (!make || (sl->t == VT::Hash && sl->hashKind == "Proxy")) return nullptr;   // a user's Proxy: its own container
    s.cell = makePayload<Value>(*sl);
    *sl = makeSharedCellProxy(s.cell);
    made_.push_back(s);
    return s.cell;
}

// A slot made a container for one call holds a plain value again once the call
// is over: an element left a Proxy is something much of the engine still reads
// raw (sort, min, a hyper operator), where Rakudo's Scalar is invisible. Only
// a slot still proxying this cell is touched — one the call rebound, or a
// nested call's own, is left as it is — and one a shift moved is found again.
static void unflattenSlot(const FlatRw::Src& s) {
    auto ours = [&](const Value& v) { PRef<Value> c = cellOfProxy(&v); return c && c.get() == s.cell.get(); };
    Value* sl = nullptr;
    if (s.arr) {
        if (s.idx < s.arr->size() && ours((*s.arr)[s.idx])) sl = &(*s.arr)[s.idx];
        else for (auto& e : *s.arr) if (ours(e)) { sl = &e; break; }
    }
    else if (s.map) {
        auto it = s.map->find(s.key);
        if (it != s.map->end() && ours(it->second)) sl = &it->second;
    }
    if (sl) *sl = *s.cell;
}

void FlatRw::restore() {
    for (auto& s : made_) unflattenSlot(s);
    made_.clear();
}

void FlatRw::restoreAfter(std::shared_ptr<Env>& env) {
    for (auto& s : made_) env->x().rwUnflatten.push_back([s] { unflattenSlot(s); });
    made_.clear();
}

void FlatRw::unflatten(const std::shared_ptr<Env>& env) {
    if (!env->ex || env->ex->rwUnflatten.empty()) return;
    auto fs = std::move(env->ex->rwUnflatten);
    env->ex->rwUnflatten.clear();
    for (auto& f : fs) f();
}

Expr* FlatRw::expr(size_t pi) {
    expand();
    return pi < pos_.size() ? pos_[pi].expr : nullptr;
}

Value* FlatRw::cell(size_t pi) {
    expand();
    if (pi >= pos_.size()) return nullptr;
    PRef<Value> c = cellOf(pos_[pi]);
    return c ? c.get() : nullptr;
}

bool FlatRw::bindPositional(const Param& p, size_t pi, std::shared_ptr<Env>& env) {
    if (p.coerce || p.isCopy || p.name.empty()) return false;
    expand();
    if (pi >= pos_.size()) return false;
    Src& s = pos_[pi];
    if (PRef<Value> c = cellOf(s)) return I_.bindParamToCell(p, c, env);
    // (a Capture's part that is an element's own container: `\(@g[0][1])`)
    return !s.expr && s.arr && s.idx < s.arr->size() && I_.bindParamToProxy(p, (*s.arr)[s.idx], env);
}

// A named `is rw` / `is raw` whose LAST source (the binder takes the last) was
// flattened in — `|%h`, a Capture's named part, `|$pair` — binds to that
// entry's container. One written as a pair is linkNamedRw's.
bool FlatRw::bindNamed(const Param& p, std::shared_ptr<Env>& env) {
    if (from_ == kNone || p.name.size() < 2) return false;
    expand();
    const std::string key = !p.namedKey.empty() ? p.namedKey : p.name.substr(1);
    Src* last = nullptr;
    for (auto& s : named_)
        if (s.key == key || std::find(p.aliasKeys.begin(), p.aliasKeys.end(), s.key) != p.aliasKeys.end())
            last = &s;
    if (!last || last->expr) return false;
    if (p.name[1] == '!' || p.name[1] == '.' || p.coerce || p.isCopy) return true;
    if (PRef<Value> c = cellOf(*last)) I_.bindParamToCell(p, c, env);
    return true;
}

// `*@v is raw` holds the arguments' own containers (bindSlurpyContainers),
// flattened ones included.
bool FlatRw::slurpy(const Param& p, size_t pi, std::shared_ptr<Env>& env) {
    if (!at(pi) || !(p.isRaw || p.isRw) || p.sigil != '@' || p.name.empty()) return false;
    Value* sv = env->local(p.name);
    expand();
    if (!sv || sv->t != VT::Array || !sv->arr() || pi > pos_.size() || sv->arr()->size() != pos_.size() - pi)
        return true;   // flattening moved the elements: they stay values
    ValueList els = *sv->arr();
    bool any = false;
    for (size_t k = 0; k < els.size(); k++) {
        Src& s = pos_[pi + k];
        if (Value own; s.expr && I_.varHoldsPlace(s.expr, scope_, own)) { els[k] = std::move(own); any = true; continue; }
        PRef<Value> c = s.expr ? I_.exprVarCell(s.expr, nullptr, scope_) : cellOf(s);
        if (c) { els[k] = makeSharedCellProxy(std::move(c)); any = true; }
    }
    if (any) { *sv->arr() = std::move(els); sv->markHoldsContainers(); }
    return true;
}

// A Capture literal is the argument list it stands for, so each part holds the
// container its argument had, as a call would bind it: a variable's (`my $c =
// \($a); $c[0]++` steps $a, capture.t), and a slipped element's or entry's
// (`\(|@a)`, `\(|%h)`), given one of its own. A named `:$a` part already holds
// $a's container, the Pair sharing it; a Pair passed positionally stays a value.
void FlatRw::keepContainers(Value& list) {
    if (!rw_ || list.t != VT::Array || !list.arr()) return;
    expand();
    ValueList& parts = *list.arr();
    size_t npos = 0, nnamed = 0;
    for (auto& e : parts) (isNamedArg(e) ? nnamed : npos)++;
    if (npos != pos_.size()) return;   // where each part came from is not known
    bool holds = false;
    size_t k = 0, n = 0;
    for (auto& e : parts) {
        if (isNamedArg(e)) {
            Src* s = nnamed == named_.size() ? &named_[n++] : nullptr;
            if (s && !s->expr && !e.pairLive())
                if (PRef<Value> c = cellOf(*s)) { e.setPairVal(c); e.setPairLive(); }
            continue;
        }
        Src& s = pos_[k++];
        if (e.t == VT::Pair) continue;
        Value own;
        if (s.expr && I_.varHoldsPlace(s.expr, scope_, own)) { e = std::move(own); holds = true; }
        else if (PRef<Value> c = s.expr ? I_.exprVarCell(s.expr, nullptr, scope_) : cellOf(s)) {
            e = makeSharedCellProxy(std::move(c));
            holds = true;
        }
        else if (s.expr && scope_ == I_.tctx().cur.get() && I_.quietContainer(s.expr, own)) { e = std::move(own); holds = true; }
    }
    if (holds) list.markHoldsContainers();
}

Expr* FlatRw::linked(const std::shared_ptr<Env>& env, const std::string& name) {
    if (!env->ex) return nullptr;
    auto li = env->ex->rwLinks.find(name);
    return li != env->ex->rwLinks.end() ? li->second.first : nullptr;
}

// Bind hyper element slots: like setupRwLinks but the caller supplies container
// slots DIRECTLY (positional, aligned with the params); a null slot means the
// argument was immutable — assigning that param dies.
void Interpreter::setupRwSlots(const std::vector<Param>* params, std::shared_ptr<Env>& env,
                               const std::vector<Value*>* slots) {
    if (!params || !slots) return;
    size_t pi = 0;
    for (auto& p : *params) {
        if (p.named) continue;
        if (p.invocant) continue;  // an explicit `C:U:` invocant consumes no arg slot
        if (p.slurpy) break;
        if ((p.isRw || p.isRaw || p.sigil == '\\') && pi < slots->size()) {
            if (Value* s = (*slots)[pi]) {
                env->x().rwDirect[p.name] = s;
                Value* ip = env->local(p.name);
                env->x().rwSynced[p.name] = ip ? *ip : Value::any();
            }
            else env->x().rwDead.insert(p.name);
            anyRwLinks_ = true;
        }
        pi++;
    }
}

void refuseRwValue(const std::string& param, const Value& v) {
    throw RakuError{Value::typeObj("X::Parameter::RW"),
                    "Parameter '" + (param.empty() ? "<anon>" : param) + "' expects a writable container (variable) as an argument,\n"
                    "but got '" + v.gist() + "' (" + v.typeName() + ") as a value without a container."};
}

Value Interpreter::evalCondPlace(Expr* cond, CondPlace& at) {
    Value v;
    LoopView view{*this, true};
    at.e = cond;
    at.named = namedContainer(cond, v, at.place);
    return v;
}
void Interpreter::bindCondParams(const std::vector<Param>& ps, const Value& v, const CondPlace& at, std::shared_ptr<Env>& scope) {
    ValueList one{v};
    one[0].namedArg = false;
    bindParams(ps, one, scope, false, true);
    if (!wantsPlace(ps)) return;
    const Param& p = ps[0];
    const bool whole = at.named == Named::Found && wholeProxy(at.place);   // (an Array or a Hash is in no Scalar)
    if (p.slurpy) {   // `<-> *@x`: a list of the one container
        if (at.named == Named::Found && !whole && v.t != VT::Array && v.t != VT::Range) scope->define(p.name, containerArray(ValueList{at.place}));
        return;
    }
    const auto* u = at.e->kind == NK::Unary ? static_cast<const Unary*>(at.e) : nullptr;
    const bool value = argIsNeverContainer(at.e) || bareValueArg(at.e) || (u && (opEq(u->op, "++") || opEq(u->op, "--") || opEq(u->op, "so") || opEq(u->op, "not") ||
                              (u->op.size() == 1 && std::strchr("+-~?!^", u->op[0])))) ||
                       ((v.t == VT::Array || v.t == VT::Hash || v.t == VT::Range) && !v.itemized);
    if (whole || at.named == Named::None || (at.named == Named::Unknown && value)) refuseRwValue(p.name, v);
    for (size_t k = 1; k < ps.size(); k++)   // nothing is given for a second one, so no container
        if (ps[k].isRw && !ps[k].named && !ps[k].slurpy && (ps[k].optional || ps[k].defaultVal)) {
            const Value* d = ps[k].defaultVal ? scope->local(ps[k].name) : nullptr;
            refuseRwValue(ps[k].name, d ? *d : Value::typeObj("Mu"));
        }
    Value* own = p.subSig || p.name.empty() ? nullptr : scope->localRaw(p.name);
    if (!own || own->isCell() || p.sigil == '@' || p.sigil == '%') return;   // (those hold the Array itself)
    if (!sameArgValue(v, *own)) { own->readonly = own->immutableBind = true; return; }   // a coercion's new value
    if (at.named == Named::Found && !(at.e->kind == NK::VarExpr && bindArgCell(p, at.e, scope))) {   // (that one keeps the variable's name too)
        *own = at.place;
        scope->x().rwCelled.insert(p.name);
    }
}

// After a mutation through a variable target, push the new value through the
// caller's argument expression if the variable is a linked rw/raw param.
// `\target` bound to `@a[*;0;0]` and then assigned: the value is spread over
// the SLICE's slots, as `@a[*;0;0] = …` itself spreads it, rather than stored
// whole in the first one. True when `target` was such a slice and is done.
bool Interpreter::assignMultiDimSlice(Expr* target, const Value& rhs) {
    if (!target || target->kind != NK::Index) return false;
    auto* ix = static_cast<Index*>(target);
    if (!ix->multiDim || !ix->adverb.empty() || !ix->index || ix->index->kind != NK::ListExpr)
        return false;
    auto* dims = static_cast<ListExpr*>(ix->index.get());
    ValueList keys; bool anyMulti = false;
    for (auto& de : dims->items) {
        Value k = dimKey(de.get());
        if (k.t == VT::Array || k.t == VT::Range || k.t == VT::Whatever || isSliceBlock(k)) anyMulti = true;
        keys.push_back(k);
    }
    if (!anyMulti) return false;
    Value* root = lvalue(ix->base.get(), /*asInvocant=*/true);
    if (!root) return false;
    std::vector<ValueList> tuples = expandDimTuples(*root, keys);
    ValueList vs = (rhs.t == VT::Array || rhs.t == VT::Range) ? rhs.flatten() : ValueList{rhs};
    size_t vi = 0;
    for (auto& tup : tuples) {
        Value* node = root;
        for (size_t d2 = 0; d2 < tup.size(); d2++) {
            if (node->t == VT::Hash || (ix->isHash && d2 + 1 == tup.size() && node->t != VT::Array)) {
                if (node->t != VT::Hash) *node = Value::makeHash();
                node = &(*node->hash())[tup[d2].toStr()];
            } else {
                if (node->t != VT::Array) *node = Value::array();
                long long i = tup[d2].toInt();
                if (i < 0) negIndexThrow(i);
                if (i >= (1LL << 20)) growToIndexCheck(i);   // (an index past the machine's memory)
                while ((long long)node->arr()->size() <= i) node->arr()->push_back(Value::hole());
                node = &(*node->arr())[i];
            }
        }
        *node = vi < vs.size() ? vs[vi] : Value::any();
        vi++;
    }
    return true;
}

void Interpreter::rwWriteThrough(Expr* target) {
    if (!target) return;
    std::string name;
    if (target->kind == NK::VarExpr) name = static_cast<VarExpr*>(target)->name;
    else if (target->kind == NK::NameTerm) name = static_cast<NameTerm*>(target)->name;
    else return;
    Env* e = tctx().cur.get();
    while (e && !e->local(name)) e = e->parent.get();
    if (!e) return;
    if (e->ex && e->ex->rwDead.count(name))
        throw RakuError{Value::typeObj("X::Assignment::RO"),
                        "Cannot modify an immutable value"};
    auto dit = e->xr().rwDirect.find(name);
    if (dit != e->xr().rwDirect.end()) {
        // the copy and the store under their slots' stripes (torn-copy contract):
        // the parameter may be written from a worker the callee started
        Value v;
        { Value* src = e->local(name); ParStripe rs(*this, src); v = *raceR(src); }
        { ParStripe ws(*this, dit->second); raceW(dit->second) = v; }
        { ParStripe ss(*this, e); e->x().rwSynced[name] = v; }   // read by copyOutRw on the caller's thread
        return;
    }
    if (!e->ex || e->ex->rwLinks.empty()) return;
    auto it = e->ex->rwLinks.find(name);
    if (it == e->ex->rwLinks.end()) return;
    Value v;
    { Value* src = e->local(name); ParStripe rs(*this, src); v = *raceR(src); }   // as above
    auto savedCur = tctx().cur;
    tctx().cur = it->second.second; // the caller's scope, where the arg expr lives
    // ONE hop only: write through to the caller's slot. Chaining further up on
    // every write is quadratic where an `is rw` cursor is threaded through a
    // recursion — JSON::Fast's `int $pos is rw` down parse-obj/array/value made
    // deep input O(n^2) — and it is redundant while the frames are live, since
    // each frame's return-time copyOutRw carries the write on up. (The
    // after-return closure case — IO::Capture::Simple's captured `$*OUT` writing
    // two rw hops away once the frames have gone — is NOT served by this path;
    // it needs the container model, big-area #2, and stays open.)
    // (an element of a native array takes what its alias holds as `+=` would:
    // an `int` parameter's tags already judged it, a `str` one's is judged here)
    // …and an element of a TYPED one answers to its element type, as its own
    // Scalar would (#184): `sub f($x is rw) { $x = "s" }; f(@ints[0])` dies in
    // the assignment. The parameter then holds what the element does, so the
    // return-time copy-out has nothing to put back; a Nil the callee stored
    // reads as the element's default, which is what reached it.
    std::string natT;
    Value g = elemGuardAt(peelIncDec(it->second.first), &natT);
    if (!natT.empty())
        try { nativeElemStore(natT, v, 'o'); } catch (...) { tctx().cur = savedCur; throw; }
    else if (g.t == VT::Array) {
        Value* src = e->local(name);
        try { v = elemAliasStore(g, std::move(v)); }
        catch (...) {
            Value held;
            try { if (Value* lv = lvalue(peelIncDec(it->second.first))) held = *lv; } catch (...) {}
            tctx().cur = savedCur;
            if (src) { ParStripe ws(*this, src); raceW(src) = held; }
            throw;
        }
        if (src) { ParStripe ws(*this, src); raceW(src) = v; }
    }
    Value place;   // a place in native memory (a CArray's element, a struct's field): its refusal is the caller's
    try {
        Expr* tgt = peelIncDec(it->second.first);
        if (!assignMultiDimSlice(tgt, v))
            if (Value* lv = lvalue(tgt)) {
                bool through = false;   // an element that is a Proxy takes it through STORE, with no stripe held
                {
                    ParStripe ws(*this, lv);
                    if (ncIsPlace(*lv)) place = *lv;
                    else if (tgt->kind == NK::Index) through = true;
                    else raceW(lv) = v;
                }
                if (through) storeThrough(*lv, v);
            }
    } catch (...) {}
    tctx().cur = savedCur;
    if (place.t == VT::Hash) proxyStore(place, v);
    // …and the ORIGINAL container behind the chain, when the hop above is not
    // it. While the frames are live the hop suffices — the intermediate frame
    // reads a fresh value, and its return-time copyOutRw carries the write on —
    // but a closure that writes AFTER they returned has only this: IO::Capture::
    // Simple's captured `$*OUT` prints into a parameter two `is rw` hops away
    // long after capture_on and capture_stdout_on are gone. One more write, not
    // a chain walk: setupRwLinks resolved the root once, at bind time.
    auto rt = e->ex->rwRoots.find(name);
    if (rt != e->ex->rwRoots.end()) {
        tctx().cur = rt->second.second;
        try { if (Value* lv = lvalue(peelIncDec(rt->second.first))) { ParStripe ws(*this, lv); raceW(lv) = v; } } catch (...) {}
        tctx().cur = savedCur;
    }
    // under the frame's stripe: a worker the callee started writes through
    // here while the caller's copyOutRw reads the map on return
    { ParStripe ss(*this, e); e->x().rwSynced[name] = v; }
}
// The C3 linearization of a class's CLASS ancestors (composed roles are not
// ancestors): the class, then the merge of its parents' linearizations and the
// parent list itself. `ok` turns false when no consistent order exists
// (`class confused is vh is hv` over `hv is h is v` / `vh is v is h`).
std::vector<ClassInfo*> c3Linearize(ClassInfo* c, bool& ok) {
    ok = true;
    std::vector<ClassInfo*> out;
    if (!c) return out;
    std::vector<ClassInfo*> parents;
    if (c->parent && !c->parent->isRole) parents.push_back(c->parent.get());
    for (auto& p : c->extraParents) if (p && !p->isRole) parents.push_back(p.get());
    std::vector<std::vector<ClassInfo*>> seqs;
    for (auto* p : parents) {
        bool pok = true;
        seqs.push_back(c3Linearize(p, pok));
        if (!pok) ok = false;
    }
    seqs.push_back(parents);
    out.push_back(c);
    for (;;) {
        bool any = false;
        for (auto& sq : seqs) if (!sq.empty()) { any = true; break; }
        if (!any) break;
        ClassInfo* pick = nullptr;
        for (auto& sq : seqs) {
            if (sq.empty()) continue;
            ClassInfo* cand = sq.front();
            bool inTail = false;
            for (auto& other : seqs)
                for (size_t i = 1; i < other.size() && !inTail; i++) if (other[i] == cand) inTail = true;
            if (!inTail) { pick = cand; break; }
        }
        if (!pick) { ok = false; break; }
        out.push_back(pick);
        for (auto& sq : seqs) if (!sq.empty() && sq.front() == pick) sq.erase(sq.begin());
    }
    return out;
}

Value Interpreter::evalInterp(InterpStr* s) {
    // "…" with nothing interpolated is one literal part: its own Value, built
    // once (StrLit::evalState), not a string made again from it every time
    if (s->parts.size() == 1 && s->parts[0]->kind == NK::StrLit)
        return strLitValue(static_cast<StrLit*>(s->parts[0].get()));
    ValueList vals;
    vals.reserve(s->parts.size());
    for (auto& p : s->parts) {
        // a `{…}` part is a block: an error in it names its own line (left set when it throws)
        if (!p->blockPart || p->line <= 0) { vals.push_back(eval(p.get())); continue; }
        const int stmtLine = curLine_;
        curLine_ = p->line; vals.push_back(eval(p.get())); curLine_ = stmtLine;
    }
    // An undefined part warns naming where it came from (`$u`, `@a[2]`), as does
    // an array with an undefined element (`@a`): converted here, with its
    // expression in hand, and handed on as the "" it stands for.
    for (size_t i = 0; i < vals.size(); i++) {
        const Value& v = vals[i];
        bool undefEl = false;
        if (v.t == VT::Array && v.arr() && v.enumName().empty())
            for (auto& el : *v.arr()) if (el.t == VT::Any || el.t == VT::Type) { undefEl = true; break; }
        if (!(v.t == VT::Any || v.t == VT::Type || undefEl)) continue;
        UninitNameScope nm(*this, uninitNameOf(s->parts[i].get()));
        vals[i] = Value::str(strInStrContext(v));
    }
    return interpolate(vals);
}

// A defined value that is neither a list nor a hash: Any's subscript protocol
// makes it its own element 0 (`$a[0]`, `$a.AT-POS(0)`), whatever its type.
bool Interpreter::isItemValue(const Value& v) {
    return v.t != VT::Array && v.t != VT::Hash && v.t != VT::Type && v.t != VT::Any && v.t != VT::Nil && rtIsDefined(v);
}

// The type a scalar variable was declared with (`my Int $a`), "" for none.
std::string Interpreter::scalarVarType(const std::string& nm) {
    for (Env* en = tctx().cur.get(); en; en = en->parent.get()) {
        if (en->ex) {
            const auto& x = *en->ex;
            if (auto di = x.varDefault.find(nm); di != x.varDefault.end()) {
                auto ti = x.varDefaultType.find(nm);
                const Value& ty = ti != x.varDefaultType.end() ? ti->second : di->second;
                return ty.t == VT::Type && !x.varDefaultUntyped.count(nm) ? std::string(ty.s.str()) : std::string();
            }
        }
        if (en->local(nm)) break;
    }
    return {};
}

// …and any other index of it is out of range
void Interpreter::itemIndexOutOfRange(long long i) {
    throwTypedV("X::OutOfRange", {{"what", Value::str("Index")}, {"got", Value::integer(i)}, {"range", Value::str("0..0")}},
                "Index out of range. Is: " + std::to_string(i) + ", should be in 0..0");
}

// Interpolation is concatenation with the `infix:<~>` in scope: each part is
// asked for its `.Str`, and the parts are joined left to right by the program's
// own operator where it answers for the two operands (chainLinkUser, the
// question a written `$a ~ $b` asks), by the built-in where it does not. A part
// whose `method Str` answers something that is no Str stays what it is, so a
// `multi infix:<~>(Str() $a, A $b)` can take it (rakudo#6860). False, with
// nothing kept, when no link was the program's: the built-in join does it all.
bool Interpreter::interpolateUser(const ValueList& vals, Value& out) {
    static const std::string kConcat("~");
    // …but not in the body of an `infix:<~>` itself, where the join is the
    // built-in: `sub infix:<~>($a, $b) { "[$a|$b]" }` is the natural way to
    // write one, and asking the operator there calls it again for ever (which
    // Rakudo does from 2026.11 on: a program that never ends is no reference).
    if (const Value* r = lexicalRoutineVal(); r && r->t == VT::Code && r->code() && r->code()->ci().name == "infix:<~>")
        return false;
    ValueList parts;
    parts.reserve(vals.size());
    for (auto& v : vals)
        parts.push_back(v.t == VT::Object && v.obj() && v.obj()->cls && v.obj()->cls->findMethod("Str")
                            ? methodCall(v, "Str", ValueList{}) : Value::str(strInStrContext(v)));
    bool user = false;
    Value acc = parts[0];
    for (size_t i = 1; i < parts.size(); i++) {
        Value link;
        if (chainLinkUser(kConcat, acc, parts[i], link)) { acc = std::move(link); user = true; continue; }
        std::string joined = strInStrContext(acc);
        nfcAppendPart(joined, strInStrContext(parts[i]), parts[i]);
        acc = Value::str(std::move(joined));
    }
    if (user) out = std::move(acc);
    return user;
}

// An interpolation over parts already evaluated — evalInterp's, and a --cnp
// kernel's (rk_cnp_call), so the two cannot answer differently.
// Evaluate the parts first: a JUNCTION part autothreads the WHOLE string —
// `my $j = 1|2; "v=$j"` is any("v=1", "v=2") in Rakudo, not "v=12".
// Interpolation is concatenation, and infix ~ already autothreads; gluing the
// eigenstates together instead silently produced text no engine would print.
Value Interpreter::interpolate(ValueList& vals) {
    static const std::string kConcat("~");
    if (vals.size() > 1 && (lexShadowPossible(kConcat) || boundInfixPossible(kConcat))) {
        Value out;
        if (interpolateUser(vals, out)) return out;
    }
    bool anyJ = false;
    for (size_t vi = 0; vi < vals.size(); vi++) {
        anyJ = anyJ || isJunction(vals[vi]);
        // a binary buffer has no string form: `"Foo: $buf"` is X::Buf::AsStr
        const Value& bv = vals[vi];
        if (bv.t == VT::Str && (bv.hashKind == "Buf" || bv.hashKind == "Blob") &&
            bv.enumName() != "utf8" && bv.enumName() != "utf16" && bv.enumName() != "utf32")
            throwTyped("X::Buf::AsStr", {{"method", "Str"}},
                       "Cannot use a " + std::string(bv.hashKind.c_str()) + " as a string, but you called the Str method on it");
    }
    if (anyJ) {
        // Expand one junction per recursion, substituting each eigenstate back in.
        // The KIND picks the order: all/none thread OUTSIDE any/one, which is how
        // the general infix autothreader nests `(1|2) + (3&4)` and matches Rakudo.
        // (Rakudo's `~` with two MIXED kinds nests differently again — an exotic
        // grouping this deliberately does not chase.)
        std::function<Value(ValueList&)> expand = [&](ValueList& parts) -> Value {
            size_t idx = parts.size(); bool idxTight = false;
            for (size_t k = 0; k < parts.size(); k++) {
                if (!isJunction(parts[k])) continue;
                bool tight = parts[k].enumName() == "all" || parts[k].enumName() == "none";
                if (idx == parts.size() || (tight && !idxTight)) { idx = k; idxTight = tight; }
                if (idxTight) break; // leftmost all/none wins outright
            }
            if (idx == parts.size()) {
                std::string acc;
                for (auto& v : parts) nfcAppendPart(acc, strInStrContext(v), v);
                return Value::str(std::move(acc));
            }
            Value out = Value::array(); out.isList = true; out.setEnumName(parts[idx].enumName());
            Value jv = parts[idx]; // keep the junction alive while we substitute over it
            for (auto& eig : *jv.arr()) {
                parts[idx] = eig;  // an eigenstate may itself be a junction — recursion finds it
                Value sub = expand(parts);
                // Rakudo FLATTENS same-kind nesting in interpolation ("$a$b" with
                // two any-junctions is any(13, 14, 23, 24)) — though not for
                // arithmetic infixes, where it keeps any(any(…)) and we match that
                // separately. Splice same-kind children in.
                if (isJunction(sub) && sub.enumName() == out.enumName())
                    for (auto& e2 : *sub.arr()) out.arr()->push_back(e2);
                else out.arr()->push_back(sub);
            }
            parts[idx] = jv;
            return out;
        };
        ValueList parts(vals.begin(), vals.end());
        return expand(parts);
    }
    std::string out;
    // interpolation is a Str:D context too: "[$m]" with $m a `Str but R` is the
    // VALUE, not the role's .Str (an explicit $m.Str still dispatches)
    // NFG: combining marks compose across part boundaries
    for (auto& v : vals) nfcAppendPart(out, strInStrContext(v), v);
    return Value::str(std::move(out));
}

// A `return-rw` hands a container OUT of the routine, so a parameter that is
// rw-LINKED to the caller — `is rw`, `is raw`, or a sigilless `\c` — has to
// resolve to the CALLER's slot rather than this frame's copy. The frame's
// copy-out runs AT RETURN, before the caller's assignment ever happens, so a
// write to the local slot went nowhere: `sub f(\c) is rw { return-rw c }; my $a
// = 0; f($a) = 1` left $a at 0 while `c = 5` INSIDE f wrote through fine.
// Only this path resolves that way — inside the routine `lvalue()` must keep
// answering the local slot, or a read after a write would see a stale value.
// The link carries the caller's argument EXPRESSION and scope, which is the
// same pair the return-time write-back re-evaluates.
Value* Interpreter::lvalueThroughRw(Expr* e) {
    // Only the OUTERMOST entry clears the mirror list — the walk below calls
    // itself to follow the chain, and a nested clear would drop the hops the
    // outer call had already recorded.
    struct DepthG { int& d; ~DepthG() { --d; } };
    if (rwThroughDepth_ == 0) {
        tctx().rwMirror.clear(); tctx().rwMirrorSigil = 0; tctx().lvalueOutLocal = false;
        tctx().rwMirrorFrames.clear();   // (the last write-back has happened)
        tctx().lvalueOutCell.reset();
    }
    ++rwThroughDepth_;
    DepthG dg{rwThroughDepth_};
    // Only the outermost call is looking at the frame that is about to be
    // popped. The walk below re-enters with tctx().cur set to a CALLER's scope,
    // and those frames stay live — a variable of theirs is the destination of
    // the write, not a dangling local.
    const bool ownFrame = rwThroughDepth_ == 1;
    if (e && (e->kind == NK::NameTerm || e->kind == NK::VarExpr)) {
        const std::string& nm = e->kind == NK::NameTerm
                              ? static_cast<NameTerm*>(e)->name
                              : static_cast<VarExpr*>(e)->name;
        for (Env* en = tctx().cur.get(); en; en = en->parent.get()) {
            if (!en->local(nm)) continue;          // not this scope's variable
            if (!en->ex) break;
            auto it = en->ex->rwLinks.find(nm);
            if (it == en->ex->rwLinks.end()) break; // declared here, not rw-linked
            auto saved = tctx().cur;
            tctx().cur = it->second.second;          // the caller's scope
            Value* out = nullptr;
            // …and TRANSITIVELY: `h(\c) { return-rw g(c) }` links h's `c` to the
            // caller's argument, which may itself be a linked parameter one
            // frame further up. The chain is bounded by the live frames, and
            // unlike the return-time write-back — which walks one hop on
            // purpose, because chaining there is quadratic under a recursion
            // threading an `is rw` cursor — this runs once per `return-rw`.
            try { out = lvalueThroughRw(it->second.first); } catch (...) {}
            tctx().cur = saved;
            if (out) {
                // the sigil of the CALLER's argument decides whether the slot is
                // a container: `Crane.set(%i, …)` must leave %i a Hash
                Expr* ce = it->second.first;
                if (ce && ce->kind == NK::VarExpr) {
                    const std::string& cn = static_cast<VarExpr*>(ce)->name;
                    if (!cn.empty() && (cn[0] == '%' || cn[0] == '@'))
                        tctx().rwMirrorSigil = cn[0];
                }
                // The write now goes straight to the caller's container, which
                // leaves THIS frame's copy of the parameter behind: Crane's
                // `set` does `Crane::In.in(container, @path) = $value; container`
                // and returned the pre-assignment `{}`. Mirror the write into
                // the copies it travelled past: their own return-time write-back
                // would otherwise carry the stale value back down over it. The
                // first hop's copy is in the routine doing the `return-rw`, whose
                // frame is released when it returns, BEFORE the assignment
                // writes the mirror — so each slot keeps its frame (a frame held
                // elsewhere is not recycled: FramePool::release). Without it the
                // write landed in a recycled frame's variables, which musl's
                // allocator answered with SIGSEGV (rw-sub-lvalue.raku, linux-aarch64-musl).
                std::shared_ptr<Env> frame = tctx().cur;
                while (frame && frame.get() != en) frame = frame->parent;
                tctx().rwMirror.push_back(en->local(nm));
                tctx().rwMirrorFrames.push_back(std::move(frame));
                return out;
            }
            break;                                  // the caller's arg is no lvalue
        }
        // A local BOUND TO AN ELEMENT holds a Proxy, and its slot dies with the
        // frame the moment `return-rw` returns — so the pointer must not leave.
        // Crane's `at` is exactly that shape (`my $root := $container; $root :=
        // $root{$step}; return-rw $root`), and the caller wrote through the
        // dangling pointer into reused memory, then crashed reading the hash
        // back out of it. Flag it so the caller copies the VALUE instead: a
        // Proxy carries its own FETCH/STORE closures, so writing to the copy
        // still reaches the real container. Only a Proxy is treated this way —
        // every other slot keeps handing back its pointer, which is what an
        // outer lexical and an attribute need.
        // …and so does ANY local of this routine's OWN scope, Proxy or not. The
        // slot is in the frame that is about to be popped, so handing its
        // address out is a dangling write: `method AT-POS($p) is rw { my $val :=
        // callsame; $val }` — how PDF::COS::Tie::Array reads every element —
        // gave `$cs[0] = 'Lab'` a pointer into the dying frame, and the array
        // stayed empty. An outer lexical, an attribute and an rw-LINKED
        // parameter all still hand back their real pointer; only this call's own
        // declarations are copied out.
        // …and only for THIS routine's own frame: `sub f(\c) is rw { return-rw c }`
        // resolves `c` to the caller's `my $a`, and the recursive step above
        // arrives here with the caller's scope current. Copying THAT out sent
        // `f($a) = 1` to a temporary and left $a alone.
        bool ownScope = ownFrame;
        for (Env* en = tctx().cur.get(); en; en = en->parent.get()) {
            Value* slot = en->local(nm);
            if (!slot) {
                if (en->routineFrame) ownScope = false;   // past this call's scopes
                continue;
            }
            const bool linked = en->ex && en->ex->rwLinks.count(nm);
            // a CELL outlives the frame for as long as something holds it —
            // an `is rw` parameter's is the caller's own variable — so its
            // address may leave; the hold covers a cell only this frame had
            if (!linked) {
                Value* raw = en->localRaw(nm);
                if (raw && raw->isCell()) { tctx().lvalueOutCell = raw->cellS(); break; }
            }
            if (!linked &&
                (ownScope || (slot->t == VT::Hash && slot->hashKind == "Proxy")))
                tctx().lvalueOutLocal = true;
            break;
        }
    }
    Value* out = lvalue(e);
    // The caller copies a local's VALUE out (lvalueOutLocal), but only once
    // the call has returned, and by then the frame is back in the pool with
    // its variables cleared (FramePool::release): the copy read freed memory.
    // Take it now, while the frame is alive, into a cell the context holds.
    if (out && tctx().lvalueOutLocal) {
        tctx().lvalueOutCell = makePayload<Value>(*out);
        return tctx().lvalueOutCell.get();
    }
    return out;
}

// `$p.VAR.attr` where the container is a stamped Proxy SUBCLASS instance
// (`class History is Proxy { has @.history }`): the attribute's slot among
// the proxy's prefixed keys, and its sigil. Null for anything else. The
// variable is read raw — no FETCH runs to find its container.
Value* Interpreter::proxyAttrSlot(MethodCall* mc, char* sigilOut) {
    if (!mc || mc->meta || mc->hyper || mc->bang || mc->methodExpr || !mc->args.empty() || !mc->inv ||
        mc->inv->kind != NK::MethodCall) return nullptr;
    auto* vm = static_cast<MethodCall*>(mc->inv.get());
    if (vm->method != "VAR" || !vm->args.empty() || !vm->inv || vm->inv->kind != NK::VarExpr) return nullptr;
    Value* raw = tctx().cur ? tctx().cur->find(static_cast<VarExpr*>(vm->inv.get())->name) : nullptr;
    if (!raw || raw->t != VT::Hash || raw->hashKind != "Proxy" || !raw->hash()) return nullptr;
    auto ki = raw->hash()->find("\x01cls");
    if (ki == raw->hash()->end()) return nullptr;
    auto cit = classes_.find(ki->second.s);
    if (cit == classes_.end() || !cit->second) return nullptr;
    for (ClassInfo* ci = cit->second.get(); ci; ci = ci->parent.get())
        for (auto& at : ci->attrs)
            if (at.pub && at.name == mc->method) {
                if (sigilOut) *sigilOut = at.sigil;
                return &(*raw->hash())[std::string("\x01" "a") + at.sigil + "!" + at.name];
            }
    return nullptr;
}

// Does this assignment target name an `@` container — `@a`, an `@.a`
// attribute through its accessor (attrSigil, from the lvalue just taken), or
// an assignment whose own container is one? Such a container LIST-assigns
// what an OP= computes: `(@a ||= 42) += 10` leaves [11], not 11.
bool Interpreter::exprIsArrayContainer(Expr* e, char attrSigil) {
    while (e && e->kind == NK::Assign) {
        auto* a = static_cast<Assign*>(e);
        const std::string& op = a->op;
        const bool rOp = op.size() > 1 && op[0] == 'R' && op.back() == '=' &&
                         (op == "R=" || !ascii::isalnum((unsigned char)op[1]));
        e = rOp ? a->value.get() : a->target.get();
    }
    if (!e) return false;
    if (e->kind == NK::VarExpr) {
        const std::string& n = static_cast<VarExpr*>(e)->name;
        return !n.empty() && n[0] == '@';
    }
    return e->kind == NK::MethodCall && attrSigil == '@';
}

Value applyArith(const std::string& op, const Value& l, const Value& r);

// A `rx//` (or a bare `/…/` in value context) is a CLOSURE over the scope that
// built it: `sub mk($a) { rx/$a/ }` still matches $a's value after mk returns,
// because Rakudo re-reads the variable at match time from the regex's OWN
// lexical scope. rakupp interpolates at match time too, but against whatever
// scope is current then — so the variable was simply gone. Carry the creating
// scope on the value (only when the pattern actually names one, so ordinary
// regexes retain nothing).
// A retired Perl 5 metachar is a COMPILE-time error: Rakudo throws X::Obsolete
// when the regex is CONSTRUCTED, not when it is first matched. rakupp compiles
// lazily, which was invisible while a bare regex literal always matched — now
// that it evaluates to a Regex, `throws-like '/\Aabc/'` sees the silence.
// Only a pattern with NO interpolation is checked: its text is final, where an
// interpolating one is not known until the match. Memoised per pattern text, so
// a literal in a loop compiles for this check at most once.
static void rejectObsoleteRegex(const std::string& pat) {
    static std::mutex m;
    static std::map<std::string, std::string> seen;
    std::string obs;
    {
        std::lock_guard<std::mutex> lk(m);
        auto it = seen.find(pat);
        if (it != seen.end()) obs = it->second;
        else {
            rakupp::Regex rx(pat);
            obs = rx.ok() ? std::string() : rx.obsolete();
            seen.emplace(pat, obs);
        }
    }
    if (!obs.empty())
        throw RakuError{Value::typeObj("X::Obsolete"),
            "Unsupported use of " + obs + "; this Perl 5 metacharacter is gone in Raku"};
}
static Value regexClosingOver(std::string pat, const std::shared_ptr<Env>& sc) {
    const std::string& p = pat;   // (read before it moves into the Value)
    // (…and a CODE block, `{ … }` / `<?{ … }>`, reads the scope the regex was
    // written in, wherever it is matched: a lexical sub or variable there is
    // the one it calls (#147))
    const bool interp = rxNeedsScalarPass(p) || p.find('@') != std::string::npos;
    const bool closes = sc && (interp || rxHasCodeBlock(p));
    if (!sc || !interp) rejectObsoleteRegex(p);
    Value v = Value::regex(std::move(pat));
    if (closes) v.extM() = std::static_pointer_cast<void>(sc);
    return v;
}

// A bare regex literal as a VALUE, through the node's closed-pattern cache: a
// literal whose source has no '$'/'@' splices to itself and closes over
// nothing, so after the first evaluation the final pattern (obsolete-check
// passed) is published on the node and every later evaluation skips the
// splice copy, the two scans, and rejectObsoleteRegex's mutex+map probe —
// `if /\d/` in a loop paid all of that per iteration (REVIEW-3.7 batch 3).
Value Interpreter::regexLitValue(RegexLit* rl) {
    // an anonymous `rule {…}` or `token {…}` keeps its kind, which eval gives it:
    // `my $r = rule { a b }` and `f(rule { a b })` were a plain `rx//`
    if (!rl->declKind.empty()) return eval(rl);
    if (const void* p = rl->closedPat.get())
        return Value::regex(*static_cast<const std::string*>(p));
    Value v = regexClosingOver(spliceRegexVars(rl->pattern), tctx().cur);
    if (!v.ext() && !rxNeedsScalarPass(rl->pattern) &&
        rl->pattern.find('@') == std::string::npos && !rxHasCodeBlock(rl->pattern)) {
        auto* mine = new std::string(v.s.copyText());
        if (rl->closedPat.publish(mine) != mine) delete mine; // another thread won
    }
    return v;
}

// In value context (assignment RHS, colon-pair value), a bare `/pat/` is a Regex
// OBJECT, not an immediate match against $_ — so `:err(/pat/)` and `my $rx = /pat/`
// store a Regex that can be smartmatched later.
Value Interpreter::evalValueOf(Expr* e) {
    // …but an explicit `m//` matches even here: `my $m = m/b/` is the Match.
    if (e && e->kind == NK::RegexLit && !static_cast<RegexLit*>(e)->isM)
        return regexLitValue(static_cast<RegexLit*>(e));
    return eval(e);
}

Value Interpreter::iterationSourceOf(Value v) {
    // a Junction is ONE thing to iterate: `for any 1 { … }` sees the Junction
    if (isJunction(v)) { Value out = Value::array({v}); out.isList = true; return out; }
    // `for @a[3;2]` walks the six leaves, not the three rows.
    if (isMultiDimShaped(v)) { Value out = Value::array(shapedLeaves(v)); out.isList = true; return out; }
    if (v.t != VT::Object || !v.obj() || !v.obj()->cls) return v;
    if (v.obj()->cls->findMethod("pull-one")) return v;      // already an Iterator
    Value* itm = v.obj()->cls->findMethod("iterator");
    // a class built on an Array or a Hash (`class A is Array`) iterates the
    // container it boxes: `for self { … }` in its method walks the elements
    if (!itm && v.obj()->hasBoxed && !v.itemized &&
        ((v.obj()->boxed().t == VT::Array && v.obj()->boxed().arr() && v.obj()->boxed().enumType().empty()) ||
         (v.obj()->boxed().t == VT::Hash && v.obj()->boxed().hash() && v.obj()->boxed().hashKind.empty())))
        return v.obj()->boxed();
    if (!itm) return v;
    ValueList none;
    Value it = invokeMethod(*itm, v, none);
    if (it.t == VT::Object && it.obj() && it.obj()->cls && it.obj()->cls->findMethod("pull-one"))
        return it;
    if (it.t == VT::Hash && it.hashKind == "Iterator" && it.hash()) {
        auto items = it.hash()->find("items");
        if (items != it.hash()->end() && items->second.t == VT::Array && items->second.arr()) {
            long long pos = 0;
            auto p = it.hash()->find("pos");
            if (p != it.hash()->end()) pos = p->second.toInt();
            // An iterator over a sequence that is not produced yet — a gather,
            // `self.dir.iterator` in IO::Glob — has no items in its buffer until
            // something pulls: an untouched one is walked as the Seq it is, on
            // demand; a started one is produced first
            if (items->second.ext()) {
                if (pos <= 0) return items->second;
                forceLazy(items->second);
            }
            Value out = Value::array(); out.isList = true;
            for (size_t k = (size_t)std::max(0LL, pos); k < items->second.arr()->size(); k++)
                out.arr()->push_back((*items->second.arr())[k]);
            return out;
        }
    }
    return it.t == VT::Array || it.t == VT::Range ? it : v;
}

// A `for` over a value held in NO container iterates what the value's `.list`
// gives, as Rakudo's Any.iterator is `self.list.iterator`: a Channel's or a
// Supply's values, a Match's positional captures, the answer of a class's own
// `list`. `for mk-channel() { … }` ran once, with the Channel itself, and so
// did `for $in` over a `Channel $in` parameter (issue #146). An Array, a Range,
// a Hash and an Iterator are walked as they are, before this is asked.
// A value a `$` variable held keeps `itemized` wherever it goes, but none of
// these is Iterable, so Rakudo's container does not survive a routine's
// return, the binding of a typed parameter or a `:=`: `bare` says the loop's
// list is one of those, and then the flag is no container. Anywhere else it
// is (`for $($c)`, `for %h<c>` run once).
bool Interpreter::forListsValue(const Value& v, bool bare) {
    if (v.itemized && !bare) return false;
    if (v.t == VT::Hash) return v.hashKind == "Channel" || v.hashKind == "Supply";
    if (v.t == VT::Match) return true;
    return v.t == VT::Object && v.obj() && v.obj()->cls && !v.obj()->hasBoxed &&
           v.obj()->cls->findMethod("list") && !v.obj()->cls->findMethod("pull-one");
}
Value Interpreter::forListOf(const Value& v) {
    Value l = methodCall(v, "list", ValueList{});
    // (a Channel's list is lazy — each value is received as it is read —
    // so it is walked as it is, as `for @$c` walks it)
    if ((l.t == VT::Array && l.arr()) || l.t == VT::Range) { l.itemized = false; return l; }
    Value a = Value::array(); a.isList = true; a.arr()->push_back(l); return a;
}

// The values an object contributes when it is assigned to a `%` container —
// see g_objListItems. `.list` wins over `.iterator` (that is the order Rakudo
// reaches them in), and an attribute's `handles` counts as supplying either:
// delegation is how a wrapper class says "my contents are that attribute's".
// `handles *` deliberately does NOT count — it is a fallback for methods that do
// not otherwise exist, and every object already has a `.list`.
// `for values %h { … }` iterates the hash's values AS CONTAINERS: writing to the
// topic writes into the hash (Color clips its channels with
// `clip-to 0, $_, 255 for values %r`, an `is rw` sub that assigns to $_).
// Returns the hash's storage when the loop's source is exactly that shape —
// `values %h` or `%h.values` over a %-variable — and null otherwise.
// Rakudo's `.grep` hands back the SAME containers it was given (`is raw`), so
// `for %h.values.grep(*.starts-with('@')) { $_ = … }` writes into the hash. The
// alias recognisers below only know the bare sources, so peel one `.grep` off
// first and let the loop skip the elements the predicate rejects.
Expr* Interpreter::peelGrepFilter(Expr* listExpr, Expr*& pred) {
    pred = nullptr;
    if (!listExpr || listExpr->kind != NK::MethodCall) return listExpr;
    auto* mc = static_cast<MethodCall*>(listExpr);
    if (mc->method != "grep" || mc->args.size() != 1 ||
        mc->meta || mc->hyper || mc->maybe || mc->methodExpr) return listExpr;
    pred = mc->args[0].get();
    return mc->inv.get();
}

bool Interpreter::grepFilterKeeps(Expr* pred, const Value& v) {
    if (!pred) return true;
    auto env = makeSlabShared<Env>(); env->parent = tctx().cur;
    env->define("$_", v);
    auto saved = tctx().cur; tctx().cur = env;
    Value pv;
    try { pv = eval(pred); } catch (...) { tctx().cur = saved; throw; }
    tctx().cur = saved;
    return matcherAccepts(*this, v, pv);
}

// `for %h.pairs -> $p { $p.value += 100 }` — a Pair's VALUE is the hash's own
// container, so writing through it lands in the hash (Rakudo). Ours builds
// fresh Pairs, so the loop over this shape writes each one's value back. The
// hash itself is answered (not its map) so the Pair keeps an object key.
bool Interpreter::pairsAliasSource(Expr* listExpr, Value& out) {
    if (!listExpr || listExpr->kind != NK::MethodCall) return false;
    auto* mc = static_cast<MethodCall*>(listExpr);
    if (mc->method != "pairs" || !mc->args.empty() || mc->meta || mc->hyper || mc->maybe || mc->methodExpr)
        return false;
    if (!viewed(mc->inv.get(), out)) return false;
    // …and `@a.pairs` over a real Array, whose elements are containers too
    if (out.t == VT::Array) return out.arr() && !out.isList && !out.ext() && !isJunction(out);
    return out.t == VT::Hash && out.hash() && out.hashKind.empty();
}

PRef<ValueMap> Interpreter::valuesAliasSource(Expr* listExpr) {
    if (!listExpr) return nullptr;
    Expr* hashArg = nullptr;
    if (listExpr->kind == NK::Call) {
        auto* c = static_cast<Call*>(listExpr);
        if (c->name == "values" && c->args.size() == 1) hashArg = c->args[0].get();
    }
    else if (listExpr->kind == NK::MethodCall) {
        auto* mc = static_cast<MethodCall*>(listExpr);
        if (mc->method == "values" && mc->args.empty() && !mc->meta && !mc->hyper)
            hashArg = mc->inv.get();
    }
    else if (listExpr->kind == NK::Index) {   // `%h{*}`: every value, as `%h.values`
        auto* ix = static_cast<Index*>(listExpr);
        if (ix->isHash && !ix->multiDim && ix->adverb.empty() && ix->index && ix->index->kind == NK::Whatever &&
            !static_cast<WhateverExpr*>(ix->index.get())->hyper)
            hashArg = ix->base.get();
    }
    // `%h.values` — and equally `.values` on a $-scalar (usually the topic) that
    // HOLDS a hash: `with %p<a><b> { for .values { $_ = … } }` writes into the
    // very same storage, because a Hash Value shares its map.
    Value h;
    if (!viewed(hashArg, h) || h.t != VT::Hash || !h.hash() || !h.hashKind.empty()) return nullptr;
    return h.hashS();
}

// Does this loop source yield anything a write could land in? Rakudo's Array
// elements are containers, so almost any view of one aliases and a write to
// the topic reaches the array. These are the shapes that yield BARE VALUES,
// where Rakudo refuses the write outright with "Cannot assign to an immutable
// value" — and where ours, having nowhere to put it either, used to take it
// and drop it.
//
// A WHITELIST, deliberately. The honest test is "did this come from a
// container", which is the container/binding refactor; until then, marking a
// source immutable because we merely FAILED to find its alias would turn
// working programs into crashes — `for @a.grep(…) { $_ = 9 }` and
// `for f() { $_ = 9 }` (a sub returning `@g`) both alias under Rakudo and
// neither aliases here yet. So every rule below was checked to refuse only
// what Rakudo also refuses, and anything unrecognised stays as it was.
static bool literalOnlySource(const Expr* e) {
    if (!e) return false;
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit: case NK::AllomorphLit:
            return true;
        // An interpolated string BUILDS a Str, so the result is a fresh value
        // however the parts were computed — `for "$x" { $_ = 9 }` is refused
        // by Rakudo exactly as `for "abc"` is. No need to look inside. (A bare
        // `"abc"` parses as one of these, not as StrLit.)
        case NK::InterpStr:
            return true;
        // a Range yields fresh values whatever its endpoints are: `for ^8` and
        // `for $a..$b` hand out bare Ints, which Rakudo refuses to write through
        case NK::Range:
            return true;
        case NK::Unary:
            return static_cast<const Unary*>(e)->op == "^";
        case NK::ListExpr: {
            for (auto& it : static_cast<const ListExpr*>(e)->items)
                if (!literalOnlySource(it.get())) return false;
            return true;
        }
        case NK::ArrayLit: {
            // `<a b>` is a word LIST of bare values; `[1,2,3]` is an Array, and
            // its elements are containers — Rakudo runs `for [1,2,3] { $_ = 9 }`
            auto* al = static_cast<const ArrayLit*>(e);
            if (!al->isList) return false;
            for (auto& it : al->items)
                if (!literalOnlySource(it.get())) return false;
            return true;
        }
        case NK::MethodCall: {
            // a no-arg view of a literal is still bare values (`(1,2,3).reverse`).
            // With ARGS it could hand back anything a block names, so it is out.
            auto* mc = static_cast<const MethodCall*>(e);
            if (!mc->args.empty() || mc->meta || mc->hyper || mc->maybe || mc->methodExpr)
                return false;
            return literalOnlySource(mc->inv.get());
        }
        default: return false; // a Call can RETURN containers: `sub f() { @g }`
    }
}

bool Interpreter::immutableLoopSource(const Expr* e) {
    if (!e) return false;
    if (literalOnlySource(e)) return true;
    if (e->kind == NK::MethodCall) {
        auto* mc = static_cast<const MethodCall*>(e);
        if (!mc->args.empty() || mc->meta || mc->hyper || mc->maybe || mc->methodExpr)
            return false;
        // `.kv` and `.pairs` build FRESH keys and Pairs rather than passing the
        // elements along, and `.List` decontainerises — all three refuse the
        // write under Rakudo for an Array and a Hash alike. (`.values`,
        // `.list`, `.reverse` and `.sort` do pass them along, and alias.)
        return mc->method == "kv" || mc->method == "pairs" || mc->method == "List";
    }
    // `list(@a, @b)` flattens two arrays into a NEW List and Rakudo refuses the
    // write; `list(@a)` alone is the array's own view and aliases (see
    // valuesArrayAlias). `flat(@a, @b)` is NOT the same — it aliases — so this
    // names `list` and nothing else.
    if (e->kind == NK::Call) {
        auto* c = static_cast<const Call*>(e);
        return c->name == "list" && c->args.size() > 1;
    }
    return false;
}

// The same source walked by a reader with a block: `(1, 2, 3).map({ $_ = 0 })`,
// `(^3).grep({ $_++ })`, `<a b>.first({ $_ ~= "x" })` hand the block bare
// values, as `for 1, 2, 3 { $_ = 0 }` does, and Rakudo refuses the write
// ("Cannot assign to an immutable value"), an `is rw` parameter
// (X::Parameter::RW) and a write to a `\x` one. Ours handed the block a copy
// to write. Decided once from the syntax: the reader's name and the `for`
// loop's own test of its invocant (immutableLoopSource).
int Interpreter::bareReaderShape(const MethodCall* mc) {
    if (!mc->inv || mc->args.empty() || mc->meta || mc->hyper || mc->maybe || mc->methodExpr || mc->mutate) return 0;
    static const std::set<std::string> kReaders = {
        "map", "flatmap", "grep", "first", "sort", "deepmap", "nodemap", "classify", "categorize",
        "min", "max", "minmax", "toggle", "reduce", "produce", "snip"};
    if (!kReaders.count(mc->method)) return 0;
    if (immutableLoopSource(mc->inv.get())) return 1;
    return mc->inv->kind == NK::MethodCall && static_cast<const MethodCall*>(mc->inv.get())->method == "values" ? 2 : 0;
}
// …and the blocks it was handed, a copy each that marks what it binds as values
// (callCallableRaw): the copy reaches every arm, the lazy ones too, unchanged.
// A built-in (a WhateverCode's curry) binds nothing.
void Interpreter::bareReaderBlocks(ValueList& args) {
    for (auto& a : args) {
        if (a.t != VT::Code || !a.code() || a.code()->ci().builtin || a.code()->bareArgs) continue;
        a.setCode(makePayload<Callable>(*a.code()));
        a.code()->bareArgs = true;
    }
}

// `<->` and `is rw` want a CONTAINER, and a source of bare values
// (immutableLoopSource) has none to give: `for 1..3 <-> $x` is
// X::Parameter::RW at its first binding, as in Rakudo, where this used to
// bind the value and run. Over `.kv` only the keys are bare (the values
// are the slots, and `-> $k, $v is rw` writes through them), unless the
// invocant is itself made of bare values. Only a refusal at the FIRST
// iteration is caught here, before the body has run once.
void Interpreter::refuseRwOverBareValues(const ForStmt* fs) {
    const bool quant = immutableQuantSource(fs->list.get());   // (the weights of a Bag have no container either)
    if (!quant && !immutableLoopSource(fs->list.get())) return;
    int bare = 1;   // 1: every element is bare; 2: the even ones, a .kv's keys
    if (fs->list->kind == NK::MethodCall) {
        auto* mc = static_cast<MethodCall*>(fs->list.get());
        if (mc->method == "kv" && !quant && !immutableLoopSource(mc->inv.get())) bare = 2;
    }
    const size_t n = fs->params.empty() ? fs->vars.size() : fs->params.size();
    // a parsed `for … <-> Int $x` marks no Param rw, only the loop
    bool anyParamRw = false;
    for (auto& p : fs->params) anyParamRw = anyParamRw || p.isRw;
    auto rwAt = [&](size_t k) {
        if (fs->params.empty()) return k < fs->varTraits.size() && (fs->varTraits[k] & ForStmt::VT_RW);
        return fs->params[k].isRw || !anyParamRw;
    };
    size_t k = 0;
    while (k < n && !(rwAt(k) && (bare == 1 || k % 2 == 0))) k++;
    if (k < n) {
        Value lv = eval(fs->list.get());
        Value el; bool have = false;
        if (lv.t == VT::Range && !lv.rNum() && !lv.ext() && lv.ofType() != "Str" && !rangeEnds(lv)) {
            const long long lo = lv.rFrom() + (lv.rExFrom() ? 1 : 0);
            const long long hi = lv.rTo() - (lv.rExTo() ? 1 : 0);
            if (lo + (long long)k <= hi) { el = Value::integer(lo + (long long)k); have = true; }
        }
        else if (!(lv.t == VT::Array && lv.ext())) {   // (not a lazy one: no draining it here)
            ValueList items = lv.flatten();
            if (k < items.size()) { el = items[k]; have = true; }
        }
        if (have) {
            const std::string& nm = fs->params.empty() ? fs->vars[k] : fs->params[k].name;
            refuseRwValue(nm, el);
        }
    }
}

// A ONE-ARGUMENT call to an infix operator is its REDUCTION form. Rakudo gives
// every infix a one-arg candidate precisely so that folding a single element has
// something to call, and it answers that element: `&infix:<->(10)` is 10, not
// -10. The two-arg builtin falls into the PREFIX reading instead —
// `(10,).reduce(&infix:<->)` reported it as -10, and `&infix:</>(10)` as 0.1. A
// CHAINING comparison is vacuously True: there is no second operand to disagree
// with (Nil-Any sheet NA-47). The Call-node spelling `infix:<->(10)` already had
// this rule; this is the same one for the Callable, and for the dispatcher of a
// user multi that owns the name and has no one-argument candidate. Set
// operators keep theirs — a one-argument set op COERCES, which the builtin does
// — and so do the list infixes, whose one-argument form is a one-row list:
// false here means "not this rule's to answer".
bool Interpreter::infixOneArgForm(const std::string& op, const Value& a, Value& out) {
    bool isAssign = opEq(op, "=") ||
        (op.size() >= 2 && op.back() == '=' && !opEq(op, "==") && !opEq(op, "!=") &&
         !opEq(op, "<=") && !opEq(op, ">=") && !opEq(op, "=:=") && !opEq(op, "!==") && !opEq(op, ".=") &&
         // …and the identity/approximation family, which also ENDS in `=`:
         // `&infix:<!===>(1, 2)` was read as an assignment to the literal 1
         !opEq(op, "===") && !opEq(op, "!===") && !opEq(op, "!=:=") && !opEq(op, "=~=") && !opEq(op, "!=~=") &&
         // (…and a negated comparison: `&infix:<!<=>(42)` is True, no assignment)
         !opEq(op, "!<=") && !opEq(op, "!>=") && !opEq(op, "!\xE2\x89\xA4") && !opEq(op, "!\xE2\x89\xA5"));
    if (op.empty() || isAssign || isSetOpStr(op) || opEq(op, ",") || op[0] == 'Z' || op[0] == 'X')
        return false;
    static const std::set<std::string> kChaining = {
        "<", ">", "<=", ">=", "==", "!=", "===", "!===", "!==",
        "eq", "ne", "lt", "gt", "le", "ge", "eqv", "!eqv",
        "=:=", "!=:=", "before", "after", "~~", "!~~", "=~=", "\xE2\x89\x85"};
    if (kChaining.count(op) || (op.size() > 1 && op[0] == '!' && kChaining.count(op.substr(1)))) {
        out = Value::boolean(true);
        return true;
    }
    // the arithmetic ones NUMIFY their one argument (`&infix:<+>("2")`
    // is 2, `&infix:<->(10)` still 10 — see applyReduce)
    // …and `~` STRINGIFIES its one (S32-list/unique.t maps with `&[~]`)
    if (opEq(op, "+") || opEq(op, "-") || opEq(op, "*") || opEq(op, "/") || opEq(op, "~")) {
        ValueList one{a};
        out = applyReduce(op, one);
        return true;
    }
    // …and the boolean ones BOOLIFY it: `infix:<?|>(0)` is False, not 0
    if (opEq(op, "?|") || opEq(op, "?&") || opEq(op, "?^")) {
        out = Value::boolean(boolify(a));
        return true;
    }
    out = a;
    return true;
}

// What a native `str` variable holds: the text of a Str or of an allomorph. It
// refuses the rest, as a native parameter does (`my str $s = 5` kept the 5).
void Interpreter::nativeStrStore(Value& v) {
    if (v.t == VT::Str && !v.x_ && v.hashKind.empty()) return;
    if (!nativeParamTakes(v, NatKind::Str)) throwNativeUnbox(v, NatKind::Str);
    v = Value::str(v.toStr());
}
void Interpreter::enforceTypedAssign(const VarExpr* v, Value& rhs) {
    if (isNativeStrVar(v)) nativeStrStore(rhs);
    else enforceTypedAssign(v->name, rhs);
}

// Whether `cas` finds `want` in the container. An object or a Pair is the one it
// is, as in Rakudo: another with an equal WHICH is not it, and a WHICH the user
// wrote does not run here, under the container's stripe.
static bool casSame(const Value& held, const Value& want) {
    if (held.t == VT::Object || held.t == VT::Pair || want.t == VT::Object || want.t == VT::Pair)
        return held.t == want.t && held.pk_ == want.pk_ && held.p_ == want.p_ && held.i == want.i && held.s == want.s;
    return applyArith("===", held, want).truthy();
}

// An atomic store. A slot that already holds a plain Int takes the new one in its
// `i` word alone: the whole-Value store rewrote the tag bytes too, which another
// thread's lookup of a variable in the same pad reads with no lock to see whether
// the slot is a cell (Linux TSan, tracked-release-race/parallel).
static bool plainWord(const Value& v) { return v.t == VT::Int && v.pk_ == PK::None && !v.x_ && v.hashKind.empty(); }
static void atomicPut(Value& lv, const Value& v) {
    if (plainWord(lv) && plainWord(v) && lv.natBits() == v.natBits()) lv.i = v.i;
    else lv = v;
}

void coerceElemValue(Interpreter& I, const std::string& want, Value& v, char how = 'o');   // InterpreterBinding.cpp
// …for an element in compiled code, whose container is at hand
Value rtElemSuits(Interpreter& I, const Value& home, bool isHash, const char* name, Value v) {
    if (v.t == VT::Nil) return home.t == VT::Array || home.t == VT::Hash ? nilElemDefault(v, home) : Value::any();
    I.sliceElemStore(home, isHash, v, name);
    return v;
}
// What `=` asks of a value stored in the `$` attribute `at` of an object of
// `cls`: its type, `where` and `:D`, a coercion made, and a Nil its default.
// For the stores that are no plain `=`: atomic ones, `op=`, `++`.
void Interpreter::attrSuits(const ClassAttr& at, ClassInfo* cls, Value& v) {
    const std::string type = nominalDeclType(at.type) || isNativeTypeName(at.type) ? at.type : std::string();
    const bool wasNil = v.t == VT::Nil;
    if (wasNil) v = at.defaultTrait ? evalAttrDefaultIn(at.defaultTrait, cls)
                  : type.empty() || type == "Any" || type == "Mu" ? Value::any() : Value::typeObj(type);
    checkAttrStore(*this, v, at, type, wasNil, cls ? cls->declEnv.get() : nullptr);
    if (at.where && !wasNil && !attrWhereOk(at.where, v, cls)) rtWhereRefused(v, ("$!" + at.name).c_str());
}
// …and whether it asks anything of them (a native one has its own check)
bool attrConstrained(const ClassAttr& at) {
    return at.where || at.defConstraint || at.coerce || (nominalDeclType(at.type) && at.type != "Any" && at.type != "Mu");
}
// A value that is of the type and nothing else needs no asking.
bool attrPlainOf(const ClassAttr& at, const Value& v) {
    if (at.where || at.defConstraint == 2 || !v.hashKind.empty() || v.x_ || v.natBits()) return false;
    const char* const own = v.t == VT::Int ? "Int" : v.t == VT::Str ? "Str" : v.t == VT::Num ? "Num" : nullptr;
    return own && at.type == own && !programDeclaresType(at.type);
}
// The place an atomic store writes, `$x`, `$!x`, `$o.x`, `@a[0]` or `%h<k>`, and
// in `suits` what `=` asks of a value stored there: its type, `where` and `:D`,
// with a Nil the place's default. Only a variable was asked, so `@a[0] ⚛= "a"`
// put a Str in an `Int @a`.
Value* Interpreter::atomicPlace(Expr* target, StoreCheck& suits) {
    ExecContext& tc = tctx();
    tc.lastLvalueAttrType.clear(); tc.lastLvalueElemType.clear();
    tc.lastLvalueAttr = nullptr; tc.lastLvalueAttrWhere = nullptr; tc.lastLvalueAttrDefault = nullptr;
    tc.lastLvalueGrowBase = nullptr;
    Value* lv = lvalue(target);
    if (!lv) return nullptr;
    const std::string want = std::exchange(tc.lastLvalueElemType, {});
    const ClassAttr* const at = std::exchange(tc.lastLvalueAttr, nullptr);
    tc.lastLvalueAttrType.clear(); tc.lastLvalueAttrWhere = nullptr; tc.lastLvalueAttrDefault = nullptr;
    Value* const growBase = std::exchange(tc.lastLvalueGrowBase, nullptr);
    if (at) {
        ClassInfo* const cls = tc.lastLvalueAttrCls;
        suits = [this, at, cls](Value& v) { attrSuits(*at, cls, v); };
    }
    else if (target->kind == NK::Index) {
        auto* ix = static_cast<Index*>(target);
        const size_t growSize = tc.lastLvalueGrowSize;
        const Value* home = growBase;
        if (!home && ix->base && ix->base->kind == NK::VarExpr) home = tc.cur->find(static_cast<VarExpr*>(ix->base.get())->name);
        const Value unset = home && (home->t == VT::Array || home->t == VT::Hash) ? nilElemDefault(Value::nil(), *home)
                          : want.empty() ? Value::any() : Value::typeObj(want);
        const std::string name = containerNameOf(ix->base.get(), ix->isHash ? '%' : '@');
        suits = [this, want, name, unset, growBase, growSize](Value& v) {
            if (v.t == VT::Nil) { v = unset; return; }
            if (want.empty()) return;
            coerceElemValue(*this, want, v, '=');
            checkElemTypeOrShrink(want, v, name, growBase, growSize);
        };
    }
    else if (target->kind == NK::VarExpr && static_cast<VarExpr*>(target)->name[0] == '$') {
        const VarExpr* const var = static_cast<VarExpr*>(target);
        if (isNativeStrVar(var)) suits = [this](Value& v) { nativeStrStore(v); };
        else suits = [this, var](Value& v) { v = rtOuterScalarStore(std::move(v), var->name.c_str()); };
    }
    return lv;
}

// `cas` and the atomic-* family (`$n⚛++` and kin) on ONE container, for the
// interpreter's special forms and for the code --exe emits, which called a
// routine named `atomic-fetch-inc` that does not exist. Both share one
// striped-lock pool hashed by the container's address: with separate locks,
// cas against $x⚛++ on the same variable would not be mutually atomic. The
// pool is recursive because cas's code form may touch the same variable.
// `more` holds the evaluated operands after the container; `suits` makes of a
// value what the place stores, or refuses it, as `=` does (empty: it takes
// anything). False when `op` is not one of them.
bool Interpreter::atomicOn(const std::string& op, Value& lv, const ValueList& given,
                           const StoreCheck& suits, Value& out) {
    Value nat;   // the width of a native place, which no store changes
    if (const int bits = lv.natBits()) { nat.setNatBits(bits); nat.natSigned = lv.natSigned; nat.natFloat = lv.natFloat; }
    // An operand of a native goes through `.Int` before it unboxes, as Rakudo's does:
    // `$n ⚛= 2.5` stores 2, where `$n = 2.5` is refused. (What a `cas` block answers
    // is stored as `=` stores it.)
    ValueList words;
    if (nat.natBits() && !(op == "cas" && given.size() == 1))
        for (Value v : given) {
            if (v.t == VT::Nil) { warnUninit("Use of Nil in numeric context"); v = Value::integer(0); }
            else if (v.t != VT::Int && isDefined(v)) v = methodCall(v, "Int", {});
            words.push_back(rtNativeValueLike(nat, v, "", false));
        }
    const ValueList& more = words.empty() ? given : words;
    auto typed = [&](Value& v) {
        if (nat.natBits()) { v = rtNativeValueLike(nat, v, "", false); return; }   // (an `atomicint` is a native)
        if (suits) suits(v);
        if (v.t == VT::Nil) v = Value::any();
        else if (v.t == VT::Array || v.t == VT::Hash || v.t == VT::Range) v.itemized = true;   // (a scalar holds a list as one item)
    };
    if (op == "cas") {
        if (more.size() >= 2) {
            // IDENTITY, not `eqv`. Rakudo's cas compares the container's
            // object against the expected one — `===`. `eqv` is the
            // structural walk, which for the linked list cas.t builds
            // descends both `.next` chains on every FAILED swap, and
            // would swap on two distinct-but-equal objects, which a
            // compare-and-swap must never do. The new value must suit the
            // container's declared type (`my Node $head` refuses `Any.new`).
            Value nv = more[1];
            typed(nv);
            std::lock_guard<std::recursive_mutex> lk(atomicStripe(&lv));
            RaceHold rh(&lv, RaceEdge::Atomic); if (g_race) raceSlot(&lv, RaceAcc::Atomic);   // (inside the stripe: the clocks keep the ops' order)
            Value seen = lv;
            if (casSame(seen, more[0])) atomicPut(lv, nv);
            out = seen;
            return true;
        }
        if (!more.empty() && more[0].t == VT::Code) {
            // The code form is a real compare-and-swap RETRY LOOP: read
            // under the stripe, run the user code with NO lock held, then
            // commit only if the container still holds the value we read —
            // else retry with the fresh one. Running the code UNDER the
            // stripe (the old shape) deadlocked: with three threads doing
            // `cas %seen{$_}, {.succ}` each holds its element's stripe while
            // the closure's `$_` read takes another pool stripe — a 64-slot
            // collision makes that ABBA (thread.t's parallel livelock, the
            // P5 blocker). Rakudo documents the block may be invoked more
            // than once.
            for (;;) {
                Value seen;
                { std::lock_guard<std::recursive_mutex> lk(atomicStripe(&lv)); RaceHold rh(&lv, RaceEdge::Atomic); if (g_race) raceSlot(&lv, RaceAcc::Atomic); seen = lv; }
                Value next = callCallable(more[0], ValueList{seen});
                typed(next);
                std::lock_guard<std::recursive_mutex> lk(atomicStripe(&lv));
                RaceHold rh(&lv, RaceEdge::Atomic); if (g_race) raceSlot(&lv, RaceAcc::Atomic);
                if (casSame(lv, seen)) { atomicPut(lv, next); out = next; return true; }
            }
        }
        std::lock_guard<std::recursive_mutex> lk(atomicStripe(&lv));
        RaceHold rh(&lv, RaceEdge::Atomic); if (g_race) raceSlot(&lv, RaceAcc::Atomic);
        out = lv;
        return true;
    }
    // REAL atomicity (the GIL used to be the only serialization — in parallel
    // mode these lost updates: 12,540 of 20,000 in the stress suite's first run)
    Value put;   // what atomic-assign stores (its type check may run a `where` block: not under the stripe)
    if (op == "atomic-assign") {
        put = more.empty() ? Value::any() : more[0];
        typed(put);
    }
    std::lock_guard<std::recursive_mutex> alock(atomicStripe(&lv));
    RaceHold rh(&lv, RaceEdge::Atomic); if (g_race) raceSlot(&lv, RaceAcc::Atomic);
    const long long cur = lv.toInt();
    const long long n2 = more.empty() ? 0 : more[0].toInt();
    auto plus = [](long long a, long long b) { return (long long)((unsigned long long)a + (unsigned long long)b); };   // (it wraps)
    auto minus = [](long long a, long long b) { return (long long)((unsigned long long)a - (unsigned long long)b); };
    auto store = [&](long long v) { if (plainWord(lv)) lv.i = v; else lv = Value::integer(v); };
    if (op == "atomic-fetch")          out = lv;
    else if (op == "atomic-fetch-inc") { store(plus(cur, 1));  out = Value::integer(cur); }
    else if (op == "atomic-fetch-dec") { store(plus(cur, -1));  out = Value::integer(cur); }
    else if (op == "atomic-inc-fetch") { store(plus(cur, 1));  out = Value::integer(plus(cur, 1)); }
    else if (op == "atomic-dec-fetch") { store(plus(cur, -1));  out = Value::integer(plus(cur, -1)); }
    else if (op == "atomic-fetch-add") { store(plus(cur, n2)); out = Value::integer(cur); }
    else if (op == "atomic-fetch-sub") { store(minus(cur, n2)); out = Value::integer(cur); }
    else if (op == "atomic-add-fetch") { store(plus(cur, n2)); out = Value::integer(plus(cur, n2)); }
    else if (op == "atomic-sub-fetch") { store(minus(cur, n2)); out = Value::integer(minus(cur, n2)); }
    else if (op == "atomic-assign") {
        // the same typed-assign contract as plain `=`: a declared Int/Str/...
        // rejects mismatches, atomicint coerces numerics; an undeclared Scalar
        // takes anything (⚛ on a plain container is atomic REFERENCE assignment)
        atomicPut(lv, put);
        out = put;
    }
    else return false;
    return true;
}

// `$bag.values` / `.kv` / `.pairs` over an IMMUTABLE QuantHash (Bag, Mix,
// Set): the weights are bare values, so a write through the loop variable
// — or through a Pair's `.value` — is refused, where the same walk over a
// BagHash writes the weight back. Only a plain variable invocant is judged,
// read without evaluating anything.
bool Interpreter::immutableQuantSource(const Expr* e) {
    if (!e || e->kind != NK::MethodCall) return false;
    auto* mc = static_cast<const MethodCall*>(e);
    if (!mc->args.empty() || mc->meta || mc->hyper || mc->maybe || mc->methodExpr ||
        !(mc->method == "values" || mc->method == "kv" || mc->method == "pairs"))
        return false;
    return holdsFixedQuant(mc->inv.get());
}

// `$b`, `%b` (`my %b is Set`, or bound to one), a constant or a sigilless name.
// Looked up, never evaluated: the caller reads the expression itself.
bool Interpreter::holdsFixedQuant(const Expr* e) {
    if (!e || !tctx().cur || (e->kind != NK::VarExpr && e->kind != NK::NameTerm)) return false;
    if (e->kind == NK::VarExpr && static_cast<const VarExpr*>(e)->declare) return false;
    const std::string& n = e->kind == NK::VarExpr ? static_cast<const VarExpr*>(e)->name
                                                  : static_cast<const NameTerm*>(e)->name;
    if (n.empty() || n[0] == '@' || n[0] == '&') return false;
    const Value* v = tctx().cur->find(n);
    return v && isFixedQuant(*v);
}

// What argIsNeverContainer answers from the syntax, answered from the variable
// an argument names: a `$_` or a `\v` that is bound to a value hands a value on
// (`f($_) for $bag.values`), and so does an element of a Set, a Bag or a Mix.
bool Interpreter::bareValueArg(const Expr* ae) {
    if (!ae || !tctx().cur) return false;
    if (ae->kind == NK::VarExpr || ae->kind == NK::NameTerm) {
        const std::string& n = ae->kind == NK::VarExpr ? static_cast<const VarExpr*>(ae)->name
                                                       : static_cast<const NameTerm*>(ae)->name;
        if (n.empty() || n[0] == '@' || n[0] == '%' || n[0] == '&') return false;
        const Value* v = tctx().cur->findRaw(n);
        return v && v->readonly && v->immutableBind && !v->isCell();
    }
    if (ae->kind == NK::Index) {
        auto* ix = static_cast<const Index*>(ae);
        return ix->adverb.empty() && ix->base && (holdsFixedQuant(ix->base.get()) || immutableQuantSource(ix->base.get()));
    }
    if (ae->kind == NK::MethodCall) {   // `f(.value) for $bag.pairs`
        auto* mc = static_cast<const MethodCall*>(ae);
        if (mc->method != "value" || !mc->args.empty() || mc->meta || mc->hyper || mc->maybe || mc->methodExpr ||
            !mc->inv || mc->inv->kind != NK::VarExpr) return false;
        const Value* p = tctx().cur->find(static_cast<const VarExpr*>(mc->inv.get())->name);
        return p && p->t == VT::Pair && p->pairValRO;
    }
    return false;
}

// `@a.values` and `@a.list` are VIEWS of the array, not copies of it: Rakudo
// hands the loop each element's own container, so a write through the topic
// lands in @a exactly as `for @a` does — `for @a.values { $_ = 9 }` leaves
// [9 9 9]. Ours copies the elements out, so the view has to be recognised by
// name and the real storage iterated instead. This is the array twin of
// valuesAliasSource above, and the two are tried in turn.
//
// Only the views that ARE the array, in order. `.grep`, `.reverse` and the
// rest of the chain also alias under Rakudo, because there every Array
// element is a container and these methods just pass them along; reproducing
// that here is the container/binding refactor, not a list of method names.
// Plain `for @a.grep(…)` does not alias today either, so stopping at the
// identity views keeps the two consistent.
PRef<ValueList> Interpreter::valuesArrayAlias(Expr* listExpr) {
    if (!listExpr) return nullptr;
    Expr* arrArg = nullptr;
    if (listExpr->kind == NK::Call) {
        auto* c = static_cast<Call*>(listExpr);
        if ((c->name == "values" || c->name == "list") && c->args.size() == 1)
            arrArg = c->args[0].get();
    }
    else if (listExpr->kind == NK::MethodCall) {
        auto* mc = static_cast<MethodCall*>(listExpr);
        if ((mc->method == "values" || mc->method == "list") && mc->args.empty() &&
            !mc->meta && !mc->hyper && !mc->maybe && !mc->methodExpr)
            arrArg = mc->inv.get();
    }
    // `@a.values`, and equally `.values` on a `$`-scalar HOLDING an array
    // (`my $r = [1,2,3]; for $r.values`), which shares the same storage, as an
    // attribute's, an element's (`@g[0].list`) and a call's do. A List is immutable.
    Value v;
    return viewed(arrArg, v) && v.t == VT::Array && v.arr() && !v.isList ? v.arrS() : nullptr;
}

// `for @$rgb { … }` / `for @($rgb)` iterates the ARRAY BEHIND the scalar, and the
// topic aliases its elements the same way `for @a` does — Color clips a colour
// tuple in place with `clip-to 0, $_, 255 for @$rgb`. The list-context operator
// itself copies (`@(…)` decontainerises), so the loop has to reach the container.
// So do `for @b[*]` (the whole slice names every slot of THAT array, holes
// included), `for |@a` (slipping an array in is still iterating it) and
// `for $rgb<>` (the zen slice decontainerises the very same Array).
PRef<ValueList> Interpreter::derefArrayAlias(Expr* listExpr) {
    if (!listExpr || (listExpr->kind != NK::Index && listExpr->kind != NK::Unary)) return nullptr;
    if (listExpr->kind == NK::Index) {
        auto* ix = static_cast<Index*>(listExpr);
        if (ix->isHash || !ix->index || ix->index->kind != NK::Whatever ||
            static_cast<WhateverExpr*>(ix->index.get())->hyper) return nullptr;
    }
    return viewedArray(listExpr);
}

// `for @a.reverse` — the reversed view of an Array hands out the array's own
// elements (Rakudo's reverse returns the containers, holes included), so the
// loop walks the real storage backwards. Only the plain no-argument call.
PRef<ValueList> Interpreter::reverseArrayAlias(Expr* listExpr) {
    if (!listExpr || listExpr->kind != NK::MethodCall) return nullptr;
    auto* mc = static_cast<MethodCall*>(listExpr);
    if (mc->method != "reverse" || !mc->args.empty() || mc->hyper || mc->meta || mc->methodExpr ||
        !mc->inv) return nullptr;
    return viewedArray(mc->inv.get());
}

// `@a.grep(PRED)` over a real Array: the array's storage and the positions of
// the elements the predicate keeps, in order — the containers grep hands back.
// The predicate is evaluated ONCE and called per element, as grep does.
// A subscript that is safe to evaluate a second time — the loop has already
// evaluated the slice once for its values: literals, plain variables, and
// ranges and lists of them. A call, an operator or anything else may have a
// side effect, and is left to the copying path.
bool pureSliceSubscript(const Expr* e) {   // (also hyperInPlace's: Interpreter.h)
    if (!e) return false;
    switch (e->kind) {
        case NK::IntLit: case NK::StrLit: case NK::NumLit: return true;
        case NK::VarExpr: {
            auto* v = static_cast<const VarExpr*>(e);
            return !v->declare && v->name.size() > 1 && (v->name[0] == '$' || v->name[0] == '@') &&
                   v->name[1] != '*' && v->name[1] != '!' && v->name[1] != '.';
        }
        case NK::Range: {   // (`1..*` too: the end is the array's)
            auto* r = static_cast<const RangeExpr*>(e);
            return pureSliceSubscript(r->from.get()) &&
                   (pureSliceSubscript(r->to.get()) || (r->to && r->to->kind == NK::Whatever));
        }
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(e);
            return u->op == "^" && !u->postfix && pureSliceSubscript(u->operand.get());
        }
        case NK::Binary: {   // `@doors[0, $_ ... 100]` (Rosetta's "100 doors"), `@a[$i + 1]`
            auto* b = static_cast<const Binary*>(e);
            static const std::set<std::string> kPure = {"...", "...^", "+", "-", "*"};
            return kPure.count(b->op) && pureSliceSubscript(b->lhs.get()) && pureSliceSubscript(b->rhs.get());
        }
        case NK::ListExpr:
            for (auto& it : static_cast<const ListExpr*>(e)->items) if (!pureSliceSubscript(it.get())) return false;
            return true;
        case NK::ArrayLit:
            for (auto& it : static_cast<const ArrayLit*>(e)->items) if (!pureSliceSubscript(it.get())) return false;
            return true;
        default: return false;
    }
}

// `$_ *= 10 for @a[^2]`, `for @a[1, 3] -> $x is rw { … }`: a SLICE hands out
// the elements' containers, so the loop walks those positions in the array's
// own storage, as for `@a.grep(…)` (the same view shape). Only a plain array
// and a subscript of plain Ints inside it: a negative, a WhateverCode or a
// position past the end takes the copying path, as before.
std::shared_ptr<ArrayView>
Interpreter::sliceArrayView(Expr* e) {
    if (!e || e->kind != NK::Index) return nullptr;
    auto* ix = static_cast<Index*>(e);
    if (ix->isHash || ix->multiDim || !ix->adverb.empty() || !ix->base ||
        !pureSliceSubscript(ix->index.get()) || ix->index->kind == NK::IntLit ||
        (ix->index->kind == NK::VarExpr && static_cast<VarExpr*>(ix->index.get())->name[0] == '$'))
        return nullptr;   // (one element is one item, not a slice)
    PRef<ValueList> arr = viewedArray(ix->base.get());
    if (!arr) return nullptr;
    Value keys = eval(ix->index.get());
    if (keys.t == VT::Range && (keys.rNum() || keys.ext() || keys.big() || keys.ofType() == "Str")) return nullptr;
    auto view = std::make_shared<ArrayView>();
    view->first = std::move(arr);
    if (keys.t == VT::Range && keys.rTo() >= 9223372036854775807LL) {   // `@a[1..*]`: to the end
        for (long long k = keys.rFrom() + (keys.rExFrom() ? 1 : 0); k >= 0 && (size_t)k < view->first->size(); k++)
            view->second.push_back((size_t)k);
        return keys.rFrom() < 0 ? nullptr : view;
    }
    for (auto& k : keys.flatten()) {
        if (k.t != VT::Int || k.big() || k.i < 0 || (size_t)k.i >= view->first->size()) return nullptr;
        view->second.push_back((size_t)k.i);
    }
    return view;
}

std::shared_ptr<ArrayView>
Interpreter::grepArrayView(Expr* e) {
    Expr* pred = nullptr;
    Expr* src = peelGrepFilter(e, pred);
    PRef<ValueList> arr = pred && src ? viewedArray(src) : nullptr;
    if (!arr) return nullptr;
    auto view = std::make_shared<ArrayView>();
    view->first = std::move(arr);
    // the matcher is evaluated once; it runs on an element when the reader
    // asks for the next kept position, and the walk reads the array's size
    // as it goes (a push in the loop's body is walked too, as in Rakudo)
    view->more = [this, pv = eval(pred), at = (size_t)0](ArrayView& v) mutable {
        while (at < v.first->size()) {
            const size_t i = at++;
            if (matcherAccepts(*this, (*v.first)[i], pv)) { v.second.push_back(i); return true; }
        }
        return false;
    };
    return view;
}

// …and `@a.first`, `@a.head`, `@a.tail` (or over `@a.grep(…)`): Rakudo hands
// back the element's own container, which the interpreter binds (endsArrayView).
// `.first(:k)`, `:p` and `:kv` answer something new. A test of the AST alone,
// kept in the runtime: the parser's sigilless declarator asks it, and so does a
// `for` in a binary that carries no parser.
bool endsElementCall(const Expr* rv) {
    if (!rv || rv->kind != NK::MethodCall) return false;
    auto* mc = static_cast<const MethodCall*>(rv);
    if (mc->meta || mc->hyper || mc->methodExpr || !mc->inv) return false;
    if (mc->method == "first") {
        for (auto& x : mc->args)
            if (x && x->kind == NK::Pair && static_cast<const PairExpr*>(x.get())->colonForm &&
                static_cast<const PairExpr*>(x.get())->key != "end")
                return false;
    }
    else if ((mc->method != "head" && mc->method != "tail") || !mc->args.empty()) return false;
    const Expr* src = mc->inv.get();
    if (src->kind == NK::MethodCall && static_cast<const MethodCall*>(src)->method == "grep")
        src = static_cast<const MethodCall*>(src)->inv.get();
    return src && src->kind == NK::VarExpr && !static_cast<const VarExpr*>(src)->name.empty() &&
           static_cast<const VarExpr*>(src)->name[0] == '@';
}

// `.head`, `.tail`, `.skip` and `.first` over a real Array hand back the elements'
// CONTAINERS, as Rakudo's do: the positions they name, for a `for` that aliases
// them and a binding that does (`my \x = @a.first`, not `.skip`). The array is an
// `@`-variable or grep's view of one (`@a.grep(* > 1).first`); `head`/`tail`/`skip`
// take a count safe to evaluate again, `first` a matcher (called per element,
// as grep's is) and `:end`. Any other adverb answers something new; no element
// at all leaves it to the copying path, as does everything else.
std::shared_ptr<ArrayView>
Interpreter::endsArrayView(Expr* e) {
    using View = ArrayView;
    if (!e || e->kind != NK::MethodCall) return nullptr;
    auto* mc = static_cast<MethodCall*>(e);
    const std::string& m = mc->method;
    if ((m != "head" && m != "tail" && m != "skip" && m != "first") || mc->hyper || mc->meta || mc->methodExpr ||
        !mc->inv)
        return nullptr;
    std::shared_ptr<View> src;
    if (PRef<ValueList> arr = viewedArray(mc->inv.get())) {
        src = std::make_shared<View>();
        src->first = std::move(arr);
        for (size_t i = 0; i < src->first->size(); i++) src->second.push_back(i);
    }
    else src = grepArrayView(mc->inv.get());
    if (!src) return nullptr;
    // (grep's positions are found as asked: `.head(2)` and `.first` stop at
    // what they take, `.tail` and `.first(:end)` read them all)
    const std::vector<size_t>& pos = src->second;
    auto view = std::make_shared<View>();
    view->first = src->first;
    if (m != "first") {
        size_t n = 1;
        if (!mc->args.empty()) {
            if (mc->args.size() != 1 || !pureSliceSubscript(mc->args[0].get())) return nullptr;
            Value nv = eval(mc->args[0].get());
            if (nv.t != VT::Int || nv.big() || nv.i < 0) return nullptr;
            if (m != "head") src->all();
            else if (nv.i > 0) src->has((size_t)nv.i - 1);
            n = std::min((size_t)nv.i, pos.size());
        }
        else if (m == "head" ? !src->has(0) : src->all().empty()) return nullptr;
        else n = 1;
        if (m == "skip") {   // (all but the first n: `.skip` is `.skip(1)`)
            if (n >= pos.size()) return nullptr;
            view->second.assign(pos.begin() + n, pos.end());
        }
        else if (m == "head") view->second.assign(pos.begin(), pos.begin() + n);
        else view->second.assign(pos.end() - n, pos.end());
        return view;
    }
    Value pred = Value::any();
    bool fromEnd = false;
    for (auto& ae : mc->args) {
        // (a NAMED argument is told by its spelling: evaluated, `:k` is a Pair
        // that would be taken for the matcher)
        if (ae && ae->kind == NK::Pair && static_cast<PairExpr*>(ae.get())->colonForm) {
            auto* pe = static_cast<PairExpr*>(ae.get());
            if (pe->key != "end" || pe->keyExpr) return nullptr;   // :k, :p, :kv answer something new
            Value fa = eval(ae.get());
            fromEnd = !fa.pairVal() || fa.pairVal()->truthy();
        }
        else pred = eval(ae.get());
    }
    if (fromEnd) src->all();
    for (size_t k = 0; fromEnd ? k < pos.size() : src->has(k); k++) {
        size_t i = pos[fromEnd ? pos.size() - 1 - k : k];
        if (pred.t == VT::Any || matcherAccepts(*this, (*view->first)[i], pred)) {
            view->second.push_back(i);
            return view;
        }
    }
    return nullptr;
}

// `for $c, $m, $y, $k { … }` — every item is a CONTAINER, so the topic aliases it
// and a writing body updates all four (Color clamps a CMYK tuple with
// `clip-to 0, $_, 1 for $c, $m, $y, $k`). Only a list made ENTIRELY of scalar
// variables qualifies; anything else is a plain list of values.

// pureSubscript's question — safe to evaluate a second time? — for the
// subscript of a `with`/`andthen` topic, whose slot topicAliasSlot takes by
// evaluating the topic AGAIN: `with @a[$i++] { $_ = 5 }` stepped $i twice and
// wrote @a[1]. On top of pureSubscript's: `*-1`, `"k$i"`, `$!attr`, `$i % 10`
// and the like, over the same leaves. Anything else leaves the topic unaliased.
static bool repeatableSubscript(const Expr* e) {
    if (!e || pureSliceSubscript(e)) return e != nullptr;
    switch (e->kind) {
        case NK::NumLit: case NK::BoolLit: case NK::Whatever: return true;
        case NK::VarExpr: {   // (not `$.x`: that is a method call)
            auto* v = static_cast<const VarExpr*>(e);
            return !v->declare && v->name.size() > 1 && v->name[1] != '.';
        }
        case NK::InterpStr:
            for (auto& p : static_cast<const InterpStr*>(e)->parts) if (!repeatableSubscript(p.get())) return false;
            return true;
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(e);
            return u->op != "++" && u->op != "--" && repeatableSubscript(u->operand.get());
        }
        case NK::Binary: {
            auto* b = static_cast<const Binary*>(e);
            return repeatableSubscript(b->lhs.get()) && repeatableSubscript(b->rhs.get());
        }
        case NK::ListExpr:
            for (auto& it : static_cast<const ListExpr*>(e)->items) if (!repeatableSubscript(it.get())) return false;
            return true;
        default: return false;
    }
}

// The writable slot a `given`/`with` topic aliases, or null when there is none.
// A plain scalar variable qualifies, and so does a hash/array ELEMENT — HTTP::Tiny's
// own test suite rewrites its expected bodies with
// `$_ = Buf[uint8].new: .encode with %want<content>`. A literal, a call result or a
// whole array/hash has nowhere to write back to. `skip` means the body will not run
// (`with` on an undefined topic), and then the slot is not taken at all, so a missing
// key is not autovivified just by being tested.
Value* Interpreter::topicAliasSlot(Expr* topic, bool skip, bool allowObject) {
    if (!topic || skip) return nullptr;
    if (topic->kind == NK::VarExpr) {
        auto* tv = static_cast<VarExpr*>(topic);
        if (tv->name.empty() || tv->name[0] != '$' || tv->declare) return nullptr;
    }
    else if (topic->kind == NK::Index) {
        // Only an element of a PLAIN Hash or Array. Taking the lvalue of anything
        // else can create the very thing it is inspecting — `with
        // $match<authority> { … }` over a Match would autovivify a key into the
        // parse result and wreck it (URI's grammar walk is written that way).
        auto* ix = static_cast<Index*>(topic);
        if (!ix->base) return nullptr;
        // an ADVERBED subscript is a value, not the element's container:
        // `with %h<k>:delete { }` must not take the slot back — asking for it
        // re-created the key the :delete had just removed
        if (!ix->adverb.empty()) return nullptr;
        // (every subscript on the way down is evaluated again: `@a[$i++][0]` too)
        for (const Expr* b = ix; b && b->kind == NK::Index; b = static_cast<const Index*>(b)->base.get())
            if (!repeatableSubscript(static_cast<const Index*>(b)->index.get())) return nullptr;
        Value* base = nullptr;
        try { base = lvalue(ix->base.get(), /*asInvocant=*/true); } catch (...) { return nullptr; }
        if (!base) return nullptr;
        bool plain = (base->t == VT::Hash && base->hash() && base->hashKind.empty()) ||
                     (base->t == VT::Array && base->arr() && !base->isList);
        // …and an OBJECT backed by one, when the caller has already established
        // that the block assigned: `with self<ID> { } else { $_ = [$.id xx 2] }`
        // is how PDF initialises a document ID, and self is a Hash-backed
        // PDF::COS::Dict whose own ASSIGN-KEY is what the store must go through.
        if (!plain && allowObject && base->t == VT::Object && base->obj())
            plain = true;
        if (!plain) return nullptr;
    }
    else return nullptr;
    Value* s = nullptr;
    tctx().lastLvalueElemArr = nullptr;   // (the caller's ElemHome takes what this names)
    try { s = lvalue(topic); } catch (...) { return nullptr; }
    // a name bound to a VALUE — a readonly parameter, `my $x := 42` — has no
    // container: `with $p { $_ = 5 }` wrote into the parameter (an `is rw`
    // one is linked, and its lvalue is the caller's variable)
    if (s && topic->kind == NK::VarExpr && (s->readonly || s->immutableBind)) return nullptr;
    return s;
}

// A `with`/`given` topic that is an ELEMENT of an object writes back the way
// `$obj<k> = v` does — through the object's own ASSIGN-KEY / ASSIGN-POS. The raw
// slot topicAliasSlot() hands back reaches the object's underlying store
// directly, which for a class that keeps its real container behind those methods
// lands beside the one the next read consults: PDF::COS::Tie::Hash ties every
// entry in ASSIGN-KEY, so `with self<ID> { } else { $_ = [$.id xx 2] }` — how a
// PDF document gets its ID — assigned into nothing at all.
bool Interpreter::topicWriteThroughObject(Expr* topic, const Value& v) {
    if (!topic || topic->kind != NK::Index) return false;
    auto* ix = static_cast<Index*>(topic);
    if (!ix->index || ix->multiDim || !ix->adverb.empty() || !ix->base) return false;
    Value base;
    try { base = eval(ix->base.get()); } catch (...) { return false; }
    if (base.t != VT::Object || !base.obj() || !base.obj()->cls) return false;
    const char* meth = ix->isHash ? "ASSIGN-KEY" : "ASSIGN-POS";
    bool has = base.obj()->cls->findMethod(meth) != nullptr;
    for (ClassInfo* c = base.obj()->cls.get(); c && !has; c = c->parent.get())
        for (auto& at : c->attrs)          // …or delegated: `has %!s handles <ASSIGN-KEY>`
            for (auto& h : at.handles)
                if (h == meth || h == "*") { has = true; break; }
    if (!has) return false;
    Value k;
    try { k = eval(ix->index.get()); } catch (...) { return false; }
    try { methodCall(base, meth, ValueList{k, v}); } catch (...) { return false; }
    return true;
}

// The containers an expression hands back when it is a view of an Array's or a
// Hash's own storage: the questions a `for` loop asks of its source, asked in
// one place, for a reader that is not a loop (`@a.grep(…)»++`, `++«%h.values`).
// `@a[*]`, `|@a`, `$r<>`, `@a.values`, `@a.reverse` (last first), `@a.grep(…)`,
// a slice, `.head`/`.tail`/`.skip`/`.first`, `%h.values`, `%h{*}`, `%h<a b>`,
// `$a, $b`. False for anything else: a copy, or nothing to write to.
bool Interpreter::containerSlots(Expr* e, std::vector<Value*>& slots) {
    LoopView here{*this, true};
    bool rev = false;
    PRef<ValueList> arr = derefArrayAlias(e);
    if (!arr) arr = valuesArrayAlias(e);
    if (!arr && (arr = reverseArrayAlias(e))) rev = true;
    if (arr) {
        for (size_t k = 0; k < arr->size(); k++) slots.push_back(&(*arr)[rev ? arr->size() - 1 - k : k]);
        return true;
    }
    std::shared_ptr<ArrayView> v = grepArrayView(e);
    if (v || (v = sliceArrayView(e)) || (v = endsArrayView(e))) {
        for (size_t k : v->all()) if (k < v->first->size()) slots.push_back(&(*v->first)[k]);
        return true;
    }
    if (auto m = valuesAliasSource(e)) {
        for (auto& kv : *m) slots.push_back(&kv.second);
        return true;
    }
    return scalarListAlias(e, slots);
}

bool Interpreter::scalarListAlias(Expr* listExpr, std::vector<Value*>& slots) {
    // `for $pair.value -> $v is rw { … }` — the loop aliases the pair's own
    // value container (a Pair built from a container shares it)
    if (listExpr && listExpr->kind == NK::MethodCall) {
        auto* mc = static_cast<MethodCall*>(listExpr);
        if (mc->method == "value" && mc->args.empty() && !mc->meta && !mc->hyper && !mc->methodExpr &&
            mc->inv && mc->inv->kind == NK::VarExpr) {
            Value* p = nullptr;
            try { p = lvalue(mc->inv.get()); } catch (...) { p = nullptr; }
            if (p && p->t == VT::Pair && p->pairVal() && !p->pairValRO) {
                Value* slot = p->pairVal();
                if (slot->t == VT::Array || slot->t == VT::Hash) return false;   // iterates, not one item
                slots.push_back(slot);
                return true;
            }
        }
        return false;
    }
    // `$_++ for %h<a b>`: a hash SLICE hands out the entries' containers, so
    // the topic writes each one. Only when every key is there already: a
    // missing one must not be vivified by being read, and Rakudo's write to
    // it would create it, which a slot cannot do. (Entries never move.)
    if (listExpr && listExpr->kind == NK::Index) {
        auto* ix = static_cast<Index*>(listExpr);
        if (!ix->isHash || ix->multiDim || !ix->adverb.empty() || !ix->base ||
            ix->base->kind != NK::VarExpr || !pureSliceSubscript(ix->index.get()) ||
            !(ix->index->kind == NK::ArrayLit || ix->index->kind == NK::ListExpr ||
              (ix->index->kind == NK::VarExpr && static_cast<VarExpr*>(ix->index.get())->name[0] == '@')))
            return false;
        auto* bv = static_cast<VarExpr*>(ix->base.get());
        if (bv->name.size() < 2 || bv->name[0] != '%' || bv->declare) return false;
        Value* hv = tctx().cur->find(bv->name);
        if (!hv || hv->t != VT::Hash || !hv->hash() || !hv->hashKind.empty() || hv->objKeyed) return false;
        ValueList keys = eval(ix->index.get()).flatten();
        std::vector<Value*> got;
        for (auto& k : keys) {
            auto it = hv->hash()->find(k.toStr());
            if (it == hv->hash()->end()) return false;
            got.push_back(&it->second);
        }
        if (got.empty()) return false;
        slots.insert(slots.end(), got.begin(), got.end());
        return true;
    }
    if (!listExpr || listExpr->kind != NK::ListExpr) return false;
    auto* le = static_cast<ListExpr*>(listExpr);
    if (le->items.empty()) return false;
    // Which members can be aliased: a plain `$x`, and an ARRAY spelled `@a` or
    // slipped as `|@a` — whose ELEMENTS each get a slot, so the classic
    // trim-everything loop (`for $name, $a, $b, |@rest { s/^\s+//; s/\s+$// }`)
    // writes back through every one of them, not just the scalars.
    auto arrayOf = [&](Expr* e) -> Value* {
        Expr* inner = e;
        if (inner && inner->kind == NK::Unary && static_cast<Unary*>(inner)->op == "|")
            inner = static_cast<Unary*>(inner)->operand.get();
        if (!inner || inner->kind != NK::VarExpr) return nullptr;
        auto* ve = static_cast<VarExpr*>(inner);
        if (ve->name.size() < 2 || ve->name[0] != '@' || ve->declare) return nullptr;
        Value* v = tctx().cur->find(ve->name);
        return (v && v->t == VT::Array && v->arr()) ? v : nullptr;
    };
    for (auto& it : le->items) {
        if (arrayOf(it.get())) continue;
        if (!it || it->kind != NK::VarExpr) return false;
        auto* ve = static_cast<VarExpr*>(it.get());
        if (ve->name.size() < 2 || ve->name[0] != '$' || ve->declare) return false;
        if (!tctx().cur->find(ve->name)) return false;
    }
    for (auto& it : le->items) {
        if (Value* av = arrayOf(it.get())) for (auto& el : *av->arr()) slots.push_back(&el);
        else slots.push_back(lvalue(it.get()));
    }
    return true;
}

// A Proxy is a CONTAINER: reading it as a value runs its FETCH. That already
// happened for one held in a variable, but not for one handed back by a method —
// `$elem<id>`, where AT-KEY returns a Proxy (XML::Element's attributes), came back
// as the Proxy's own guts. Assignment targets go through lvalue() and never here.
// Coerce a container's ELEMENTS in place, for `my Int() @a` / `my Hash() %h`.
// A `%` coerces the VALUE of each pair and leaves the key alone; an `@` coerces
// each element. Undefined values are left as they are — Rakudo's
// Array[Str(Any)] holds a Str type object without stringifying it — and a Pair
// list is what a hash assignment arrives as before the store builds the hash.
void Interpreter::coerceElems(Value& v, const std::string& ct, char sigil) {
    auto one = [&](Value& e) { if (rtIsDefined(e)) e = coerceToType(e, ct); };
    // COPY before coercing. The right-hand side of `my Hash() %o = %defaults`
    // is the source container itself — one shared_ptr, not a snapshot — so
    // coercing its entries where they lie rewrote %defaults' own values, and
    // the two ended up sharing every Hash: a later `%o<headers><k> = '+'`
    // wrote through into the Map it was copied from.
    if (v.t == VT::Hash && v.hash()) {
        auto fresh = makePayload<ValueMap>(*v.hash());
        v.setHash(fresh);
    }
    else if (v.t == VT::Array && v.arr()) {
        auto fresh = makePayload<ValueList>(*v.arr());
        v.setArr(fresh);
    }
    if (sigil == '%') {
        if (v.t == VT::Hash && v.hash()) { for (auto& kv : *v.hash()) one(kv.second); return; }
        if (v.t == VT::Pair) {
            if (Value* pv = v.pairVal()) { auto nv = makePayload<Value>(*pv); one(*nv); v.setPairVal(nv); }
            return;
        }
        if (v.t == VT::Array && v.arr()) { for (auto& e : *v.arr()) coerceElems(e, ct, '%'); return; }
        return;
    }
    if (v.t == VT::Array && v.arr()) { for (auto& e : *v.arr()) one(e); return; }
    one(v);
}

// Rakudo's coercion protocol into a USER type (a class, or a role through its
// pun), once the value's own `.Target` method has had its chance: the type's
// COERCE — every candidate along the MRO, less a parent's SUBMETHOD, a plain
// method ending the walk because it hides what is further up — and, when no
// candidate takes the value, the type's own `new`, with `$*COERCION-TYPE`
// telling it why it was called. False when neither has a candidate for the
// value (coerceToType goes on). What answers must BE the target, or the
// coercion is impossible: a COERCE written as `C1.new(…)` fails for a subclass
// of C1 (S12-coercion/coercion-methods.t). Which candidates take the value is
// asked the way `.cando` asks it, so a COERCE that dies inside is heard.
bool Interpreter::coerceThroughType(const Value& v, const std::string& target, const std::string& coercion, Value& r) {
    auto cit = classes_.find(target);
    ClassInfo* tc = cit != classes_.end() ? cit->second.get() : nullptr;
    auto impossible = [&](const std::string& why) {
        throwTypedV("X::Coerce::Impossible",
            {{"target-type", Value::typeObj(target)}, {"from-type", Value::typeObj(v.typeName())}},
            "Impossible coercion from '" + v.typeName() + "' into '" + target + "': " + why);
    };
    if (!tc) return false;
    auto candidatesOf = [&](const char* name) {
        ValueList out;
        std::set<ClassInfo*> seen;
        std::function<bool(ClassInfo*)> walk = [&](ClassInfo* k) -> bool {   // false: stop here
            if (!k || !seen.insert(k).second) return true;
            auto mit = k->methods.find(name);
            if (mit != k->methods.end() && mit->second.t == VT::Code && mit->second.code()) {
                const auto& c = mit->second.code();
                if (c->ci().isMultiDispatcher) {
                    for (auto& cand : c->cold().candidates)
                        if (cand.t == VT::Code && cand.code() && !cand.code()->ci().isProto &&
                            !(cand.code()->ci().isSubmethod && k != tc))
                            out.push_back(cand);
                }
                else if (!(c->ci().isSubmethod && k != tc)) { out.push_back(mit->second); return false; }
            }
            if (!walk(k->parent.get())) return false;
            for (auto& e : k->extraParents) if (!walk(e.get())) return false;
            return true;
        };
        walk(tc);
        ValueList taking;
        for (auto& c : out) if (scoreCandidate(c, ValueList{v}) >= 0) taking.push_back(c);
        return taking;
    };
    auto dispatch = [&](const char* name, ValueList cands) {
        Value disp; disp.t = VT::Code; disp.setCode(makePayload<Callable>());
        disp.code()->ciM().name = name;
        disp.code()->ciM().isMultiDispatcher = true;
        disp.code()->ciM().isMethod = true;
        disp.code()->coldM().candidates = std::move(cands);
        return invokeMethod(disp, Value::typeObj(target), ValueList{v});
    };
    const char* via = "COERCE";
    if (ValueList co = candidatesOf("COERCE"); !co.empty()) r = dispatch("COERCE", std::move(co));
    else {
        ValueList nw = candidatesOf("new");
        if (nw.empty()) return false;
        via = "new";
        auto frame = makeSlabShared<Env>();
        frame->parent = tctx().cur;
        frame->define("$*COERCION-TYPE", Value::typeObj(coercion.empty() ? target + "(Any)" : coercion));
        auto saved = tctx().cur;
        tctx().cur = frame;
        try { r = dispatch("new", std::move(nw)); }
        catch (...) { tctx().cur = saved; throw; }
        tctx().cur = saved;
    }
    if (r.t == VT::Hash && r.hashKind == "Failure") return true;
    if (!typeOrSubsetMatches(r, target))
        impossible(std::string("method ") + via + " returned " + (isDefined(r) ? "an instance" : "a type object") +
                   " of " + r.typeName());
    return true;
}

void Interpreter::checkBoxedStrSource(const ClassInfo* cls, const Value& v) {
    for (const ClassInfo* c = cls; c; c = c->parent.get()) {
        if (c->nativeParent.empty()) continue;
        if (c->nativeParent != "Str") return;      // an Int, Num or Rat box takes what numifies
        if (v.isAllomorph() || (v.t == VT::Str && v.hashKind.empty())) return;
        throw RakuError{Value::typeObj("X::AdHoc"),
                        "This type cannot unbox to a native string: P6opaque, " + v.typeName()};
    }
}

// Blob, Buf and their native-width names (blob8, buf16, utf8, Blob[uint16])
bool isBlobFamilyName(const std::string& n) {
    static const std::set<std::string> names = {"Blob", "Buf", "utf8", "blob8", "buf8", "blob16", "buf16",
                                                "blob32", "buf32", "blob64", "buf64"};
    return names.count(n) || n.rfind("Blob[", 0) == 0 || n.rfind("Buf[", 0) == 0;
}

// the compact array-slot proxy (makeArraySlotProxy, below)
static const Value* slotProxyRef(const Value& proxy);
static Value slotProxyReadRef(Interpreter& I, const Value& proxy, const Value& ref);
static Value slotProxyWriteRef(Interpreter& I, const Value& proxy, const Value& ref, const Value& nv);

// A shared-cell proxy is its cell, FETCH and STORE; only one a kept List's
// item for a typed variable is tagged with (noteKeptVarType) holds more. So
// a write through any other binding pays a size test, inline, and is the
// plain store it was (keptTypedStore otherwise).
static constexpr size_t kPlainCellProxyKeys = 3;
static inline bool keptTagged(const Value& proxy) {
    return proxy.t == VT::Hash && proxy.hash() && proxy.hash()->size() > kPlainCellProxyKeys;
}
thread_local const void* t_proxyOwnCall = nullptr;
Value Interpreter::deproxy(Value v) {
    if (v.t == VT::Hash && v.hashKind == proxyKind() && v.hash()) {
        if (const Value* r = slotProxyRef(v)) return slotProxyReadRef(*this, v, *r);   // compact slot: no call
        if (PRef<Value> c = cellOfProxy(&v)) return *c;   // a shared cell (makeSharedCellProxy): no call
        auto it = v.hash()->find("FETCH");
        if (it == v.hash()->end()) return v;
        ProxyOwnCall own(v);   // (its FETCH takes the Proxy itself: paramTakesValue)
        // FETCH may be written as a `method` — XML::Element's is — in which case the
        // Proxy is its INVOCANT, not its first positional.
        if (it->second.t == VT::Code && it->second.code() && it->second.code()->ci().isMethod)
            return invokeMethod(it->second, v, {});
        return callCallable(it->second, { v });
    }
    return v;
}

// A return type check judges what a PROXY holds, as Rakudo deconts it: an
// attribute bound to a variable (`$!model := $type`) reads back as the shared
// cell's Proxy, and Red's `method model(--> Mu:U) { …; $!model }` died
// "expected Mu:U but got Proxy". The container itself goes back unless the
// check changed the value (a coercion, a constant return), so `is rw` writes.
Value Interpreter::checkRetTypeOfProxy(const Callable& c, Value v) {
    Value inner = deproxy(v);
    for (int hop = 0; hop < 8 && inner.t == VT::Hash && inner.hashKind == proxyKind() && inner.hash(); hop++)
        inner = deproxy(inner);   // (a FETCH answering a Proxy)
    if (inner.t == VT::Hash && inner.hashKind == proxyKind()) return v;
    Value r = checkRetType(c, inner);
    return valueEqv(r, inner) ? v : r;
}

// `$proxy = v` runs STORE. Rakudo hands the container in as well, so a
// `sub ($, $v)` STORE — the spelling every module uses — takes the value in its
// SECOND parameter; a one-parameter STORE still gets just the value.
Value Interpreter::proxyStore(const Value& proxy, const Value& v) {
    if (const Value* r = slotProxyRef(proxy)) return slotProxyWriteRef(*this, proxy, *r, v);   // compact slot: no call
    if (PRef<Value> c = cellOfProxy(&proxy)) {   // a shared cell: no call
        if (RAKUPP_UNLIKELY(c->readonly)) throwNotWritable(*c);   // (a readonly parameter's, bound: cellProxyStore)
        if (RAKUPP_UNLIKELY(keptTagged(proxy))) *c = keptTypedStore(proxy, v);
        else if (RAKUPP_UNLIKELY(v.t == VT::Nil)) *c = Value::any();   // (Nil restores the default, Any for an untyped one)
        else *c = v;
        return *c;
    }
    auto it = proxy.hash()->find("STORE");
    if (it == proxy.hash()->end()) return v;
    ProxyOwnCall own(proxy);   // (its STORE takes the Proxy itself: paramTakesValue)
    // `method ($val)` takes the Proxy as its invocant; `sub ($, $v)` takes it as the
    // first positional. Both spellings appear in the wild — XML uses the method form.
    if (it->second.t == VT::Code && it->second.code() && it->second.code()->ci().isMethod)
        return invokeMethod(it->second, proxy, { v });
    return codeArity(it->second) >= 2 ? callCallable(it->second, { proxy, v })
                                      : callCallable(it->second, { v });
}

// `$proxy op= v` and `++$proxy` answer what the container holds after the
// store. An engine Proxy's STORE says (a shared cell's typed store coerced it,
// a narrow CArray element kept the low bits: `$bytes[0] -= 5` is 252). A user's
// STORE answers whatever its block ends on, and is not asked again: the value
// that was stored stands for it.
Value Interpreter::proxyStoreHeld(const Value& proxy, const Value& v) {
    const Value* st = proxy.hash() ? proxy.hash()->findPre(proxyKeyStore().s, proxyKeyStore().h) : nullptr;
    const bool engine = st && st->t == VT::Code && st->code() && st->code()->ci().builtin;
    Value held = proxyStore(proxy, v);
    return engine ? held : v;
}

// A store into a slot holding a Proxy (a bound container: `@b[1] := $c`, or a
// user's Proxy) goes through it, as the single-element store does. A slice or
// a list assignment wrote the slot outright, unbinding `$c` instead.
void Interpreter::storeThrough(Value& slot, const Value& v) {
    Value p;
    {
        SlotStripe ws(*this, &slot, RaceAcc::None);   // (a list assignment's scalar, or an element: the classifier decides)
        if (!(slot.t == VT::Hash && slot.hashKind == proxyKind() && slot.hash())) { raceW(&slot) = v; return; }
        p = slot;
    }
    proxyStore(p, v);   // (it may run the user's STORE: not under the stripe)
}

Value Interpreter::makePathProxy(std::shared_ptr<Env> scope, Expr* path) {
    escapeRefs(path, scope.get());   // PARALLEL-SCALING-PLAN P2: it re-reads the path from anywhere
    Value proxy = Value::makeHash(); proxy.hashKind = proxyKind();
    slotProxyPair(proxy,
        [scope, path](Interpreter& I, ValueList&) -> Value {
            auto saved = I.tctx().cur; I.tctx().cur = scope;
            Value r;
            try { r = I.eval(path); } catch (...) { I.tctx().cur = saved; throw; }
            I.tctx().cur = saved;
            return r;
        },
        [scope, path](Interpreter& I, ValueList& sa) -> Value {
            Value nv = sa.empty() ? Value::any() : sa[0];
            auto saved = I.tctx().cur; I.tctx().cur = scope;
            try { if (Value* slot = I.lvalue(path)) *slot = nv; }
            catch (...) { I.tctx().cur = saved; throw; }
            I.tctx().cur = saved;
            return nv;
        });
    return proxy;
}

// `$a := $b` binds $a to the CONTAINER $b holds, not to the slot named $b —
// which is the whole difference between the two operators. Assignment writes
// through a shared container, so `$b = 5` is visible as `$a`; REBINDING does
// not, because `$b := 5` gives the name $b a different container and leaves $a
// holding the one it was bound to.
//
// A slot-name alias cannot express that: it follows the NAME, so a rebound
// source dragged every alias along with it. `my $prev := $pulled` inside a loop
// that rebinds `$pulled` each turn therefore saw the CURRENT item as its
// "previous" one, which is Hash::int's push (and the PDF family behind it)
// reporting `expected int but got Str`.
//
// So the source's slot is PROMOTED on first alias: its value moves into a cell
// both names then proxy. A later `$b := …` overwrites $b's slot outright,
// dropping its proxy and leaving the cell — and $a — exactly as they were.
const char* kCellKey = "\x01" "cell";   // \x eats hex digits: keep the tag separate

// What `=:=` compares: the cell a Proxy-bound slot shares, the element a
// compact slot alias (take-rw, `my $x := @a[1]`) names, else the slot itself.
// A real cell (Value::isCell) arrives here already dereferenced, as the address
// of the Value every bound name reaches.
const void* Interpreter::containerId(const Value* slot) {
    for (int hop = 0; slot && hop < 16; hop++) {
        if (auto c = cellOfProxy(slot)) return c.get();
        size_t ix = 0;
        if (slot->t == VT::Hash && slot->hashKind == "Proxy" && slot->hash())
            if (ValueList* arr = slotProxyTarget(*slot, ix))
                if (ix < arr->size()) { slot = &(*arr)[ix]; continue; }
        return slot;
    }
    return slot;
}

// The shared cell a VARIABLE's container lives in, from the scope that owns it:
// its storage slot is promoted on first use (Value::promoteToCell), and a slot
// an older bind already made a Proxy-cell answers with that cell. Null for a
// slot holding any other Proxy — a user's, or an env-slot alias.
PRef<Value> Interpreter::varCell(Env* owner, const std::string& name) {
    Value* raw = owner ? owner->localRaw(name) : nullptr;
    if (!raw) return nullptr;
    if (raw->isCell()) return raw->cellS();
    if (auto c = cellOfProxy(raw)) return c;
    if (raw->t == VT::Hash && raw->hashKind == "Proxy") return nullptr;
    // Promotion REWRITES the slot, and a Value is several words: a thread
    // reading the variable meanwhile saw its old Str emptied (""), its tag
    // already Any, or a Cell kind with no cell behind it (a SIGSEGV). Only a
    // read of the variable gets here — `start { f(:$tmp) }` on eight workers
    // promoted one outer `$tmp` eight times over — so while workers are live
    // a slot not yet promoted stays as it is, and the caller holds the value
    // (a Pair's .value then does not write back; `given` writes back at exit).
    // A private slot is safe: no other thread can be reading it (promotionSafe).
    if (!promotionSafe(owner, raw)) return nullptr;
    return raw->promoteToCell();
}

// `our $x` declares a NAME for the package's variable, which is one container:
// a cell held in GLOBAL under the published name, with `$x` in the declaring
// scope bound to it, as Rakudo binds an `our` lexical to its stash entry. Each
// run of the declaration binds the name again and nothing else. Before, a run
// installed a fresh Proxy view as the variable and re-published it, flushing
// the dispatch cache: `for ^400_000 { our $n += 1 }` cost ~8k instructions a
// turn (ledger O26), every later read of `$n` was a FETCH call, `for ^3 { our
// $n; $n++ }` counted to 1, `our $n = 100; for ^3 { our $n; $n++ }` lost the
// 100, and `{ our $x = 1; $x := 5 }` rebound the package's variable where
// Rakudo rebinds only the name.
//
// May this declaration share the package's cell at all? Not an `&` name, a
// qualified one, an exported one (one container under the BARE name, its own
// arm), a pseudo-package's or a `::T` stub.
bool Interpreter::ourShareable(const VarExpr* ve) {
    const VarDeclInfo& vd = ve->d();
    const std::string& n = ve->name;
    return n.size() >= 2 && (n[0] == '$' || n[0] == '@' || n[0] == '%') &&
           (nameLetterAt(n, 1) || (n[1] == '_' && n.size() > 2)) && n.find("::") == std::string::npos &&
           !ve->viaPseudoPkg && !vd.namedBind && vd.declStubType.empty();
}
// …and with nothing for the declaring scope to record about the name: no type,
// default, trait or shape. Those run the declaration's own path, which keeps
// that record in the scope and hands its initial value to ourCell (ledger O28:
// a re-run `our Int $x` lost its type check, `our $d is default(5)` its value).
bool Interpreter::ourPlain(const VarExpr* ve) {
    const VarDeclInfo& vd = ve->d();
    return vd.declType.empty() && !vd.declTypeExpr && vd.declCoerce.empty() && !vd.declDefault &&
           !vd.declDynamic && !vd.declSmiley && !vd.declWhereExpr && vd.containerIs.empty() && !vd.declShape;
}
// The package an `our` belongs to is the one around it LEXICALLY: a method's or
// a package sub's `our $k` is its package's `$k` wherever the call comes from
// (ledger O28: `class C { our $k = 5; method k { our $k } }` read GLOBAL's).
// The routine closed over its package's body scope, which records the prefix;
// with none in the chain it is the running code's.
const std::string& Interpreter::ourPkgPrefix(Env* de) {
    for (Env* e = de; e; e = e->parent.get())
        if (e->ex && !e->ex->pkgPrefix.empty()) return e->ex->pkgPrefix;   // (a package body, or a unit package's file)
    return tctx().pkgPrefix;
}
// The package's cell, with the name bound to it in `de`; null when the
// declaration cannot share one, or — with no `init`, the plain form's call —
// is not plain. `init` is the value a new cell starts with.
Value* Interpreter::ourCell(const VarExpr* ve, Env* de, Value* init) {
    if (!global_ || !de || !ourShareable(ve) || (!init && !ourPlain(ve))) return nullptr;
    const std::string& n = ve->name;
    Env* g = global_.get();
    const std::string& pfx = ourPkgPrefix(de);
    if (pfx.empty()) globalPkgVars_.insert(n);   // GLOBAL's: `$*n` finds it (dynMiss)
    // (outside a package the published name is the name: no string to build)
    std::string qual;
    const std::string& pub = pfx.empty() ? n : (qual = ourPublishedName(n, pfx));
    PRef<Value> cell;
    if (g->localRaw(pub)) {
        cell = varCell(g, pub);   // a plain slot becomes the cell
        if (!cell) return nullptr;
    } else {
        noteSymbolMutation("our-declaration publish");
        cell = makePayload<Value>(init ? std::move(*init) : declInitial(ve, n[0]));
        g->define(pub, Value::cellHolder(cell));
    }
    if (de != g || pub != n) {
        Value* have = de->localRaw(n);
        if (!have || !have->isCell() || have->cellS().get() != cell.get()) de->define(n, Value::cellHolder(cell));
    }
    return cell.get();
}

// Does `ve`'s name, as this scope sees it, share the cell its published name
// holds? Then an `our` assignment has nothing left to publish.
bool Interpreter::ourBoundToCell(const VarExpr* ve) {
    if (!global_ || !tctx().cur) return false;
    Value* lraw = tctx().cur->findRaw(ve->name);
    if (!lraw || !lraw->isCell()) return false;
    const std::string& pfx = ourPkgPrefix(tctx().cur.get());
    Value* graw = pfx.empty() ? global_->localRaw(ve->name) : global_->localRaw(ourPublishedName(ve->name, pfx));
    return graw && graw->isCell() && graw->cellS().get() == lraw->cellS().get();
}

// The simple-assign lane (evalAssign) for a name that is not a pad slot but is
// bound to a shared cell: an `our` — its declaration binds the name here and
// now, the -n idiom's `our $n += .chars` — or a `:=` alias. The proof the
// layout's verdict gives a pad slot (declared untyped), this gives by asking
// the scope that owns the name: it records no type, default, constraint,
// coercion, constant, bound value or rw link for it. The lane checks the
// VALUE itself as it does for a pad slot. (ledger O27: `$n += 1` on an `our`
// took evalAssignInner's full path, ~1.8k instructions a turn over a `my`.)
Value* Interpreter::cellLaneSlot(VarExpr* tv, Env* cur) {
    if (tv->declare) {
        Env* de = cur;
        while (de->loopFrame && de->parent) de = de->parent.get();
        return ourCell(tv, de);   // (the classifier took only a plain `our`)
    }
    Env* owner = nullptr;
    Value* raw = cur->findRaw(tv->name, &owner);
    if (!raw || !raw->isCell() || !owner) return nullptr;
    if (const EnvExtras* x = owner->ex.get()) {
        const std::string& n = tv->name;
        if (x->varDefault.count(n) || x->varDefaultType.count(n) || x->varCoerce.count(n) ||
            x->varSmiley.count(n) || x->varWhere.count(n) || x->varConstant.count(n) ||
            x->varValueBound.count(n) || x->rwLinks.count(n) || x->rwRoots.count(n) ||
            x->rwDirect.count(n) || x->rwDead.count(n) || x->rwCelled.count(n))
            return nullptr;
    }
    return raw->deref();
}

// The `our` a cell cannot serve — varCell declined (another view answers for
// the published name, or workers are live and the slot not private) or the
// name cannot share one: the declaring scope keeps the variable and the
// published name becomes a view onto it, or the scope aliases a view an
// earlier `our` published (`sub foo { our $foo = 3 }; foo(); our $foo` reads
// 3, our.t). The global scope's own `our` is simply its variable.
Value Interpreter::ourViewFallback(const VarExpr* ve, const std::shared_ptr<Env>& deh, Value init) {
    Env* de = deh.get();
    if (global_ && de == global_.get()) globalPkgVars_.insert(ve->name);   // (GLOBAL's, see dynMiss)
    if (!global_ || de == global_.get() || ve->name.size() < 2) return de->define(ve->name, std::move(init));
    const std::string pub = ourPublishedName(ve->name, ourPkgPrefix(de));
    if (!de->local(ve->name))
        if (Value* g = global_->local(pub); g && g->t == VT::Hash && g->hashKind == "Proxy") {
            Value view = *g;
            de->define(ve->name, view);
            return deproxy(view);
        }
    if (!de->local(ve->name)) de->define(ve->name, std::move(init));
    noteSymbolMutation("our-declaration publish (no initialiser)");
    global_->define(pub, makeEnvSlotProxy(deh, ve->name));
    Value* dp = de->local(ve->name);
    return dp ? *dp : Value::any();
}

// The shared cell behind the VARIABLE an already-evaluated expression names —
// `$v`, or the one `my $v = 42` / `my $ = 42` just declared — promoted on first
// use, so a Pair built from it (`a => $v`) holds that very container, as
// Rakudo's does. Null for anything else: a value, an element, `$_`, a
// parameter still linked the old way — and a name bound to a VALUE (a
// readonly parameter, `my $x := 42`), which has no container to share: a Pair
// over it holds the value, read-only, and `*boundToValue` says so. (Sharing
// that slot handed its readonly mark to whatever copied the Pair's value —
// `C.new(q => $v)` left the attribute unassignable.)
PRef<Value> Interpreter::exprVarCell(const Expr* e, bool* boundToValue, Env* scope) {
    Env* const sc = scope ? scope : tctx().cur.get();   // (a caller's frame, for FlatRw)
    if (e && e->kind == NK::Assign) {
        auto* as = static_cast<const Assign*>(e);
        if (as->op != "=" || !as->target || as->target->kind != NK::VarExpr ||
            !static_cast<const VarExpr*>(as->target.get())->declare) return nullptr;
        e = as->target.get();
    }
    if (!e || e->kind != NK::VarExpr || !sc) return nullptr;
    // `SETTING::<$x>` / `PROCESS::<$x>` name ANOTHER scope's variable, by
    // that package's rules — never the lexical `$x` the name would find here
    if (!static_cast<const VarExpr*>(e)->d().pseudoPkg.empty() || static_cast<const VarExpr*>(e)->processScoped)
        return nullptr;
    const std::string& n = static_cast<const VarExpr*>(e)->name;
    // A SIGILLESS name bound to a container (`sub f(\t)` handed `$x`) IS that
    // container — `$!t := t` and `my $z := t` alias the caller's variable. One
    // bound to a value (`f(42)`) has none, and stays out.
    if (!n.empty() && (ascii::isalpha((unsigned char)n[0]) || n[0] == '_')) {
        Env* own = nullptr;
        Value* raw = sc->findRaw(n, &own);
        if (raw && own && raw->isCell()) return varCell(own, n);
        return nullptr;
    }
    // (an anonymous `my $` is named `$` + "\x01anonN" by the parser)
    if (n.size() < 2 || n[0] != '$' || n == "$_" ||
        !(nameLetterAt(n, 1) || n[1] == '_' || n[1] == '\x01')) return nullptr;
    Env* own = nullptr;
    Value* raw = sc->findRaw(n, &own);
    if (!raw || !own) return nullptr;
    if (own->ex && (own->ex->rwLinks.count(n) || own->ex->rwDirect.count(n))) return nullptr;
    if (const Value* v = raw->deref(); v->readonly || v->immutableBind) {
        if (boundToValue) *boundToValue = true;
        return nullptr;
    }
    return varCell(own, n);
}

// `my $x := $!a` / `my \x = $!a` (sigilDeclBind): the ATTRIBUTE's container.
// Its slot becomes a Proxy over a shared cell — attribute reads see through
// one, as the `$!str := $s` target arm of evalAssignInner relies on — and the
// name holds the cell, so a write through either reaches both; a typed
// attribute's type goes with it. False: not this shape, nothing done.
bool Interpreter::bindAttrAlias(Assign* a, bool sigilDeclBind) {
    if (!(opEq(a->op, ":=") || sigilDeclBind) || a->target->kind != NK::VarExpr ||
        a->value->kind != NK::VarExpr)
        return false;
    auto* tv = static_cast<VarExpr*>(a->target.get());
    auto* sv = static_cast<VarExpr*>(a->value.get());
    const std::string& sn = sv->name;
    const bool lexTarget = tv->name.size() > 1 && tv->name[0] == '$' &&
        (nameLetterAt(tv->name, 1) || tv->name[1] == '_');
    if (!(sn.size() > 2 && sn[0] == '$' && sn[1] == '!' && (lexTarget || sigilDeclBind) && !sv->declare))
        return false;
    PRef<Value> cell;
    Value* const srcSlot = attrContainer(sv, cell);
    if (!cell && srcSlot && ncIsPlace(*srcSlot)) { Value p = *srcSlot; *lvalue(tv) = p; return true; }   // (a CStruct's number field)
    if (!cell) return false;
    const Value alias = keptTyped(*srcSlot) ? *srcSlot : Value::cellHolder(cell);
    Value* blv = lvalue(tv);
    Value* traw = tctx().cur->findRaw(tv->name);
    if (traw && traw->deref() == blv) *traw = alias;
    else *blv = alias.isCell() ? makeSharedCellProxy(cell) : alias;
    return true;
}
// The slot of the attribute `$!a`, made to hold a container others can share:
// a Proxy over `cell`, with the type it was declared. (`cell` stays empty for
// one that has a Proxy of its own, or is a CStruct's field.)
Value* Interpreter::attrContainer(VarExpr* sv, PRef<Value>& cell) {
    Value* srcSlot = nullptr;
    try { srcSlot = lvalue(sv); } catch (RakuError&) { srcSlot = nullptr; }
    tctx().rwMirror.clear();
    tctx().rwMirrorSigil = 0;
    const ClassAttr* const at = tctx().lastLvalueAttr;   // `has Int $.a`: the alias checks it too
    ClassInfo* const cls = tctx().lastLvalueAttrCls;
    tctx().lastLvalueAttr = nullptr;
    tctx().lastLvalueAttrType.clear();
    tctx().lastLvalueAttrDefault = nullptr;
    cell = srcSlot ? cellOfProxy(srcSlot) : nullptr;
    if (!cell && srcSlot && !ncIsPlace(*srcSlot) && !srcSlot->isCell() && !(srcSlot->t == VT::Hash && srcSlot->hashKind == "Proxy")) {
        cell = makePayload<Value>(*srcSlot);
        Value shared = makeSharedCellProxy(cell);
        if (at) keptAttrTags(*at, cls, shared);
        *srcSlot = std::move(shared);
    }
    return srcSlot;
}

// `$x := my $c` / `@b[1] := my $c = 4`: the right side DECLARES the container it
// names, so the declaration runs first and the bind takes that variable. The
// bind arms looked `$c` up before the declaration made it, and the declaration
// then made a fresh one, so `@b[1] = 9` never reached `$c` (the sigilless
// `my \x = my $y` has its own arm for the same reason). False: not this shape.
bool Interpreter::bindToDeclared(Assign* a, bool sink, Value& out) {
    if (!opEq(a->op, ":=") || !a->target || !a->value ||
        (a->target->kind != NK::VarExpr && a->target->kind != NK::Index))
        return false;
    const Expr* v = a->value.get();
    if (v->kind == NK::Assign && opEq(static_cast<const Assign*>(v)->op, "="))
        v = static_cast<const Assign*>(v)->target.get();
    if (!v || v->kind != NK::VarExpr) return false;
    auto* dv = static_cast<const VarExpr*>(v);
    if (!dv->declare || dv->name.size() < 2 || dv->name[0] != '$' || !dv->d().pseudoPkg.empty() ||
        !(nameLetterAt(dv->name, 1) || dv->name[1] == '_' || dv->name[1] == '\x01'))
        return false;
    eval(a->value.get());
    Assign alias;
    alias.op = ":=";
    alias.target.reset(a->target.get());
    alias.value = std::make_unique<VarExpr>(dv->name);
    struct Give { Assign& a; ~Give() { a.target.release(); } } give{alias};
    out = evalAssign(&alias, sink);
    return true;
}

// `($a, 42)[k]` with a single, in-range Int subscript: the literal's item k.
Expr* Interpreter::listLiteralItem(Index* ix) {
    if (!ix || ix->isHash || !ix->index || !ix->adverb.empty() || ix->multiDim || !ix->base ||
        ix->base->kind != NK::ListExpr) return nullptr;
    auto* le = static_cast<ListExpr*>(ix->base.get());
    if (!plainListLiteral(le) || ix->index->kind == NK::ListExpr || ix->index->kind == NK::Range ||
        ix->index->kind == NK::Whatever) return nullptr;
    Value k = eval(ix->index.get());
    if (k.t != VT::Int) { parkSubscript(ix->index.get(), k); return nullptr; }
    long long n = k.toInt();
    if (n < 0 || n >= (long long)le->items.size()) { parkSubscript(ix->index.get(), k); return nullptr; }
    return le->items[(size_t)n].get();
}

// A list that holds CONTAINERS (Value::holdsContainers) read as a VALUE: a
// fresh buffer in which each container gives what it holds. Everything that
// walks elements raw — the built-in methods, the operators — gets this.
Value Interpreter::decontList(const Value& v) {
    if (!v.arr()) return v;
    Value out = v;
    out.setArr(makePayload<ValueList>(*v.arr()));
    out.xw().holdsCells = false;
    for (auto& e : *out.arr()) {
        if (e.t == VT::Hash && e.hashKind == "Proxy" && e.hash()) e = deproxy(e);
        else if (e.isCell()) e = *e.cellS();
        e.readonly = e.immutableBind = false;
    }
    return out;
}

// A variable bound to an element (`my $e := @a[0]`), or to a Proxy of the
// program's, holds that container itself and has no cell of its own.
bool Interpreter::varHoldsPlace(const Expr* e, Env* scope, Value& out) {
    if (!e || e->kind != NK::VarExpr || !scope) return false;
    const std::string& n = static_cast<const VarExpr*>(e)->name;
    const Value* raw = n.size() > 1 && n[0] == '$' && n != "$_" ? scope->findRaw(n) : nullptr;
    if (!raw || raw->t != VT::Hash || raw->hashKind != "Proxy" || cellOfProxy(raw) || !isContainerElem(*raw)) return false;
    out = *raw;
    return true;
}
// A LIST ELEMENT that is the container a variable expression names (`$a`,
// `my $ = 3`): a Proxy over the variable's cell, the form element storage
// reads through. False when `e` names no variable.
bool Interpreter::containerElemFor(const Expr* e, Value& out) {
    if (varHoldsPlace(e, tctx().cur.get(), out)) return true;
    auto c = exprVarCell(e);
    if (!c) return false;
    out = makeSharedCellProxy(std::move(c));
    return true;
}
// A list literal that is KEPT — assigned or bound to a scalar, passed as an
// argument, pushed — holds the containers of the variables and elements among
// its items, as Rakudo's List does: `my $m = ($c, 2); $m[0] = 5` writes $c,
// while element 1, a value, still refuses.
//
// An ELEMENT (`(@a[0], 2)`, `(%h<k>, 2)`) gets a container of its own first:
// the slot's value moves into a cell that the slot and the List both proxy, as
// `@a[0] := $x` leaves it. The cell is the container, not the position, so the
// List keeps it through a later `.shift` or `:delete` as Rakudo's does
// (S32-hash/delete-adverb.t keeps the deleted value). The key is evaluated a
// second time to find the slot, so only one that reads the same again — a
// literal, a variable — is taken; a typed or native container, whose stores
// check what they take, keeps the value.
void Interpreter::keepListContainers(const ListExpr* l, Value& list) {
    if (!list.arr() || list.arr()->size() != l->items.size() || !tctx().cur) return; // a slip moved positions
    bool holds = false;
    for (size_t i = 0; i < l->items.size(); i++) {
        const Expr* it = l->items[i].get();
        Value c;
        if ((it->kind == NK::VarExpr || it->kind == NK::Assign) && containerElemFor(it, c)) {
            noteKeptVarType(it, c);
            (*list.arr())[i] = std::move(c);
            holds = true;
            continue;
        }
        if (it->kind == NK::MethodCall || (it->kind == NK::Index && static_cast<const Index*>(it)->base &&
                                           static_cast<const Index*>(it)->base->kind != NK::VarExpr)) {
            if (quietContainer(it, c)) { (*list.arr())[i] = std::move(c); holds = true; }   // (`@g[0][1]`, `$o.y`)
            continue;
        }
        if (it->kind != NK::Index) continue;
        auto* ix = const_cast<Index*>(static_cast<const Index*>(it));
        if (!ix->index || !ix->base || ix->base->kind != NK::VarExpr ||
            (ix->index->kind != NK::IntLit && ix->index->kind != NK::StrLit && ix->index->kind != NK::VarExpr))
            continue;
        if (Value* bv = tctx().cur->find(static_cast<const VarExpr*>(ix->base.get())->name);
            !bv || !bv->ofType().empty() || bv->objKeyed || (bv->t == VT::Array && bv->isList))
            continue;
        Value* slot = peekElemSlot(ix);
        if (!slot) continue;
        PRef<Value> cell = cellOfProxy(slot);
        if (!cell) {
            if (slot->t == VT::Hash && slot->hashKind == "Proxy") continue;   // a user's Proxy: its own container
            cell = makePayload<Value>(*slot);
            *slot = makeSharedCellProxy(cell);
        }
        (*list.arr())[i] = makeSharedCellProxy(std::move(cell));
        holds = true;
    }
    if (holds) list.markHoldsContainers();
}
// …and a kept `@a.head(n)` / `@a.tail(n)` (`my $h = …`, `my \h = …`) holds the
// array's ELEMENT containers, as Rakudo's Seq does: `@a[0] = 42` after it shows
// through `h`, and through `$h` read before the write, which is when Rakudo's
// lazy head first reads the array (issue #215). The head's elements are the
// array's first positions, the tail's its last, read where they are as the
// slot alias `my \x = @a.head` binds is (makeArraySlotProxy), and kept as it
// keeps them once the array shrinks below them.
//
// A position is not a container, though: `@a = 7, 8, 9` refills the same
// storage, where Rakudo's STORE makes new containers and the Seq keeps the old
// ones. So the Seq's elements also share a buffer of their own, which holds
// what each last read (an array that shrank below them keeps it, as a slot
// alias's kSlotLast does). The refill finds the buffers by the array's storage
// (keptEndsRefill), fills them with what the array held and marks them
// detached (kPayKeptDetached): the elements read and write the buffer from then
// on. A native or lazy array has no containers and keeps the values.
//
// Each element is a proxy of four entries over one shared FETCH/STORE pair, as
// the slot alias is: a closure pair cost two 720-byte Callables an element.
static long long slotPack(size_t idx, size_t size);
static size_t slotIdx(const Value& ref);
static size_t slotSize(const Value& ref);
static Value nativeFill(const std::string& t);
static const ProxyKey& kKeptArr() { static const ProxyKey k("\x01" "karr"); return k; }    // the array: as kSlotArr
static const ProxyKey& kKeptBuf() { static const ProxyKey k("\x01" "kbuf"); return k; }    // the buffer; `i` the place in it
std::atomic<bool> g_keptEndsLive{false};
namespace {
// the buffer of a list of src's elements at `at` (null: from, from+1, …), and src's length then
struct KeptBuf {
    PRef<ValueList> buf;
    std::shared_ptr<const std::vector<size_t>> at;
    size_t from, size;
    size_t pos(size_t j) const { return at ? (*at)[j] : from + j; }
};
struct KeptEndsReg {
    std::mutex mu;
    // by the array's storage; a buffer nothing else holds is a Seq that has gone
    std::unordered_map<const ValueList*, std::vector<KeptBuf>> bySrc;
    size_t adds = 0, misses = 0;
};
KeptEndsReg& keptEndsReg() { static auto* r = new KeptEndsReg; return *r; }
void keptEndsPrune(std::vector<KeptBuf>& v) {
    v.erase(std::remove_if(v.begin(), v.end(), [](const KeptBuf& b) { return b.buf.use_count() < 2; }), v.end());
}
// …every storage's, dropping those with no Seq left: once none is, a refill
// stops asking (g_keptEndsLive). Under the registry's lock.
void keptEndsSweep(KeptEndsReg& r) {
    for (auto it = r.bySrc.begin(); it != r.bySrc.end();) {
        keptEndsPrune(it->second);
        it = it->second.empty() ? r.bySrc.erase(it) : std::next(it);
    }
    if (r.bySrc.empty()) g_keptEndsLive.store(false, std::memory_order_relaxed);
}
// the array, the buffer and the place in it, or false for a proxy of another kind
bool keptParts(const Value& proxy, const Value*& arr, const Value*& buf) {
    if (!proxy.hash()) return false;
    arr = proxy.hash()->findPre(kKeptArr().s, kKeptArr().h);
    buf = proxy.hash()->findPre(kKeptBuf().s, kKeptBuf().h);
    return arr && buf && arr->arr() && buf->arr();
}
bool keptDetached(const Value& buf) {
    return buf.arrS().body()->pflags_.load(std::memory_order_acquire) & kPayKeptDetached;
}
}   // namespace

void keptEndsRefillSlow(const ValueList* src) {
    KeptEndsReg& r = keptEndsReg();
    std::lock_guard<std::mutex> lk(r.mu);
    auto it = r.bySrc.find(src);
    // (a refill of another array: now and then, see whether any Seq is left)
    if (it == r.bySrc.end()) { if (++r.misses % 64 == 0) keptEndsSweep(r); return; }
    keptEndsPrune(it->second);
    // Two Seqs over the array hold the SAME old containers: a write through one
    // shows in the other. Each position they share becomes one cell both hold.
    const bool several = it->second.size() > 1;
    std::unordered_map<size_t, Value> cells;
    for (KeptBuf& b : it->second) {
        if (b.buf.body()->pflags_.load(std::memory_order_relaxed) & kPayKeptDetached) continue;
        // (an array that shrank below the Seq already left it what it last read)
        if (src->size() >= b.size)
            for (size_t j = 0; j < b.buf->size(); j++) {
                const size_t idx = b.pos(j);
                Value v = idx < src->size() ? (*src)[idx] : Value::any();
                if (several && !cellOfProxy(&v)) {
                    Value& c = cells[idx];
                    if (c.t != VT::Hash) c = makeSharedCellProxy(makePayload<Value>(std::move(v)));
                    v = c;
                }
                (*b.buf)[j] = std::move(v);
            }
        b.buf.body()->pflags_.fetch_or(kPayKeptDetached, std::memory_order_release);
    }
    r.bySrc.erase(it);
    if (r.bySrc.empty()) g_keptEndsLive.store(false, std::memory_order_relaxed);
}

// ---- the readers of an Array's storage (ArrayReader, InterpreterParts.h) ----
// By the storage, in an open-addressed table behind a spinlock: a map or grep
// over a three-element Array pays for a place in it and for leaving it, so
// neither may allocate. A reader that left leaves a mark (kReaderGone) the
// probes walk past; the table is rebuilt when marks and readers fill half.
std::atomic<uint32_t> g_arrayReaders{0};
namespace {
ArrayReader* const kReaderGone = reinterpret_cast<ArrayReader*>(uintptr_t(1));
struct ReaderTab {
    std::atomic_flag lock = ATOMIC_FLAG_INIT;
    std::vector<ArrayReader*> slots = std::vector<ArrayReader*>(64, nullptr);
    size_t used = 0, gone = 0;
    size_t home(const void* s) const {
        return (size_t)(((uintptr_t)s >> 4) * 0x9E3779B97F4A7C15ull >> 20) & (slots.size() - 1);
    }
    void put(ArrayReader* r) {
        size_t i = home(r->src);
        while (slots[i] && slots[i] != kReaderGone) i = (i + 1) & (slots.size() - 1);
        if (slots[i] == kReaderGone) gone--;
        slots[i] = r; r->slot = (uint32_t)i; used++;
    }
    void add(ArrayReader* r) {
        if ((used + gone + 1) * 2 > slots.size()) {
            size_t n = 64;
            while (n < (used + 1) * 4) n <<= 1;
            std::vector<ArrayReader*> was(n, nullptr);
            was.swap(slots);
            used = gone = 0;
            for (ArrayReader* o : was) if (o && o != kReaderGone) put(o);
        }
        put(r);
        g_arrayReaders.fetch_add(1, std::memory_order_relaxed);
    }
    void drop(ArrayReader* r) {
        slots[r->slot] = kReaderGone; used--; gone++;
        g_arrayReaders.fetch_sub(1, std::memory_order_relaxed);
    }
    template <class F> void each(const void* s, F&& f) {   // (f may drop the reader it is handed)
        for (size_t i = home(s); slots[i]; i = (i + 1) & (slots.size() - 1))
            if (slots[i] != kReaderGone && slots[i]->src == s) f(slots[i]);
    }
};
ReaderTab& readerTab() { static auto* t = new ReaderTab; return *t; }
struct ReaderLock {
    std::atomic_flag& f;
    explicit ReaderLock(std::atomic_flag& fl) : f(fl) { while (f.test_and_set(std::memory_order_acquire)) {} }
    ~ReaderLock() { f.clear(std::memory_order_release); }
};
}   // namespace
void ArrayReader::reading(const void* storage) {
    if (!storage || state.load(std::memory_order_relaxed) != 0) return;
    src = storage;
    ReaderTab& t = readerTab();
    ReaderLock g(t.lock);
    t.add(this);
    state.store(1, std::memory_order_release);
}
void ArrayReader::doneSlow() {
    {
        ReaderTab& t = readerTab();
        ReaderLock g(t.lock);
        if (state.load(std::memory_order_relaxed) == 1) { t.drop(this); state.store(0, std::memory_order_release); return; }
    }
    old = nullptr;   // (refilled, and never read again)
    state.store(0, std::memory_order_release);
}
void arrayReadersRefillSlow(const ValueList* src) {
    ReaderTab& t = readerTab();
    bool any = false;
    { ReaderLock g(t.lock); t.each(src, [&](ArrayReader*) { any = true; }); }
    if (!any) return;
    // One list for all of them, as they shared the Array's containers: what one
    // writes through `$_` the other reads. (Copied outside the lock.)
    PRef<ValueList> held = makePayload<ValueList>(*src);
    ReaderLock g(t.lock);
    t.each(src, [&](ArrayReader* r) { r->old = held; t.drop(r); r->state.store(2, std::memory_order_release); });
}
// …and an Array that packed itself has unpacked into `list`: who read its
// words reads that list from here on, and a refill of it finds them there
void arrayReadersUnpacked(const void* packed, const ValueList* list) {
    ReaderTab& t = readerTab();
    ReaderLock g(t.lock);
    std::vector<ArrayReader*> moved;
    t.each(packed, [&](ArrayReader* r) { t.drop(r); moved.push_back(r); });
    for (ArrayReader* r : moved) { r->src = list; t.add(r); }
}

static Value keptRead(Interpreter& I, const Value& proxy) {
    const Value *av, *bv;
    if (!keptParts(proxy, av, bv)) return Value::any();
    ValueList& buf = *bv->arr();
    const size_t j = (size_t)bv->i;
    // (an element may hold a container of its own: a cell two Seqs share, `@a[0] := $x`)
    if (keptDetached(*bv)) {
        Value v;
        { Interpreter::ParStripe ps(I, &buf); v = j < buf.size() ? buf[j] : Value::any(); }
        return I.deproxy(std::move(v));
    }
    ValueList* arr = av->arr();
    const size_t idx = slotIdx(*av);
    Value v;
    {
        Interpreter::ParStripe ps(I, arr);
        if (arr->size() < slotSize(*av)) return buf[j];   // shrunk: what it held
        v = idx < arr->size() ? (*arr)[idx] : Value::any();
        if (!(v.t == VT::Hash && v.hashKind == proxyKind() && v.hash())) return buf[j] = v;
    }
    v = I.deproxy(std::move(v));   // (a user's Proxy runs code: not under the stripe)
    Interpreter::ParStripe ps(I, arr);
    return buf[j] = v;
}
static Value keptWrite(Interpreter& I, const Value& proxy, Value nv) {
    const Value *av, *bv;
    if (!keptParts(proxy, av, bv)) return nv;
    if (const Value* g = av->elemDefault().get()) nv = I.elemAliasStore(*g, std::move(nv));   // (as kSlotGuard)
    ValueList& buf = *bv->arr();
    const size_t j = (size_t)bv->i;
    // a slot holding a container of its own takes the store through it — after
    // the stripe is let go, since a user's Proxy runs code
    auto store = [&](ValueList* in, size_t at, bool grow) {
        Value bound;
        {
            Interpreter::ParStripe ps(I, in);
            if (at >= in->size()) {
                if (!grow) return;
                if (at >= ((size_t)1 << 20)) growToIndexCheck((long long)at);   // (an index past the machine's memory)
                while (in->size() <= at) in->push_back(Value::hole());   // (a slice's place past the end)
            }
            Value& slot = (*in)[at];
            if (!(slot.t == VT::Hash && slot.hashKind == proxyKind() && slot.hash())) { slot = nv; return; }
            bound = slot;
        }
        I.proxyStore(bound, nv);
    };
    if (keptDetached(*bv)) { store(&buf, j, false); return nv; }
    ValueList* arr = av->arr();
    { Interpreter::ParStripe ps(I, arr); buf[j] = nv; }
    if (arr->size() >= slotSize(*av)) store(arr, slotIdx(*av), true);   // (shrunk: written to the element it held)
    return nv;
}

// The elements of `holder`'s storage at the positions `at` (null: from,
// from+1, …, k of them), each such a proxy; `holderE` names the array for a
// typed element's message. A place past the end reads (Any) and is written
// into, growing the array, as a slice's is.
static PRef<ValueList> keptElems(Interpreter& I, const Value& holder, const Expr* holderE, size_t from, size_t k,
                                 std::shared_ptr<const std::vector<size_t>> at) {
    PRef<ValueList> arr = holder.arrS();
    const size_t n = arr->size();
    auto pos = [&](size_t j) { return at ? (*at)[j] : from + j; };
    static const Value kFetch = [] {
        Value f; f.t = VT::Code; f.setCode(makePayload<Callable>());
        f.code()->ciM().builtin = [](Interpreter& I, ValueList& a) -> Value {
            return a.empty() ? Value::any() : keptRead(I, a[0]);
        };
        return f;
    }();
    static const Value kStore = [] {   // (two parameters: proxyStore sends the proxy along)
        Value st; st.t = VT::Code; st.setCode(makePayload<Callable>());
        static const std::vector<Param> kTwo(2);
        st.code()->ciM().params = &kTwo;
        st.code()->ciM().builtin = [](Interpreter& I, ValueList& a) -> Value {
            return a.size() < 2 ? (a.empty() ? Value::any() : a.back()) : keptWrite(I, a[0], a[1]);
        };
        return st;
    }();
    // (a typed array's element answers to its type through the alias: #184)
    std::shared_ptr<Value> guard;
    if (!holder.ofType().empty() || holder.elemDefault())
        guard = std::make_shared<Value>(I.elemAliasGuard(holder, false, containerNameOf(holderE, '@')));
    if (guard && guard->t != VT::Array) guard.reset();
    Value bv = Value::array();
    bv.arr()->reserve(k);
    for (size_t j = 0; j < k; j++) bv.arr()->push_back(pos(j) < n ? (*arr)[pos(j)] : Value::any());
    auto els = makePayload<ValueList>();
    els->reserve(k);
    for (size_t j = 0; j < k; j++) {
        // (a slot that already holds an alias hands out that container)
        const Value& el = (*bv.arr())[j];
        if (el.t == VT::Hash && el.hashKind == "Proxy" && el.hash()) { els->push_back(el); continue; }
        Value av; av.t = VT::Array; av.setArr(arr);   // shares the storage
        av.i = slotPack(pos(j), n);
        if (guard) av.elemDefaultM() = guard;
        Value pb = bv; pb.i = (long long)j;
        Value proxy = Value::makeHash(); proxy.hashKind = proxyKind();
        ValueHash& h = *proxy.hash();
        h.addFresh(kKeptArr().s, kKeptArr().h, std::move(av));
        h.addFresh(kKeptBuf().s, kKeptBuf().h, std::move(pb));
        h.addFresh(proxyKeyFetch().s, proxyKeyFetch().h, kFetch);
        h.addFresh(proxyKeyStore().s, proxyKeyStore().h, kStore);
        els->push_back(std::move(proxy));
    }
    {
        KeptEndsReg& r = keptEndsReg();
        std::lock_guard<std::mutex> lk(r.mu);
        auto& live = r.bySrc[arr.get()];
        keptEndsPrune(live);
        live.push_back(KeptBuf{bv.arrS(), std::move(at), from, n});
        if (++r.adds % 64 == 0) keptEndsSweep(r);   // (now and then, the storages whose Seqs have all gone)
        g_keptEndsLive.store(true, std::memory_order_relaxed);
    }
    return els;
}

void Interpreter::keepEndsContainers(const MethodCall* mc, const Value& inv, Value& seq) {
    if (inv.isList || inv.ext() || inv.shape() || !inv.arr() || !seq.arr() || seq.holdsContainers() ||
        !nativeElemTypeOf(inv).empty())
        return;
    const size_t n = inv.arr()->size(), k = seq.arr()->size();
    if (k == 0 || k > n) return;
    seq.setArr(keptElems(*this, inv, mc->inv.get(), mc->method == "head" ? 0 : n - k, k, nullptr));
    seq.markHoldsContainers();
    if (seq.elemView()) seq.xw().view = ElemView{};   // (its elements are the containers now: no mirror)
}

// `my \x = @a[0, 2]`, `$z := @a[1..*]`: a SLICE binds the List of those
// elements' containers (keptElems), as Rakudo's does — a write through it
// lands in the array, `@a = …` leaves it the elements it had. Its keys read
// as a subscript's do: `*` and an endless Range stop at the array's end, `*-1`
// counts back from it, a Str numifies, a negative key dies. A native or lazy
// array has no containers: the List holds its values.
Value Interpreter::sliceAlias(Value& base, const Expr* baseE, Value key) {
    if (base.ext()) forceLazy(base);   // (a finite lazy array, read to its end)
    const size_t n = base.arr()->size();
    auto at = std::make_shared<std::vector<size_t>>();
    auto add = [&](Value k) {
        if (k.t == VT::Code && k.code() && k.code()->ci().isWhateverCode)
            k = callCallable(k, ValueList{Value::integer((long long)n)});
        const long long i = k.toInt();
        if (i < 0) negIndexThrow(i);
        at->push_back((size_t)i);
    };
    if (key.t == VT::Whatever)
        for (size_t i = 0; i < n; i++) at->push_back(i);
    else if (key.t == VT::Range && isEndlessRange(key))
        for (long long i = key.rFrom() + (key.rExFrom() ? 1 : 0); i < (long long)n; i++) add(Value::integer(i));
    else
        for (auto& k : key.flatten()) add(k);
    Value lst = Value::array(); lst.isList = true;
    const std::string natT = nativeElemTypeOf(base);
    if (base.ext() || !natT.empty()) {
        if (base.ext() && !at->empty()) materializeLazy(base, *std::max_element(at->begin(), at->end()) + 1);
        const ValueList& el = *base.arr();
        for (size_t p : *at)
            lst.arr()->push_back(p < el.size() ? el[p] : natT.empty() ? Value::any() : nativeFill(natT));
        return lst;
    }
    lst.setArr(keptElems(*this, base, baseE, 0, at->size(), at));
    lst.markHoldsContainers();
    return lst;
}
// A kept item for a TYPED variable (`my Int $a; f(($a, 2))`), and an ALIAS of
// one (`my $b := $a`, `sub f($x is rw)` handed `$a`, `for $a { }`: #184's twin
// for scalars), carries what a store into the variable checks, found in the
// scope that declared it as enforceTypedAssign finds it: one record under one
// key, so the proxy keeps four entries — [its name, the value Nil resets it
// to, its type, its `:D`/`:U` smiley, the type a coercion type converts to,
// the one it converts from, and whether its type is one of the core nominals
// a conforming value needs nothing past rtTypeMatch for]. keptTypedStore
// applies it; a store through the
// alias was stored as it came, and a Nil stayed Nil. (A `where` clause runs in
// the declaring scope, which the record does not keep: not checked here.)
static const ProxyKey& kKeptKey() { static const ProxyKey k("\x01" "kept"); return k; }
bool Interpreter::keptVarTags(Env* own, const std::string& nm, Value& proxy) {
    if (!own || !own->ex || !proxy.hash()) return false;
    const auto& x = *own->ex;
    auto di = x.varDefault.find(nm);
    auto si = x.varSmiley.find(nm);
    auto ci = x.varCoerce.find(nm);
    std::string type, from, coerce = ci != x.varCoerce.end() ? ci->second : std::string();
    Value dflt = Value::any();
    if (di != x.varDefault.end()) {
        auto dti = x.varDefaultType.find(nm);
        const Value& ty = dti != x.varDefaultType.end() ? dti->second : di->second;
        if (ty.t == VT::Type && !x.varDefaultUntyped.count(nm) && ty.s != "Any" && ty.s != "Mu") type = ty.s.str();
        dflt = di->second;
    }
    if (!coerce.empty()) if (auto fi = x.varCoerce.find(nm + "\x01from"); fi != x.varCoerce.end()) from = fi->second;
    const char sm = si != x.varSmiley.end() ? si->second : 0;
    auto wi = x.varWhere.find(nm);
    // (a native carries its own tags on the value, and an untyped variable with
    // no `is default` or `where` resets to Any anyway: nothing to keep)
    if (!type.empty() && !typeNameLead(type[0]) && isNativeTypeName(type)) return false;
    if (type.empty() && !sm && coerce.empty() && wi == x.varWhere.end() && (dflt.t == VT::Any || (dflt.t == VT::Type && dflt.s == "Any")))
        return false;
    // …and a `where`, run in the scope that declared it (held weakly: the record
    // lives in that scope's own keptAliases)
    Value wc = Value::any();
    if (wi != x.varWhere.end())
        for (std::shared_ptr<Env> e = tctx().cur; e; e = e->parent)
            if (e.get() == own) {
                std::weak_ptr<Env> wown = e; const Expr* we = wi->second; const std::string vn = nm;
                wc.t = VT::Code; wc.setCode(makePayload<Callable>());
                wc.code()->ciM().builtin = [wown, we, vn](Interpreter& I, ValueList& a) -> Value {
                    if (auto o = wown.lock(); o && !a.empty()) I.varWhereCheckIn(o, we, vn, a[0]);
                    return Value::any();
                };
                break;
            }
    static const std::set<std::string> kCore = {"Int", "Num", "Rat", "Complex", "Str", "Bool"};
    const bool core = kCore.count(type) > 0;
    Value g = Value::array();
    ValueList& l = *g.arr();
    l.reserve(8);
    l.push_back(Value::str(nm));
    l.push_back(std::move(dflt));
    l.push_back(Value::str(std::move(type)));
    l.push_back(Value::str(sm ? std::string(1, sm) : std::string()));
    l.push_back(Value::str(std::move(coerce)));
    l.push_back(Value::str(std::move(from)));
    l.push_back(Value::boolean(core));
    l.push_back(std::move(wc));
    proxy.hash()->addFresh(kKeptKey().s, kKeptKey().h, std::move(g));
    return true;
}
// …and the record of an ATTRIBUTE's container: `has Int $.a` handed out by
// `method a is rw { $!a }`, or bound by `my $x := $!a`, stays what it was
// declared, whoever stores into it and by which name. (A native attribute's
// type rides on its value, as a native variable's does.)
bool Interpreter::keptAttrTags(const ClassAttr& at, ClassInfo* cls, Value& proxy) {
    const Expr* const dflt = at.defaultTrait;
    if (at.sigil != '$' || !proxy.hash() || isNativeTypeName(at.type)) return false;
    const std::string type = at.type == "Any" || at.type == "Mu" ? std::string() : at.type;
    if (type.empty() && !dflt && !at.where && !at.defConstraint) return false;
    Value wc = Value::any();
    if (at.where) {
        const std::string nm = "$!" + at.name;
        const Expr* we = at.where;
        wc.t = VT::Code; wc.setCode(makePayload<Callable>());
        std::weak_ptr<ClassInfo> home;   // (not the class itself: the alias may outlive it)
        if (cls) if (auto it = classes_.find(cls->name); it != classes_.end() && it->second.get() == cls) home = it->second;
        wc.code()->ciM().builtin = [we, nm, home](Interpreter& I, ValueList& a) -> Value {
            if (!a.empty() && !I.attrWhereOk(we, a[0], home.lock().get())) I.rtWhereRefused(a[0], nm.c_str());
            return Value::any();
        };
    }
    Value g = Value::array();
    ValueList& l = *g.arr();
    l.reserve(8);
    l.push_back(Value::str("$!" + at.name));
    l.push_back(dflt ? evalAttrDefaultIn(dflt, cls) : type.empty() ? Value::any() : Value::typeObj(type));
    l.push_back(Value::str(type));
    l.push_back(Value::str(at.defConstraint == 1 ? "D" : at.defConstraint == 2 ? "U" : ""));
    l.push_back(Value::str(at.coerce ? type : std::string()));
    l.push_back(Value::str(""));
    l.push_back(Value::boolean(type == "Int" || type == "Num" || type == "Rat" || type == "Complex" || type == "Str" || type == "Bool"));
    l.push_back(std::move(wc));
    proxy.hash()->addFresh(kKeptKey().s, kKeptKey().h, std::move(g));
    return true;
}
void Interpreter::noteKeptVarType(const Expr* it, Value& proxy) {
    if (it->kind == NK::Assign) it = static_cast<const Assign*>(it)->target.get();
    if (!it || it->kind != NK::VarExpr || !proxy.hash()) return;
    const std::string& nm = static_cast<const VarExpr*>(it)->name;
    Env* own = nullptr;
    if (tctx().cur->findRaw(nm, &own)) keptVarTags(own, nm, proxy);
}
static const Value* keptRecord(const Value& proxy) {
    if (!keptTagged(proxy)) return nullptr;
    const Value* g = proxy.hash()->findPre(kKeptKey().s, kKeptKey().h);
    return g && g->t == VT::Array && g->arr() && g->arr()->size() == 8 ? g : nullptr;
}
bool Interpreter::keptTyped(const Value& proxy) const { return keptRecord(proxy) != nullptr; }
Value Interpreter::keptTypedStore(const Value& proxy, Value v) {
    const Value* g = keptRecord(proxy);
    if (!g) return v;
    const ValueList& k = *g->arr();
    const std::string_view nm = k[0].s;
    const std::string type = k[2].s.copyText();   // (rtTypeMatch and the rest read a std::string)
    const std::string_view sm = k[3].s;
    const std::string_view coerce = k[4].s;
    // Nil — or the undefined hole a callee's `$x = Nil` leaves — resets it
    const bool reset = v.t == VT::Nil || v.t == VT::Any;
    if (reset) v = k[1];
    // (a `where` variable's type is its subset's: what the type refuses is refused as that, `<anon>`)
    else if (k[7].t == VT::Code && !type.empty() && rtIsDefined(v) && !typeOrSubsetMatches(v, type)) rtWhereRefused(v, std::string(nm).c_str());
    else if (k[6].b && rtIsDefined(v) && rtTypeMatch(v, type)) {}   // (the common store: it fits)
    else {
        if (!coerce.empty() && v.typeName() != coerce) v = coerceVarValue(v, std::string(coerce), k[5].s.copyText(), std::string(nm));
        if (!type.empty()) enforceTypedValue(std::string(nm), type, v, global_.get());
    }
    if (k[7].t == VT::Code && !reset) callCallable(k[7], ValueList{v});   // (its `where`; a reset is not judged by it)
    if (sm.empty() || isDefined(v) == (sm == "D")) return v;
    const bool def = isDefined(v);
    const std::string want = (type.empty() ? std::string("Any") : type) + ":" + std::string(sm);
    throwTypedV("X::TypeCheck::Assignment",
        {{"got", v}, {"expected", Value::typeObj(want)}, {"symbol", k[0]}},
        "Type check failed in assignment to " + std::string(nm) + "; expected " + plainTypeName(want) + " but got " + plainTypeName(v.typeName()) +
            (def ? " (" + typeCheckRepr(v) + ")" : " (" + v.typeName() + ") (perhaps Nil was assigned to a :D which had no default?)"));
}
// The container an ALIAS of the variable `nm` (declared in `own`) holds: its
// cell, or for a typed variable a shared-cell Proxy over that cell carrying
// the record above, so a store through the alias answers to the variable's
// type as a store through its name does. An untyped variable's alias is the
// bare cell it always was.
// The Proxy is made once per variable and cell, and kept in its scope while no
// worker thread can be reading that (an `f($n)` of an `is rw` parameter in a
// loop then costs one lookup), the cycle collector walking it as a variable.
// A null `cell` asks for the record alone (`.VAR`, a write-back's check): any
// Proxy of the variable's carries it, and one made for that is not kept.
Value Interpreter::scalarAliasOf(Env* own, const std::string& nm, const PRef<Value>& cell) {
    if (own && own->ex && (own->ex->varDefault.count(nm) || own->ex->varSmiley.count(nm) ||
                           own->ex->varCoerce.count(nm) || own->ex->varWhere.count(nm))) {
        auto& kept = own->ex->keptAliases;
        if (auto it = kept.find(nm); it != kept.end() && (!cell || cellOfProxy(&it->second) == cell)) return it->second;
        Value proxy = makeSharedCellProxy(cell ? cell : makePayload<Value>());
        if (keptVarTags(own, nm, proxy)) {
            if (cell && !(parallelMode_ && runningBodies_.load(std::memory_order_acquire) > 0)) kept[nm] = proxy;
            return proxy;
        }
    }
    return Value::cellHolder(cell);
}
// …and `.VAR` of such an alias: the variable's own Scalar — its name, its
// default and its type (with the smiley) — or Nil when `proxy` carries none
Value Interpreter::keptScalarRecord(const Value& proxy, const Value& value) {
    const Value* g = keptRecord(proxy);
    if (!g) return Value::nil();
    const ValueList& k = *g->arr();
    // (a coercion type is named whole, `Int(Any)`, as Rakudo's `.of` names it)
    Value of = Value::typeObj(!k[4].s.empty() ? k[4].s + "(" + (k[5].s.empty() ? std::string("Any") : k[5].s.copyText()) + ")"
                              : k[2].s.empty() ? std::string("Mu") : k[2].s.copyText());
    if (!k[3].s.str().empty()) of.i = k[3].s.str() == "D" ? 1 : 2;
    Value sc = Value::makeHash(); sc.hashKind = "Scalar";
    (*sc.hash())["name"] = k[0];
    (*sc.hash())["default"] = k[1];
    (*sc.hash())["of"] = of;
    (*sc.hash())["value"] = value;
    return sc;
}
// …and is this element such a container (or a real cell)?
bool Interpreter::isContainerElem(const Value& v) {
    // (…and a Proxy over an element — what `my @s := @a[1, 2]` binds — takes
    // a write the same way)
    return v.isCell() || cellOfProxy(&v) != nullptr ||
           (v.t == VT::Hash && v.hashKind == "Proxy" && v.hash() && v.hash()->count("STORE"));
}

// The storage slot an element subscript names, WITHOUT autovivifying anything:
// a plain `@a[i]` or `%h{k}` of a built-in Array or Hash, reached through a
// variable or a chain of such subscripts. Null when the element does not exist
// or the shape is anything else (a slice, an adverb, a user container, …).
Value* Interpreter::peekElemSlot(Index* ix) {
    if (!ix || ix->multiDim || !ix->index || !ix->adverb.empty() || !ix->base) return nullptr;
    Value* bp = nullptr;
    if (ix->base->kind == NK::VarExpr) {
        try { bp = lvalue(ix->base.get(), /*asInvocant=*/true); } catch (RakuError&) { bp = nullptr; }
    }
    else if (ix->base->kind == NK::Index) bp = peekElemSlot(static_cast<Index*>(ix->base.get()));
    if (!bp) return nullptr;
    if (bp->t == VT::Hash && bp->hashKind == "Proxy") {
        auto c = cellOfProxy(bp);
        if (!c) return nullptr;
        bp = c.get();
    }
    Value idx = eval(ix->index.get());
    if (idx.t == VT::Array || idx.t == VT::Range || idx.t == VT::Whatever || idx.t == VT::Code) return nullptr;
    if (!ix->isHash) {
        if (bp->t != VT::Array || !bp->arr() || bp->ext() || idx.t != VT::Int) return nullptr;
        long long k = idx.toInt();
        if (k < 0 || k >= (long long)bp->arr()->size()) return nullptr;
        return &(*bp->arr())[(size_t)k];
    }
    if (bp->t != VT::Hash || !bp->hash() || !bp->hashKind.empty()) return nullptr;
    auto it = bp->hash()->find(hashSubKey(idx, bp));
    return it == bp->hash()->end() ? nullptr : &it->second;
}

Value Interpreter::makeEnvSlotProxy(std::shared_ptr<Env> owner, const std::string& src) {
    escapeName(owner.get(), src);   // PARALLEL-SCALING-PLAN P2: read and written by name from anywhere
    Value proxy = Value::makeHash(); proxy.hashKind = proxyKind();
    slotProxyPair(proxy,
        [owner, src](Interpreter& I, ValueList&) -> Value {
            Value* op = owner->local(src);
            if (!op) return Value::any();
            // a bound-to-bound chain: deref one more Proxy level
            if (op->t == VT::Hash && op->hashKind == "Proxy" && op->hash() && op->hash()->count("FETCH"))
                return I.deproxy(*op);
            // the copy under the slot's stripe (torn-copy contract): a Proxy
            // travels, and the frame's own thread may be storing meanwhile
            ParStripe rs(I, op);
            return *I.raceR(op);
        },
        [owner, src](Interpreter& I, ValueList& sa) -> Value {
            Value nv = sa.empty() ? Value::any() : sa[0];
            Value* op = owner->local(src);
            if (op && op->t == VT::Hash && op->hashKind == "Proxy" && op->hash() && op->hash()->count("STORE"))
                return I.proxyStore(*op, nv);
            if (op) { ParStripe ws(I, op); I.raceW(op) = nv; }   // as FETCH
            else owner->define(src, nv);
            return nv;
        });
    return proxy;
}

// The replacement is spliced by CHARACTER, and a Str mixin (`"asd" but R`)
// stays one: Rakudo writes the new text into the same kind of value, so
// `$t.substr-rw(1, 1) = "c"` leaves a Str+{R} holding "acd". A fresh object,
// though — another holder of the old value keeps the old text.
Value Interpreter::spliceStr(const Value& s, long long from, long long len, const Value& repl) {
    const bool mixin = s.t == VT::Object && s.obj() && s.obj()->hasBoxed && s.obj()->boxed().t == VT::Str;
    Value text = mixin ? s.obj()->boxed() : s;
    long long n = methodCall(text, "chars", ValueList{}).toInt();
    long long f = std::min(from, n), e = len < 0 ? n : std::min(n, from + len);
    std::string out = methodCall(text, "substr", ValueList{Value::integer(0), Value::integer(f)}).toStr()
                    + repl.toStr()
                    + methodCall(text, "substr", ValueList{Value::integer(e)}).toStr();
    if (!mixin) return Value::str(out);
    auto od = makePayload<ObjectData>();
    od->cls = s.obj()->cls;
    od->attrs = s.obj()->attrs;
    od->boxed() = Value::str(out);
    od->hasBoxed = true;
    Value nv = s;
    nv.setObj(od);
    return nv;
}

bool pureSubscriptBase(const Expr* b);   // InterpreterOperators.cpp
// Where a `substr-rw` of a string of `nch` characters starts and how many it
// takes: the positions as written, a Range naming both ends, a Callable called
// with the length (`*-3`), the width a Callable (called with what is left), `*`
// or Inf. Refuses what lies outside, as Rakudo does.
void Interpreter::substrRwSpan(const std::vector<ExprPtr>& args, size_t at, long long nch, long long& from, long long& len) {
    Value fv = args.size() > at ? eval(args[at].get()) : Value::integer(0);
    len = -1;
    if (fv.t == VT::Range) {
        from = fv.rFrom() + (fv.rExFrom() ? 1 : 0);
        const long long to = fv.rTo() - (fv.rExTo() ? 1 : 0);
        len = to >= nch ? std::max(nch - from, 0LL) : to - from + 1;
    }
    else if (fv.t == VT::Code) from = callCallable(fv, ValueList{Value::integer(nch)}).toInt();
    else from = fv.toInt();
    if (args.size() > at + 1) {
        Value lv = eval(args[at + 1].get());
        if (lv.t == VT::Whatever || (lv.t == VT::Num && std::isinf(lv.n))) len = nch - from;
        else if (lv.t == VT::Code) len = callCallable(lv, ValueList{Value::integer(nch - from)}).toInt();
        else len = lv.toInt();
    }
    else if (fv.t != VT::Range) len = nch - from;
    if (from < 0) negIndexThrow(from); // Rakudo: X::OutOfRange, no from-the-end wrap
    if (from > nch || len < 0) {       // …nor past the end, nor a length below none
        const char* what = from > nch ? "Start" : "Number of characters";
        const std::string in = from > nch ? "0.." + std::to_string(nch) : std::string("0..^Inf");
        throwTypedV("X::OutOfRange",
            {{"what", Value::str(std::string(what) + " argument to substr-rw")},
             {"got", Value::integer(from > nch ? from : len)}, {"range", Value::str(in)}},
            std::string(what) + " argument to substr-rw out of range. Is: " +
                std::to_string(from > nch ? from : len) + ", should be in " + in);
    }
    if (len > nch - from) len = nch - from;
}

[[noreturn]] void noSubstrRw() {
    throw RakuError{Value::typeObj("X::AdHoc"), "'substr-rw' requires a writeable container"};
}

// `$s.substr-rw(from, len)` / `substr-rw($s, from, len)` as the Proxy it answers,
// over the variable, attribute or element it names; false for any other call.
// The Proxy reads the place as it is now, and each store splices the text it was
// MADE from, as in Rakudo: after `my $p := $s.substr-rw(1, 2)`, `$p = "-"` puts
// back what else $s held then, whatever was assigned to $s, or through $p or a
// sibling proxy, in between.
bool Interpreter::substrRwProxyOf(Expr* e, Value& out) {
    if (!e) return false;
    Expr* invE = nullptr; const std::vector<ExprPtr>* srArgs = nullptr; size_t argOfs = 0;
    if (e->kind == NK::MethodCall && opEq(static_cast<MethodCall*>(e)->method, "substr-rw")) {
        auto* mc = static_cast<MethodCall*>(e);
        if (mc->meta || mc->hyper || mc->methodExpr) return false;
        invE = mc->inv.get(); srArgs = &mc->args;
    }
    else if (e->kind == NK::Call && opEq(static_cast<Call*>(e)->name, "substr-rw") &&
             !static_cast<Call*>(e)->args.empty()) {
        auto* c = static_cast<Call*>(e);
        invE = c->args[0].get(); srArgs = &c->args; argOfs = 1;
    }
    if (!invE || srArgs->size() > argOfs + 2) return false;
    std::function<Value*(Interpreter&)> place;
    const std::shared_ptr<Env> scope = tctx().cur;
    if (invE->kind == NK::Index) {   // an element: its container and its key, as they are now
        auto* ix = static_cast<Index*>(invE);
        if (!ix->base || !ix->index || ix->multiDim || ix->semicolonSub || ix->zen || !ix->adverb.empty()) return false;
        if (!pureSubscriptBase(ix->index.get()) || !peekElemSlot(ix)) return false;   // (the subscript runs twice)
        Value* base = lvalue(ix->base.get(), /*asInvocant=*/true);
        if (!base || !(ix->isHash ? base->t == VT::Hash && base->hash() && base->hashKind.empty() : base->t == VT::Array && base->arr() && !base->isList)) return false;
        place = [home = *base, key = subscriptKey(ix->index.get()), isHash = ix->isHash](Interpreter&) mutable -> Value* {
            return &rtIndexRef(home, key, isHash);
        };
    }
    else if (invE->kind == NK::VarExpr && static_cast<VarExpr*>(invE)->name.size() > 2 && static_cast<VarExpr*>(invE)->name[0] == '$' &&
             std::strchr("!.", static_cast<VarExpr*>(invE)->name[1])) {   // an attribute, of the `self` here
        escapeRefs(invE, scope.get());
        place = [scope, invE](Interpreter& I) -> Value* {
            struct In { ExecContext& t; std::shared_ptr<Env> was; ~In() { t.cur = was; } } in{I.tctx(), I.tctx().cur};
            in.t.cur = scope;
            return I.lvalue(invE);
        };
    }
    else {   // a `$` variable, or a sigilless one (`\SELF`, `\x`)
        std::string vname;
        if (invE->kind == NK::VarExpr) vname = static_cast<VarExpr*>(invE)->name;
        else if (invE->kind == NK::NameTerm) vname = static_cast<NameTerm*>(invE)->name;
        if (vname.empty() || (invE->kind == NK::VarExpr && vname[0] != '$')) return false;
        std::shared_ptr<Env> owner;
        for (auto en = scope; en; en = en->parent) if (en->local(vname)) { owner = en; break; }
        if (!owner) return false;
        escapeName(owner.get(), vname);   // PARALLEL-SCALING-PLAN P2, as makeEnvSlotProxy
        place = [owner, vname](Interpreter&) { return owner->local(vname); };
    }
    auto read = [place](Interpreter& I) mutable -> Value {
        Value* p = place(I);
        if (!p) return Value::str("");
        Value v;
        { ParStripe rs(I, p); v = *I.raceR(p); }   // torn-copy contract, as makeEnvSlotProxy
        return I.deproxy(v);
    };
    if (const Value* p = place(*this); p && (p->readonly || p->immutableBind)) noSubstrRw();   // (a readonly parameter, a constant)
    Value text = read(*this);
    // (a number's variable comes to hold its text: `my $n = 123; $n.substr-rw(0, 1)`)
    if (text.isAllomorph() || (text.isNumeric() && text.t != VT::Bool)) {
        text = Value::str(text.toStr());
        if (Value* p = place(*this); p && !p->readonly) storeThrough(*p, text);
    }
    const bool mixin = text.t == VT::Object && text.obj() && text.obj()->hasBoxed && text.obj()->boxed().t == VT::Str;
    if (!mixin && (text.t != VT::Str || !text.hashKind.empty())) return false;
    const Value plain = mixin ? text.obj()->boxed() : text;
    long long from = 0, len = 0;
    substrRwSpan(*srArgs, argOfs, methodCall(plain, "chars", {}).toInt(), from, len);
    out = Value::makeHash(); out.hashKind = proxyKind();
    Value fetch; fetch.t = VT::Code; fetch.setCode(makePayload<Callable>());
    fetch.code()->ciM().builtin = [read, from, len](Interpreter& I, ValueList&) mutable -> Value {
        Value s = read(I);
        if (s.t == VT::Object && s.obj() && s.obj()->hasBoxed) s = s.obj()->boxed();
        const long long nch = I.methodCall(s, "chars", {}).toInt();
        return from > nch ? Value::str("") : I.methodCall(s, "substr", ValueList{Value::integer(from), Value::integer(len)});
    };
    Value store; store.t = VT::Code; store.setCode(makePayload<Callable>());
    store.code()->ciM().builtin = [place, text, from, len](Interpreter& I, ValueList& sa) mutable -> Value {
        Value nv = sa.empty() ? Value::str("") : sa.back();
        Value spliced = I.spliceStr(text, from, len, nv);
        if (Value* p = place(I)) I.storeThrough(*p, spliced);
        return nv;
    };
    (*out.hash())["FETCH"] = fetch;
    (*out.hash())["STORE"] = store;
    return true;
}

// `f($s.substr-rw(2, 2))`: an `is rw` parameter is the Proxy the call answers
// (made again here, so only from positions that may run twice)
bool Interpreter::bindSubstrRwArg(const Param& p, Expr* ae, std::shared_ptr<Env>& env) {
    const bool meth = ae->kind == NK::MethodCall;
    if (!opEq(meth ? static_cast<MethodCall*>(ae)->method : static_cast<Call*>(ae)->name, "substr-rw")) return false;
    for (auto& x : meth ? static_cast<MethodCall*>(ae)->args : static_cast<Call*>(ae)->args)
        if (!pureSubscriptBase(x.get())) return false;
    Value made;
    return substrRwProxyOf(ae, made) && bindParamToProxy(p, made, env);
}

// The array-slot proxy is COMPACT: the target lives in the proxy itself (the two
// hidden keys below) and FETCH/STORE are one SHARED pair of builtins that read it
// back out of the proxy they are handed. A per-proxy closure pair cost two
// make_shared<Callable> plus two std::function allocations on top of the hash —
// about seven allocations for what is a pointer and an index — and BinaryHeap's
// sift-down builds roughly thirty of them per call, 38k calls for one
// `Graph.diameter`. deproxy/proxyStore read the keys directly and never call at
// all; the entries stay present, and callable, for the generic FETCH/STORE sites.
//
// Four entries, no more: a ValueHash keeps up to four in its first chunk with no
// index, and a fifth grew the chunk list and built the index on every bind (six
// entries cost five allocations and a rehash per `my \l = @a[i]`). So kSlotArr
// is an Array Value sharing the storage, which keeps the array an edge the cycle
// collector sees, with the index and the length at bind time packed into its
// otherwise unused `i` word (see slotPack).
static const ProxyKey& kSlotArr() { static const ProxyKey k("\x01arr"); return k; }
// An array slot alias names a POSITION, where Rakudo's names the element's own
// Scalar. The two agree while the array only grows at the end (`my $x := @a[1];
// @a.push(9); $x = 5` still writes element 1) — but once the array SHRINKS, the
// position no longer means the element that was bound. Rakudo's alias keeps the
// value its container held; ours does too, from here: the length at bind time
// rides in kSlotArr and kSlotLast is the value last read through the alias.
// Hash::Ordered's DELETE-KEY names an element, splices it away and returns the
// name, which otherwise answered the NEXT element's value.
static const ProxyKey& kSlotLast() { static const ProxyKey k("\x01lst"); return k; }
// …and an element of a TYPED (or `is default`) container carries the guard a
// store through it answers to (elemAliasGuard). An array slot's rides in
// kSlotArr's element default, which that Array has no other use for, so the
// proxy keeps its four entries; a hash slot's, a closure pair, has a key.
static const ProxyKey& kSlotGuard() { static const ProxyKey k("\x01" "grd"); return k; }
static const Value* slotProxyRef(const Value& proxy);
const Value* Interpreter::proxyElemGuard(const Value& proxy) const {
    if (proxy.t != VT::Hash || proxy.hashKind != proxyKind() || !proxy.hash()) return nullptr;
    if (const Value* r = slotProxyRef(proxy)) return r->elemDefault().get();
    const Value* g = proxy.hash()->findPre(kSlotGuard().s, kSlotGuard().h);
    return g && g->t == VT::Array ? g : nullptr;
}

// kSlotArr's `i`: the index in the low 32 bits, the length at bind time in the
// high 32. An array of 2**32 elements is 320 GB of Values, so neither overflows;
// a length that somehow did is clamped, which only makes the alias read as
// detached a little early.
static long long slotPack(size_t idx, size_t size) {
    const uint64_t sz = size > 0xFFFFFFFFull ? 0xFFFFFFFFull : (uint64_t)size;
    return (long long)((sz << 32) | (uint64_t)(uint32_t)idx);
}
static size_t slotIdx(const Value& ref) { return (size_t)(uint32_t)(uint64_t)ref.i; }
static size_t slotSize(const Value& ref) { return (size_t)((uint64_t)ref.i >> 32); }
// what an element of a native array of type `t` holds before anything is stored
static Value nativeFill(const std::string& t) {
    return t == "str" ? Value::str("") : t.compare(0, 3, "num") == 0 ? Value::number(0) : Value::integer(0);
}

// The `$` variables a `for` modifier's one-item list can END on:
// `.++ for do given 1 { when True { $a } }` iterates $a's container, not a copy
// of its value (S04-statements/when.t). The walk follows a `do`/block's last
// statement into a given, whose `when`/`default` blocks are each the given's
// value when they match. Every tail must be a plain variable; any other tail (a
// literal, a call) means the value may not be a container, and the answer is no.
static bool forTailVarsStmt(const Stmt* s, std::vector<const void*>& out);
bool forTailVarsExpr(const Expr* e, std::vector<const void*>& out) {
    if (!e || out.size() > 8) return false;
    switch (e->kind) {
        case NK::VarExpr: {
            auto* v = static_cast<const VarExpr*>(e);
            if (v->declare || v->viaPseudoPkg || v->name.size() < 2 || v->name[0] != '$' ||
                std::strchr("*?!.^:=~", v->name[1]))
                return false;
            out.push_back(e);
            return true;
        }
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(e);
            return u->op == "do" && forTailVarsExpr(u->operand.get(), out);
        }
        case NK::BlockExpr: {
            auto* be = static_cast<const BlockExpr*>(e);
            if (be->isSub || be->body.empty()) return false;
            return forTailVarsStmt(be->body.back().get(), out);
        }
        default: return false;
    }
}
static bool forTailVarsBlock(const Block* b, std::vector<const void*>& out) {
    return b && !b->stmts.empty() && forTailVarsStmt(b->stmts.back().get(), out);
}
static bool forTailVarsStmt(const Stmt* s, std::vector<const void*>& out) {
    if (!s) return false;
    switch (s->kind) {
        case NK::ExprStmt: return forTailVarsExpr(static_cast<const ExprStmt*>(s)->e.get(), out);
        case NK::WhenStmt: return forTailVarsBlock(static_cast<const WhenStmt*>(s)->body.get(), out);
        case NK::GivenStmt: {
            auto* g = static_cast<const GivenStmt*>(s);
            if (g->modifier || !g->body || g->body->stmts.empty() || g->hasElse) return false;
            // a when/default that matches leaves the given with ITS value, so
            // every one of them is a tail — and so is the body's last statement
            for (auto& st : g->body->stmts)
                if (st->kind == NK::WhenStmt && !forTailVarsStmt(st.get(), out)) return false;
            const Stmt* last = g->body->stmts.back().get();
            return last->kind == NK::WhenStmt || forTailVarsStmt(last, out);
        }
        default: return false;
    }
}

// The container a Pair's value lives in, as a Proxy. `pairVal` is shared by
// every copy of the pair, so a write through this reaches the pair wherever it
// is held — which is what `$p.value = v` and `my $v := $p.value` both mean.
Value Interpreter::makePairCellProxy(PRef<Value> cell) {
    Value proxy = Value::makeHash(); proxy.hashKind = proxyKind();
    Value fetch; fetch.t = VT::Code; fetch.setCode(makePayload<Callable>());
    fetch.code()->ciM().builtin = [cell](Interpreter&, ValueList&) -> Value { return *cell; };
    Value store; store.t = VT::Code; store.setCode(makePayload<Callable>());
    static const std::vector<Param> kTwoPair(2);
    store.code()->ciM().params = &kTwoPair;                  // proxyStore's `sub ($, $v)` shape
    store.code()->ciM().builtin = [cell](Interpreter&, ValueList& sa) -> Value {
        if (sa.size() >= 2) *cell = sa[1];
        return *cell;
    };
    (*proxy.hash())["FETCH"] = fetch;
    (*proxy.hash())["STORE"] = store;
    return proxy;
}

// A package global as the package's Stash holds it. An `our` variable's slot
// is its package's one cell (ourCell), and a cell HOLDER copied into a hash
// is inert: `Circle::{'$pi'}` read (Any) where `$Circle::pi` read 3.14
// (#202). The Stash holds the container instead, as Rakudo's does — a read
// sees the variable now, and `Circle::{'$pi'} = 3` assigns to it.
Value Interpreter::stashEntryOf(const Value& slot) {
    return slot.isCell() ? makeSharedCellProxy(slot.cellS()) : slot;
}

// `Foo::<$x>:delete` takes the symbol out of the package, not just out of this
// copy of its table: `.WHO` builds the table from the long names, `$Foo::x`
// among them, and would have put it straight back. (The package's own code
// keeps its lexical `$x`, as in Rakudo.)
void Interpreter::stashDeleteSymbol(const std::string& pkg, const std::string& key) {
    if (!global_ || pkg.empty() || key.empty()) return;
    const std::string gn = std::strchr("$@%&", key[0]) ? key.substr(0, 1) + pkg + "::" + key.substr(1)
                                                       : pkg + "::" + key;
    if (!global_->localRaw(gn)) return;
    noteSymbolMutation("stash delete");
    global_->undefine(gn);
}

Value Interpreter::makeArraySlotProxy(PRef<ValueList> arr, size_t idx, const std::string& nativeT, const Value* guard) {
    // Built once. STORE carries a two-parameter signature so codeArity sends it
    // the proxy alongside the value (proxyStore's `sub ($, $v)` spelling); a
    // builtin never binds its params, so they cost nothing else.
    static const Value kFetch = [] {
        Value f; f.t = VT::Code; f.setCode(makePayload<Callable>());
        f.code()->ciM().builtin = [](Interpreter& I, ValueList& a) -> Value {
            if (a.empty() || !a[0].hash()) return Value::any();
            return I.slotProxyRead(a[0]);
        };
        return f;
    }();
    static const Value kStore = [] {
        Value st; st.t = VT::Code; st.setCode(makePayload<Callable>());
        static const std::vector<Param> kTwo(2);
        st.code()->ciM().params = &kTwo;
        st.code()->ciM().builtin = [](Interpreter& I, ValueList& a) -> Value {
            if (a.size() < 2 || !a[0].hash()) return a.empty() ? Value::any() : a.back();
            return I.slotProxyWrite(a[0], a[1]);
        };
        return st;
    }();
    Value proxy = Value::makeHash(); proxy.hashKind = proxyKind();
    ValueHash& h = *proxy.hash();
    const size_t n = arr->size();
    Value last = idx < n ? (*arr)[idx] : Value::any();
    Value av; av.t = VT::Array; av.setArr(std::move(arr));   // shares the storage
    av.i = slotPack(idx, n);
    if (!nativeT.empty()) av.ofTypeM() = nativeT;   // a native array's element: see slotProxyWriteRef
    else if (guard && guard->t == VT::Array) av.elemDefaultM() = std::make_shared<Value>(*guard);   // (kSlotGuard)
    h.addFresh(kSlotArr().s, kSlotArr().h, std::move(av));
    h.addFresh(kSlotLast().s, kSlotLast().h, std::move(last));
    h.addFresh(proxyKeyFetch().s, proxyKeyFetch().h, kFetch);
    h.addFresh(proxyKeyStore().s, proxyKeyStore().h, kStore);
    return proxy;
}

// FETCH and STORE of every shared-cell proxy (makeSharedCellProxy), built
// once: they find the cell through the proxy, which deproxy hands FETCH and
// proxyStore hands a two-parameter STORE, where a pair per proxy cost two
// 720-byte Callables for each `@a[$i] := $x` (DISPATCH-PERF-PLAN Ph6).
const Value& cellProxyFetch() {
    static const Value k = [] {
        Value f; f.t = VT::Code; f.setCode(makePayload<Callable>());
        f.code()->ciM().builtin = [](Interpreter&, ValueList& a) -> Value {
            PRef<Value> c = a.empty() ? nullptr : cellOfProxy(&a[0]);
            return c ? *c : Value::any();
        };
        return f;
    }();
    return k;
}
const Value& cellProxyStore() {
    static const Value k = [] {
        Value st; st.t = VT::Code; st.setCode(makePayload<Callable>());
        static const std::vector<Param> kTwo(2);
        st.code()->ciM().params = &kTwo;
        st.code()->ciM().builtin = [](Interpreter& I, ValueList& a) -> Value {
            PRef<Value> c = a.size() < 2 ? nullptr : cellOfProxy(&a[0]);
            if (!c) return a.empty() ? Value::any() : a.back();
            // the container bound is the one written: a readonly parameter's
            // stays readonly through `@a[0] := $v` and `%h<k> := $v` (Rakudo)
            if (c->readonly) throwNotWritable(*c);
            if (keptTagged(a[0])) *c = I.keptTypedStore(a[0], a[1]);
            else if (a[1].t == VT::Nil) *c = Value::any();   // (as proxyStore's)
            else *c = a[1];
            return *c;
        };
        return st;
    }();
    return k;
}

// The compact slot's kSlotArr entry, or null when this proxy is not one.
static const Value* slotProxyRef(const Value& proxy) {
    if (!proxy.hash()) return nullptr;
    const Value* r = proxy.hash()->findPre(kSlotArr().s, kSlotArr().h);
    return r && r->arr() ? r : nullptr;
}

// The compact slot's target, or null when this proxy is not one.
ValueList* Interpreter::slotProxyTarget(const Value& proxy, size_t& idxOut) {
    const Value* r = slotProxyRef(proxy);
    if (!r) return nullptr;
    idxOut = slotIdx(*r);
    return r->arr();
}

// The value the alias keeps: kSlotLast, written on every read and write through
// it. True once the array has SHRUNK since the alias was made — the position it
// holds no longer names the element it was bound to (see kSlotLast) — and
// reads and writes then stay with that value.
static bool slotProxyDetached(const Value& ref, const ValueList* arr) {
    return arr->size() < slotSize(ref);
}

static Value slotProxyReadRef(Interpreter& I, const Value& proxy, const Value& ref) {
    ValueList* arr = ref.arr();
    const size_t idx = slotIdx(ref);
    Interpreter::ParStripe ps(I, arr);
    Value* last = proxy.hash()->findPre(kSlotLast().s, kSlotLast().h);
    if (slotProxyDetached(ref, arr)) return last ? *last : Value::any();
    Value v = idx < arr->size() ? (*arr)[idx] : ref.ofType().empty() ? Value::any() : nativeFill(ref.ofType());
    if (last) *last = v;   // what the alias keeps if the array shrinks later
    return v;
}
bool engineProxyRead(Interpreter& I, const Value& proxy, Value& out) {
    if (const Value* r = slotProxyRef(proxy)) { out = slotProxyReadRef(I, proxy, *r); return true; }
    if (PRef<Value> c = cellOfProxy(&proxy)) { out = *c; return true; }
    return false;
}
Value Interpreter::slotProxyRead(const Value& proxy) {
    const Value* ref = slotProxyRef(proxy);
    return ref ? slotProxyReadRef(*this, proxy, *ref) : Value::any();
}

// A NATIVE array's element (`my $x := @n[1]`) stores as one through the
// element's own container does (nativeElemStore's 'o'): `$x = 1.5` dies, `$x
// = 300` into an int8 keeps 44 and answers it, as Rakudo's IntPosRef does.
// The bind did not grow the array; a store past its end does, with zeroes.
static Value slotProxyWriteRef(Interpreter& I, const Value& proxy, const Value& ref, const Value& in) {
    ValueList* arr = ref.arr();
    const size_t idx = slotIdx(ref);
    Value nv = in;
    if (!ref.ofType().empty()) I.nativeElemStore(ref.ofType(), nv, 'o', (long long)idx);
    else if (const Value* g = ref.elemDefault().get()) nv = I.elemAliasStore(*g, std::move(nv));   // (kSlotGuard)
    else if (nv.t == VT::Nil) nv = Value::any();   // (an untyped element's Nil resets it to Any, as a store does)
    Interpreter::ParStripe ps(I, arr);
    if (Value* last = proxy.hash()->findPre(kSlotLast().s, kSlotLast().h)) *last = nv;
    if (slotProxyDetached(ref, arr)) return nv;  // written to the detached element
    if (idx >= ((size_t)1 << 20)) growToIndexCheck((long long)idx);   // (an index past the machine's memory)
    while (arr->size() <= idx) arr->push_back(ref.ofType().empty() ? Value::any() : nativeFill(ref.ofType()));
    (*arr)[idx] = nv;
    return nv;
}
Value Interpreter::slotProxyWrite(const Value& proxy, const Value& nv) {
    const Value* ref = slotProxyRef(proxy);
    return ref ? slotProxyWriteRef(*this, proxy, *ref, nv) : nv;
}

Value Interpreter::makeHashSlotProxy(PRef<ValueMap> h, const std::string& key, const Value* guard) {
    Value proxy = Value::makeHash(); proxy.hashKind = proxyKind();
    Value g = guard && guard->t == VT::Array ? *guard : Value::any();   // (as the array slot's kSlotGuard)
    slotProxyPair(proxy,
        [h, key](Interpreter& I, ValueList&) -> Value {
            ParStripe ps(I, h.get());
            auto it = h->find(key);
            return it != h->end() ? it->second : Value::any();
        },
        [h, key, g](Interpreter& I, ValueList& sa) -> Value {
            Value nv = sa.empty() ? Value::any() : sa[0];
            if (g.t == VT::Array) nv = I.elemAliasStore(g, std::move(nv));
            else if (nv.t == VT::Nil) nv = Value::any();   // (as the array slot's)
            ParStripe ps(I, h.get());
            (*h)[key] = nv;
            return nv;
        });
    if (g.t == VT::Array) (*proxy.hash())[kSlotGuard().s] = g;
    return proxy;
}

// a fresh cell, as the shared-cell proxy holds one: read and written without a
// FETCH or STORE call
Value Interpreter::makeCellProxy(const Value& init) {
    return makeSharedCellProxy(makePayload<Value>(init));
}

// A hoisted INIT runs before the mainline, which means outside every routine
// and every loop — so control flow leaving it has nothing to leave. `sub {
// INIT return }` is the spec'd X::ControlFlow::Return (roast
// S04-statements/return.t), NOT a cooperative return that the mainline would
// honour: that flag silently ended the program, and the rest of return.t's
// own tests stopped emitting at exactly that line.
void Interpreter::runHoistedInit(Block* b) {
    auto escaped = [this]() -> void {
        tctx().returning = false; tctx().loopCtl = 0;
        throw RakuError{Value::typeObj("X::ControlFlow::Return"),
                        "Attempt to return outside of any Routine"};
    };
    try {
        if (b->stmtForm) execBlock(b, tctx().cur); // `INIT my $x = …` declares in the enclosing scope
        else { auto sc = makeSlabShared<Env>(); sc->parent = tctx().cur; initValues_[b] = execBlock(b, sc, /*sink=*/false); }
    }
    catch (ReturnEx&) { escaped(); }
    if (tctx().returning) escaped();
    tctx().loopCtl = 0; // a `next`/`last` here belongs to no loop; don't let it steer the mainline
}

Value Interpreter::gatherTake(const ValueList& items, const Value& ret) {
    if (tctx().gatherStack.empty())
        // outside a gather there is nowhere for the value to go, and silently
        // handing it back would make take look like a no-op instead of an
        // error. Roast asserts the exception's parts: illegal => "take",
        // enclosing => "gather" (S04-statements/gather.t, issue 3416).
        throwTypedV("X::ControlFlow",
                    {{"illegal", Value::str("take")}, {"enclosing", Value::str("gather")}},
                    "take without gather");
    auto& coll = *tctx().gatherStack.back();
    // "at least one element first" is a statement about what was ALREADY
    // collected, so it has to be read before this take pushes: testing coll
    // after the push made it true on the very first take, and a gather whose
    // first take lands after the budget — spent on setup BEFORE it, not on
    // takes — was declared lazy without having probed anything. Digest::SHA3's
    // outer gather is that shape: its list expression builds (and probes) the
    // endless inner gather, so its own first take is already past the budget.
    // Being declared lazy means being re-run on demand, and re-running a block
    // whose list expression is `samewith …` fails outright: by then the
    // dispatcher whose scope it needs is gone.
    const bool hadSome = !coll.empty();
    // A SLIP splices — that is the whole point of the operator, and `take` is no
    // exception: `take (($from..$to).Slip)` contributes the numbers, not one
    // Slip object. Kept whole, it reached a typed `my Int @` as a Slip and
    // failed the element type check (Text::CSV's column ranges).
    for (auto& x : items) {
        if (x.t == VT::Array && x.arr() && x.s == "Slip" && !x.itemized)
            for (auto& e : *x.arr()) coll.push_back(e);
        else coll.push_back(x);
    }
    // a gather running as a coroutine hands control back to its consumer here
    if (tctx().curGather && tctx().gatherStack.size() == 1) { gatherTakeYield(coll); return ret; }
    // a lazy gather stops the block once it has produced enough elements
    size_t lim = tctx().gatherLimits.empty() ? 0 : tctx().gatherLimits.back();
    if (lim && coll.size() >= lim) throw StopGatherEx{};
    // …and stops when the probe's TIME budget is spent, so a generator
    // whose takes get steadily more expensive cannot make declaring it
    // slow. A prefix of none is not a probe.
    long long dl = tctx().gatherDeadlines.empty() ? 0 : tctx().gatherDeadlines.back();
    if (dl && hadSome && nowMicros() > dl) throw StopGatherEx{};
    return ret;
}

// `take-rw EXPR` — take the STORAGE behind EXPR, not a copy of its value: what
// lands in the gather stream is a slot Proxy, so mutating the sequence's
// elements later writes through to the place they came from (issue #39):
//     sub f(@list) { gather for @list { take-rw $_ } }
//     for f(@a) { $_++ };   # @a's own elements step
// Which storage that is:
//   · a variable the topic of a running rw for-loop aliases → the ELEMENT slot
//     (the loop's own aliasing is copy-in/copy-out and ends with the iteration,
//     so binding the loop var's Env slot would go dead — tctx().topicAliases
//     carries the live (array, index) instead);
//   · any other visible variable → its Env slot, exactly as `:=` binds it;
//   · an array/hash subscript → that element/entry's slot;
//   · anything else (an expression, a fresh `my $ = …`, a runtime-negative
//     index) → a fresh anonymous cell: still writable through the sequence,
//     just not aliased to anything — the permissive end of Rakudo's behaviour,
//     where a non-container take-rw hands back something read-only.
// Resolve take-rw's argument to a Proxy over the storage it names, or a plain
// (non-Proxy) Any when it names no storage this can reach.
Value Interpreter::takeRwSlotProxy(Expr* arg) {
    Value proxy;
    if (arg->kind == NK::VarExpr && !static_cast<VarExpr*>(arg)->declare) {
        const std::string& name = static_cast<VarExpr*>(arg)->name;
        std::shared_ptr<Env> owner;
        for (std::shared_ptr<Env> en = tctx().cur; en; en = en->parent)
            if (en->local(name)) { owner = en; break; }
        if (owner) {
            for (auto it = tctx().topicAliases.rbegin(); it != tctx().topicAliases.rend(); ++it)
                if (it->scope == owner.get() && *it->var == name)
                    return makeArraySlotProxy(it->arr ? it->arr : it->packedSrc->arrS(), it->idx);
            return makeEnvSlotProxy(owner, name);
        }
    }
    else if (arg->kind == NK::Index) {
        auto* ix = static_cast<Index*>(arg);
        if (ix->index && !ix->multiDim) {
            // resolve the base as an RVALUE: a Value copy shares its underlying
            // storage, so the slot proxy still aliases the real container — and
            // a missing base (`@spot[10][…]` probing a border neighbor) does
            // not autovivify a phantom row the way an lvalue descent would
            Value baseV = eval(ix->base.get());
            // the base may itself be a bound slot: reach the container it holds
            if (baseV.t == VT::Hash && baseV.hashKind == "Proxy" && baseV.hash())
                baseV = deproxy(baseV);
            if (baseV.t == VT::Array && baseV.arr() && !ix->isHash) {
                long long i = eval(ix->index.get()).toInt();
                if (i >= 0) return makeArraySlotProxy(baseV.arrS(), (size_t)i);
            }
            else if (baseV.t == VT::Hash && baseV.hash() && ix->isHash &&
                     (baseV.hashKind.empty() || baseV.hashKind == "Hash")) {
                return makeHashSlotProxy(baseV.hashS(), eval(ix->index.get()).toStr());
            }
        }
    }
    return proxy;
}

Value Interpreter::evalTakeRw(Call* c) {
    Expr* arg = c->args[0].get();
    auto isProxy = [](const Value& p) { return p.t == VT::Hash && p.hashKind == "Proxy"; };
    Value proxy = takeRwSlotProxy(arg);
    // `take-rw A // B` — the roast neighbor idiom. Rakudo's `//` hands take-rw
    // the lhs CONTAINER when its value is defined, so the aliasing survives
    // the default-or; mirror that by consulting A's slot first and falling to
    // B (usually a bare `next`) only when A holds nothing.
    if (!isProxy(proxy) && arg->kind == NK::Binary && static_cast<Binary*>(arg)->op == "//") {
        auto* b = static_cast<Binary*>(arg);
        Value lp = takeRwSlotProxy(b->lhs.get());
        if (isProxy(lp)) {
            if (isDefined(deproxy(lp))) proxy = lp;
            else arg = b->rhs.get(); // undefined: B is what gets taken (or fires control)
        }
    }
    if (!isProxy(proxy)) {
        Value v = eval(arg);
        // the argument's evaluation may have fired cooperative control flow
        // (that bare `next`): the loop runner acts on the flag only after this
        // statement, so pushing now would take a value the block asked to skip
        if (tctx().loopCtl || tctx().returning) return v;
        proxy = makeCellProxy(v);
    }
    ValueList one{proxy};
    return gatherTake(one, proxy);
}

// An object of a user class that does Iterable, or such a class itself.
bool Interpreter::isIterableObj(const Value& v) {
    const ClassInfo* c = nullptr;
    if (v.t == VT::Object && v.obj()) c = v.obj()->cls.get();
    else if (v.t == VT::Type && !classes_.empty())
        if (auto it = classes_.find(v.s); it != classes_.end()) c = it->second.get();
    for (; c; c = c->parent.get()) if (c->doesRole("Iterable")) return true;
    return false;
}

bool Interpreter::objListItems(const Value& v, ValueList& out) {
    if (v.t != VT::Object || !v.obj() || !v.obj()->cls) return false;
    std::string which;
    if (v.obj()->cls->findMethod("list")) which = "list";
    else if (v.obj()->cls->findMethod("iterator")) which = "iterator";
    else {
        for (ClassInfo* c = v.obj()->cls.get(); c && which != "list"; c = c->parent.get())
            for (auto& a : c->attrs)
                for (auto& hn : a.handles) {
                    if (hn == "list") { which = "list"; break; }
                    if (hn == "iterator" && which.empty()) which = "iterator";
                }
    }
    if (which.empty()) return false;
    Value r = methodCall(v, which, {});
    if (which == "iterator") {
        if (r.t == VT::Object && r.obj() && r.obj()->cls) {
            Value* po = r.obj()->cls->findMethod("pull-one");
            if (!po) return false;
            for (;;) {
                ValueList none;
                Value item = invokeMethod(*po, r, none);
                if (item.t == VT::Type && item.s == "IterationEnd") break;
                out.push_back(item);
            }
            return true;
        }
        if (r.t == VT::Hash && r.hashKind == "Iterator" && r.hash()) {
            auto items = r.hash()->find("items");
            if (items == r.hash()->end() || items->second.t != VT::Array || !items->second.arr())
                return false;
            long long pos = 0;
            auto p = r.hash()->find("pos");
            if (p != r.hash()->end()) pos = p->second.toInt();
            forceLazy(items->second);   // a gather behind it: produce it first
            for (size_t k = (size_t)std::max(0LL, pos); k < items->second.arr()->size(); k++)
                out.push_back((*items->second.arr())[k]);
            return true;
        }
    }
    if (r.t == VT::Array && r.arr()) { out = *r.arr(); return true; }
    if (r.t == VT::Hash && r.hash()) { Value ps = hashToPairs(r); out = *ps.arr(); return true; }
    return false;
}

// The container-model arms every `:=` and every `f() = v` pass before the
// assignment proper (ROAST-TRACKS-PLAN track A). OUT of evalAssign's frame on
// purpose: every assignment runs through there, and the Values and exception
// arguments these arms build would widen it for all of them.
[[gnu::noinline]] void Interpreter::assignContainerPrologue(Assign* a, bool isBind) {
    // A literal or an operator's result names no container, so there is
    // nothing to bind: `0 := 1` is X::Bind, where `0 = 1` is X::Assignment::RO.
    if (isBind) {
        switch (a->target->kind) {
            case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit:
            case NK::InterpStr: case NK::AllomorphLit: case NK::Binary: case NK::ChainExpr:
                throwTypedV("X::Bind", {}, "Cannot use bind operator with this left-hand side");
            default: break;
        }
    }
    // `f() = v` where `f` is a USER routine that is not `is rw`: the call RUNS,
    // and what it hands back is a value — a Proxy it returns is fetched on the
    // way out — so the assignment is then refused.
    if (a->target->kind == NK::Call && a->op.size() == 1 && a->op[0] == '=') {
        auto* c = static_cast<Call*>(a->target.get());
        Value* fp = c->name.empty() || c->callee ? nullptr : tctx().cur->find(callAmpName(c));
        if (fp && fp->t == VT::Code && fp->code() && !fp->code()->ci().builtin && !fp->code()->ci().retRw) {
            bool anyRw = false;
            for (auto& cand : fp->code()->cold().candidates)
                if (cand.t == VT::Code && cand.code() && cand.code()->ci().retRw) { anyRw = true; break; }
            if (!anyRw) {
                Value got = evalCall(c);
                if (got.t == VT::Hash && got.hashKind == "Proxy" && got.hash()) got = deproxy(got);
                throwTypedV("X::Assignment::RO", {{"typename", Value::str(got.typeName())}, {"value", got}},
                            "Cannot modify an immutable " + got.typeName() + " (" + got.gist() + ")");
            }
        }
    }
    // `$x := v` gives the NAME a new container. When $x shares a cell with
    // other names (`my $y := $x`), the cell stays theirs, holding what it held:
    // the name's storage slot is detached from it before any bind path runs, so
    // the bind lands in the name's own slot and not in the shared Value
    // (`my $x = 1; my $y := $x; $x := 3` leaves $y at 1).
    if (isBind && a->target->kind == NK::VarExpr && !static_cast<VarExpr*>(a->target.get())->declare) {
        const std::string& tname = static_cast<VarExpr*>(a->target.get())->name;
        Env* owner = nullptr;
        Value* traw = tctx().cur->findRaw(tname, &owner);
        // (`$_` of a scope further out is not this bind's name: the block gets
        // a `$_` of its own to rebind, and `given $w { { $_ := 5 }; $_ = 2 }`
        // still stores into $w)
        if (traw && owner != tctx().cur.get() && tname == "$_") traw = nullptr;
        if (traw && traw->isCell()) {
            Value fresh = *traw->deref();
            fresh.readonly = fresh.immutableBind = false;
            *traw = std::move(fresh);
        }
        // …and a name bound to a bare VALUE (`my $r := $v +& $m`) is rebound
        // just the same: the immutability was the value's, not the name's
        else if (traw && traw->readonly && traw->immutableBind)
            traw->readonly = traw->immutableBind = false;
    }
}

// Expand a multi-dimensional subscript into concrete index tuples.
//
// `@a[1; *; 2..3]` names a set of paths, not one: every Whatever, list or range
// dimension fans out against the container it is applied to, and a Callable
// dimension (`*-1`) resolves against THAT level's size rather than the top. The
// read path (evalIndex) and the write path (evalAssignInner) both need the same
// set, and each used to carry its own copy of this recursion — identical but for
// a comment, which is the shape a divergence starts from.
// The concrete indices a Range/list DIMENSION selects at an array level of `n`
// elements. An endless range (`0..*`, `1..Inf`, `^Inf`) stops at the array's
// last index, as Rakudo's postcircumfix does for `@a[0..*]`: Value::flatten()
// answers its 10,000-element safety prefix for one, and every index past the
// end became a trailing (Any) — issue #68, `@a[0..*; 0]`. A `lazy` range and a
// lazy list (`@a[0, 2 ... *; 0]`) stop at the array's end too, where Rakudo
// stops pulling them. A FINITE overrun (`@a[0..10]` on 4 elements) still
// yields one (Any) per missing slot, the same as the single-dim slice.
// A WhateverCode index resolves against the list's length, fed once PER
// PARAMETER: `*-1` is called with elems, and `*-2..*-1` — a two-star curry —
// with (elems, elems), which is Rakudo's WhateverCode.POSITIONS. Fed once, the
// second star saw no argument at all and the slice was `2..-1`: empty.
Value Interpreter::whateverPos(const Value& code, long long n) {
    long long ar = code.code() ? std::max(1LL, code.code()->ci().whateverArity) : 1;
    ValueList as;
    for (long long i = 0; i < ar; i++) as.push_back(Value::integer(n));
    return callCallable(code, std::move(as));
}

ValueList Interpreter::dimKeysAt(const Value& dv, long long n) {
    // a Range with a FRACTIONAL endpoint indexes by what it iterates, each
    // member truncated: `@a[0..^2.5]` is 0, 1, 2 and `@a[0.5..2]` is 0, 1
    if (dv.t == VT::Range && dv.ofType().empty()) {
        const RangeEnds* re = rangeEnds(dv);
        if (re && re->from.isNumeric() && re->to.isNumeric() &&
            (re->from.t == VT::Rat || re->to.t == VT::Rat || re->from.t == VT::Num || re->to.t == VT::Num) &&
            std::isfinite(re->from.toNum()) && std::isfinite(re->to.toNum())) {
            ValueList out;
            for (auto& e : dv.flatten()) out.push_back(Value::integer(e.toInt()));
            return out;
        }
    }
    if (dv.t == VT::Range && !dv.rNum() && dv.ofType().empty()) { // an integer Range
        long long lo = dv.rFrom() + (dv.rExFrom() ? 1 : 0);
        long long hi = dv.rTo() - (dv.rExTo() ? 1 : 0);
        if (dv.rTo() >= 9000000000000000000LL || dv.b) hi = std::min(hi, n - 1); // endless, or `lazy`
        if (dv.rFrom() <= -9000000000000000000LL) lo = std::max(lo, 0LL);
        ValueList out;
        for (long long k = lo; k <= hi; k++) out.push_back(Value::integer(k));
        return out;
    }
    if (dv.t == VT::Array && dv.ext() && dv.arr()) { // a lazy list: pull until it leaves the array
        ValueList out;
        for (size_t k = 0; ; k++) {
            if (k >= dv.arr()->size()) {
                materializeLazy(dv, k + 1);
                if (k >= dv.arr()->size()) break; // the source ran dry
            }
            const Value& e = (*dv.arr())[k];
            long long i = e.toInt();
            if (i < 0 || i >= n) break;
            out.push_back(e);
        }
        return out;
    }
    return dv.flatten();
}

std::vector<ValueList> Interpreter::expandDimTuples(const Value& root, const ValueList& keys) {
    std::vector<ValueList> tuples;
    std::function<void(const Value&, size_t, ValueList&)> expand =
        [&](const Value& node, size_t d, ValueList& pref) {
        if (d == keys.size()) { tuples.push_back(pref); return; }
        auto emit1 = [&](Value kk) {
            if (kk.t == VT::Code && kk.code())   // *-1 against this branch's size
                kk = (node.t == VT::Array && node.arr())
                   ? whateverPos(kk, (long long)node.arr()->size())
                   : callCallable(kk, ValueList{node});
            Value child = Value::any();
            if (node.t == VT::Array && node.arr()) {
                long long i = kk.toInt(), n = (long long)node.arr()->size();
                if (i < 0) { i += n; kk = Value::integer(i); }
                if (i >= 0 && i < n) child = (*node.arr())[i];
            } else if (node.t == VT::Hash && node.hash()) {
                auto it = node.hash()->find(kk.toStr());
                if (it != node.hash()->end()) child = it->second;
            }
            pref.push_back(kk);
            expand(child, d + 1, pref);
            pref.pop_back();
        };
        const Value& k0 = keys[d];
        // a BLOCK dimension (`@m[*; {0,1}]`) answers this level's indices when
        // called with its size — a slice, unlike the WhateverCode `*-1`
        Value kb;
        if (isSliceBlock(k0))
            kb = callCallable(k0, ValueList{Value::integer(
                     node.t == VT::Array && node.arr() ? (long long)node.arr()->size() : 0)});
        const Value& k = isSliceBlock(k0) ? kb : k0;
        if (node.t == VT::Array) { seqUse(node, SeqUse::Cache); readLazyForIndex(node, k, false); }   // (a Seq, as the plain read has it)
        if (k.t == VT::Whatever) {
            if (node.t == VT::Array && node.arr())
                for (long long i = 0; i < (long long)node.arr()->size(); i++) emit1(Value::integer(i));
            else if (node.t == VT::Hash && node.hash())
                for (auto& kv2 : *node.hash()) emit1(Value::str(kv2.first));
            return;
        }
        if (k.t == VT::Array || k.t == VT::Range) {
            // against an array level an endless/lazy range stops at its end (issue #68)
            ValueList ks = (node.t == VT::Array && node.arr())
                         ? dimKeysAt(k, (long long)node.arr()->size()) : k.flatten();
            for (auto& e2 : ks) emit1(e2);
            return;
        }
        emit1(k);
    };
    ValueList pref;
    expand(root, 0, pref);
    return tuples;
}

// Assign a VALUE across a parenthesised list of targets — `($a, $b) = …`,
// and equally `($a, $b) .= reverse`, which is a mutating method call whose
// target happens to be that list (Text::Levenshtein::Damerau swaps its two
// strings that way, and the generic lvalue path could only say "Target is
// not assignable"). Nested list targets destructure recursively.
void Interpreter::assignListTarget(ListExpr* lst, const Value& rhs, bool isBinding) {
    forceLazy(rhs);   // `my ($a, $b) = gather { … }`: the gather's elements
    // one-level list flattening (Raku): a List/Range spreads, but an itemized
    // `[...]` Array stays one element — so `my ($a,$b) = M, [7,8]` gives $b = [7,8].
    auto spread = [](const Value& r) -> ValueList {
        ValueList vals;
        if (r.t == VT::Array && r.arr()) {
            // `my ($a, $b) = @m[3;2]` takes the leaves in row-major order,
            // so $a is 1 and $b is 2 — not the first two ROWS.
            ValueList shaped;
            if (isMultiDimShaped(r)) shapedLeaves(r, shaped);
            for (auto& it : (isMultiDimShaped(r) ? shaped : *r.arr())) {
                {
                    // ONE level, and one level only: an inner list is ONE value,
                    // itemized — `my ($a, $b, $c) = (1, 2), 3` is
                    // `($(1, 2), 3, Any)`, not three loose values (sheet LA-31),
                    // and an inner Range too: `(1..2), 3` gives $a 1..2.
                    Value e = it;
                    if (e.t == VT::Array || e.t == VT::Hash || e.t == VT::Range) e.itemized = true;
                    vals.push_back(std::move(e));
                }
            }
        } else if (r.t == VT::Range) vals = r.flatten();
        else vals.push_back(r);
        return vals;
    };
    // Bind positionally; a nested list target (`my (\a, (\b, \c))`) recursively
    // destructures the corresponding element — under a DECLARATION or a binding.
    // A plain `=` flattens its left side into one list of containers, as
    // Rakudo's List.STORE does: `($a, ($b, $c), $d) = 1, 2, 3, 4` fills all
    // four, and `= 1, (2, 3), 4` puts the List in $b. A `my (…)` is the list
    // whose every variable is declared; `(my $a, ($b, $c))` flattens.
    bool allDeclared = true, anyVar = false;
    std::function<void(const ListExpr*)> scanDecl = [&](const ListExpr* L) {
        for (auto& it : L->items) {
            const Expr* t = it.get();
            if (t && t->kind == NK::Assign) t = static_cast<const Assign*>(t)->target.get();
            if (!t) continue;
            if (t->kind == NK::ListExpr) scanDecl(static_cast<const ListExpr*>(t));
            else if (t->kind == NK::VarExpr) { anyVar = true; if (!static_cast<const VarExpr*>(t)->declare) allDeclared = false; }
        }
    };
    scanDecl(lst);
    const bool flattenTargets = !isBinding && !(anyVar && allDeclared);
    // (ONE level: in `($a, ($b, ($c, $d))) = 5, 6, 7, 8` the innermost list is one
    // target, and takes the 7 as a list of one — Rakudo leaves $d Any)
    auto targetsOf = [&](ListExpr* L, std::vector<Expr*>& out) {
        for (auto& it : L->items) {
            if (flattenTargets && it && it->kind == NK::ListExpr)
                for (auto& in : static_cast<ListExpr*>(it.get())->items) out.push_back(in.get());
            else out.push_back(it.get());
        }
    };
    std::function<void(ListExpr*, const Value&)> bind = [&](ListExpr* L, const Value& r) {
        ValueList vals = spread(r);
        if (!isBinding) decontCopiedElems(vals);   // assignment stores values
        std::vector<Expr*> items;
        targetsOf(L, items);
        size_t vi = 0; // value cursor (a slurpy @/% target consumes the rest)
        for (size_t i = 0; i < items.size(); i++) {
            Expr* tgt = items[i];
            // `my :($a, $b, $c = EXPR) := …` — a signature-literal target's
            // per-slot DEFAULT, which the parser leaves as the item `$c = EXPR`.
            // A value from the right-hand list wins; the default fills the slot
            // the list does not reach. PDF::COS::Tie binds a two-element
            // `(obj-num, gen-num)` into a three-parameter signature whose third
            // parameter defaults to `$.reader`.
            Expr* slotDefault = nullptr;
            if (tgt->kind == NK::Assign && static_cast<Assign*>(tgt)->op == "=") {
                auto* as = static_cast<Assign*>(tgt);
                slotDefault = as->value.get();
                tgt = as->target.get();
            }
            if (tgt->kind == NK::Whatever) { vi++; continue; } // `(*, $a) = …` skips a value
            // POSTCONSTRAINTS: `my ($a where 2, "foo") = …` — a `where` on a
            // target and a bare LITERAL target both ask the value they get
            // (a literal takes its value and stores it nowhere)
            if (!isBinding) {
                const bool lit = tgt->kind == NK::StrLit || tgt->kind == NK::IntLit ||
                                 tgt->kind == NK::NumLit || tgt->kind == NK::InterpStr;
                const Expr* w = tgt->kind == NK::VarExpr ? static_cast<VarExpr*>(tgt)->d().declWhereExpr : nullptr;
                if ((lit || w) && vi < vals.size()) {
                    const Value& v = vals[vi];
                    bool ok;
                    auto wenv = makeSlabShared<Env>(); wenv->parent = tctx().cur;
                    wenv->define("$_", v);
                    auto saved = tctx().cur; tctx().cur = wenv;
                    try {
                        Value cv = eval(const_cast<Expr*>(lit ? tgt : w));
                        if (cv.t == VT::Code && cv.code()) ok = boolify(callCallable(cv, ValueList{v}));
                        else ok = boolify(smartmatchValue("~~", v, cv));
                    } catch (...) { tctx().cur = saved; throw; }
                    tctx().cur = saved;
                    if (!ok) {
                        std::string nm = tgt->kind == NK::VarExpr ? static_cast<VarExpr*>(tgt)->name : std::string("<anon>");
                        throwTypedV("X::TypeCheck::Assignment",
                            {{"got", v}, {"expected", Value::typeObj("<anon>")}, {"symbol", Value::str(nm)}},
                            "Type check failed in assignment to " + nm + "; expected <anon> but got " +
                            v.typeName() + (isDefined(v) ? " (" + typeCheckRepr(v) + ")" : ""));
                    }
                    if (lit) { vi++; continue; }
                }
                else if (lit) { vi++; continue; }
            }
            // `($s, @(@g[0])) = …`, `($s, @g[0][]) = …`: the Array there takes the rest
            if (Value held; !isBinding && (tgt->kind == NK::Unary || tgt->kind == NK::MethodCall))
                if (const char fill = wholeTarget(tgt, held)) {
                    Value rest = Value::array(); rest.isList = true;
                    for (; vi < vals.size(); vi++) rest.arr()->push_back(vals[vi]);
                    storeWhole(held, fill, rest, false);
                    continue;
                }
            // `(@c[1, 2], @c[3], @d) = …` — a SLICE target takes one value per
            // subscript, in order
            if (!isBinding && tgt->kind == NK::Index && static_cast<Index*>(tgt)->index &&
                !static_cast<Index*>(tgt)->multiDim &&
                ((static_cast<Index*>(tgt)->index->kind == NK::ListExpr &&
                  static_cast<ListExpr*>(static_cast<Index*>(tgt)->index.get())->items.size() > 1) ||
                 (static_cast<Index*>(tgt)->index->kind != NK::ListExpr && writtenSlice(static_cast<Index*>(tgt)->index.get())))) {
                auto* ix = static_cast<Index*>(tgt);
                Value keysV = eval(ix->index.get());
                Value* bp = nullptr;
                try { bp = lvalue(ix->base.get(), /*asInvocant=*/true); } catch (RakuError&) {}
                // `(@c[^(*-1)], $x) = …`: a star counts the array's elements
                const long long have = bp && !ix->isHash && bp->t == VT::Array && bp->arr() ? (long long)bp->arr()->size() : 0;
                auto starred = [&](const Value& k) {
                    return !ix->isHash && k.t == VT::Code && k.code() && k.code()->ci().isWhateverCode ? whateverPos(k, have) : k;
                };
                keysV = starred(keysV);
                if (keysV.t == VT::Whatever && !ix->isHash) keysV = Value::range(0, have, false, true);
                ValueList keys;
                if (keysV.t == VT::Whatever && bp && bp->t == VT::Hash && bp->hash())
                    for (auto& kv : *bp->hash()) keys.push_back(Value::str(kv.first));
                else keys = !ix->isHash && (keysV.t == VT::Range || keysV.t == VT::Array) ? dimKeysAt(keysV, have)
                          : keysV.t == VT::Array || keysV.t == VT::Range ? keysV.flatten() : ValueList{keysV};
                for (auto& k : keys) k = starred(k);
                if (bp && ((ix->isHash && bp->t == VT::Hash && bp->hash() && bp->hashKind.empty()) ||
                           (!ix->isHash && bp->t == VT::Array && bp->arr() && !bp->isList))) {
                    const std::string natT = ix->isHash ? std::string() : nativeElemTypeOf(*bp);
                    for (auto& k : keys) {
                        Value v = vi < vals.size() ? vals[vi] : Value::any();
                        vi++;
                        if (!natT.empty()) nativeElemStore(natT, v, 'o');   // (as one element target is: below)
                        if (ix->isHash) (*bp->hash())[k.toStr()] = v;
                        else {
                            long long i = k.toInt();
                            if (i < 0) continue;
                            if (i >= (1LL << 20)) growToIndexCheck(i);   // (an index past the machine's memory)
                            if ((size_t)i >= bp->arr()->size()) bp->arrRef().resize((size_t)i + 1, Value::hole());
                            bp->arrRef()[(size_t)i] = v;
                        }
                    }
                    continue;
                }
            }
            if (tgt->kind == NK::VarExpr) {
                const std::string& nm = static_cast<VarExpr*>(tgt)->name;
                if (nm.size() >= 1 && (nm[0] == '@' || nm[0] == '%')) {
                    // A BINDING target list is a SIGNATURE, and `@x` in one is an
                    // ordinary positional parameter constrained to Positional —
                    // it takes ONE argument and binds to it, where the same shape
                    // under `=` slurps the rest. `my ($sql, @bind) := do given
                    // $pair { .key, .value }` is how Red reads a prepared
                    // statement, and slurping gave it a one-element list holding
                    // the array, whose only member then became a phantom bind
                    // parameter. (A value that is NOT Positional/Associative is
                    // a hard type error in Rakudo; here it keeps the old slurp
                    // rather than becoming a new way to fail.)
                    if (isBinding && vi < vals.size() &&
                        ((nm[0] == '@' && vals[vi].t == VT::Array) ||
                         (nm[0] == '%' && vals[vi].t == VT::Hash))) {
                        // …decontainerized: the list ELEMENT is an item, the
                        // `@x` it binds to is not (`@bind.map` iterates it)
                        Value bv = vals[vi]; bv.itemized = false;
                        *lvalue(tgt) = std::move(bv);
                        vi++;
                        continue;
                    }
                    // …but an `@x` BOUND to a List of containers (`my @slice :=
                    // %hash<b c>`) takes one value per container, as List.STORE
                    // does: `(@slice, *) = <A B C D>` fills those two and leaves
                    // the rest to the targets after it (S32-hash/slice.t)
                    if (!isBinding && nm[0] == '@' && !static_cast<VarExpr*>(tgt)->declare) {
                        Value* held = tctx().cur->find(nm);
                        bool allCont = held && held->t == VT::Array && held->isList && !held->itemized &&
                                       held->arr() && !held->arr()->empty() && held->enumName().empty();
                        if (allCont)
                            for (auto& el : *held->arr()) if (!isContainerElem(el)) { allCont = false; break; }
                        if (allCont) {
                            Value list = *held;   // the elements share storage
                            for (auto& el : *list.arr()) {
                                Value nv = vi < vals.size() ? vals[vi] : Value::any();
                                vi++;
                                if (el.isCell()) *el.deref() = nv;
                                else proxyStore(el, nv);
                            }
                            continue;
                        }
                    }
                    // an @/% target slurps every remaining value; later targets get Any
                    Value rest = Value::array();
                    for (size_t j = vi; j < vals.size(); j++) {
                        Value e = vals[j];
                        // A `%` target takes the PAIRS of what it slurps, so the
                        // itemization the value carries as a list element (it is
                        // in a container) must not survive into the coercion:
                        // `my ($a, %h) = "x", {:k<v>}` fills %h from the hash.
                        if (nm[0] == '%' && e.t == VT::Hash) e.itemized = false;
                        rest.arr()->push_back(std::move(e));
                    }
                    vi = vals.size();
                    Value* lv = lvalue(tgt);
                    // each element enters a container of its own, so a Nil resets
                    // it, as `my @a = Nil, 2` does: `my ($x, @a) = 1, Nil, 2` is [Any, 2]
                    if (nm[0] == '@') {
                        const std::string et = lv->ofType().empty() ? std::string() : elemTypeOfSpec(lv->ofType());
                        const Value dflt = lv->elemDefault() ? *lv->elemDefault()
                                         : !et.empty() && (typeNameLead(et[0]) || !isNativeTypeName(et)) ? Value::typeObj(et)
                                                                                               : Value::any();
                        for (auto& e : *rest.arr()) if (e.t == VT::Nil) e = dflt;
                        // …and the container keeps its type: `my ($x, Int @a)` is an Array[Int]
                        rest.ofTypeM() = lv->ofType();
                        rest.elemDefaultM() = lv->elemDefault();
                    }
                    // a `%` target is STORED into, as `my %h = …` is: Nil values
                    // reset, and an odd count is an error rather than a lost item
                    if (nm[0] == '%') { rest.isList = true; raceW(lv) = coerceHash(rest, /*store=*/true); }
                    else *lv = rest;
                    continue;
                }
            }
            const bool noValue = vi >= vals.size() && !slotDefault;
            Value v = vi < vals.size() ? vals[vi]
                    : slotDefault      ? eval(const_cast<Expr*>(slotDefault))
                                       : Value::any();
            vi++;
            // a SIGILLESS name has no container, so it holds the list as it is: `my (\a, \b) = (1, 2), 3`
            // makes a the List (1, 2), not $(1, 2) (rakudo#5027's `my (Map \labels, \_) = reduce(…)`)
            if (tgt->kind == NK::VarExpr && !static_cast<VarExpr*>(tgt)->name.empty() &&
                !std::strchr("$@%&", static_cast<VarExpr*>(tgt)->name[0])) v.itemized = false;
            // a TYPED slot the list does not reach holds its type object:
            // `my Str ($a) = ()` leaves $a as (Str)
            if (noValue && !isBinding && tgt->kind == NK::VarExpr) {
                const std::string& dt = static_cast<VarExpr*>(tgt)->d().declType;
                if (!dt.empty() && (typeNameLead(dt[0]) || !isNativeTypeName(dt))) v = Value::typeObj(dt);
            }
            if (tgt->kind == NK::ListExpr) bind(static_cast<ListExpr*>(tgt), v);
            else {
                // A coercion-typed slot converts what it is handed, as the scalar
                // path does for `my Int() $x = "42"`: `my ($before, Int() $linenr)
                // = $line.split(…)` (Backtrace::Files) wants the number, not the Str.
                if (!isBinding && tgt->kind == NK::VarExpr) {
                    const std::string& ct = static_cast<VarExpr*>(tgt)->d().declCoerce;
                    if (!ct.empty()) v = coerceToType(v, ct);
                }
                // an ELEMENT of a native array converts or refuses as one through
                // its own container does: `(@ints[0], @ints[1]) = 300, 1.5` dies
                if (!isBinding) if (std::string t = nativeElemTypeAt(tgt); !t.empty()) nativeElemStore(t, v, 'o');
                const bool attr = !isBinding && tgt->kind == NK::VarExpr && static_cast<VarExpr*>(tgt)->name.size() > 2 &&
                                  std::strchr("!.", static_cast<VarExpr*>(tgt)->name[1]);
                if (attr) tctx().lastLvalueAttrType.clear();
                Value* lv = lvalue(tgt);
                if (attr) nativeAttrWidth(v, tctx().lastLvalueAttrType);   // (`($!i, $!s) = …`: a native takes what `=` gives it)
                // Nil RESETS a `$` variable, as `$x = Nil` does: to its `is
                // default`, its type object or Any. Stored as it came, `my ($a,
                // $b) = Nil, 5` left Nil in $a, and `my Int ($a) = Nil` died.
                if (!isBinding && v.t == VT::Nil && tgt->kind == NK::VarExpr) {
                    const std::string& nm = static_cast<VarExpr*>(tgt)->name;
                    if (nm.size() > 1 && nm[0] == '$' && nm[1] != '!' && nm[1] != '.') {
                        v = Value::any();
                        for (Env* en = tctx().cur.get(); en; en = en->parent.get()) {
                            auto di = en->xr().varDefault.find(nm);
                            if (di != en->xr().varDefault.end()) { v = di->second; break; }
                            if (en->local(nm)) break;   // owner scope reached, no declared default
                        }
                    }
                }
                // a TYPED slot checks what it is given, as `my Str $x = 3` does:
                // `my (Str $x) = 3` dies, and so does `($a, $b) = "x", 2` into a
                // `my Int $a` declared before (its type, smiley, `where` or coercion)
                if (!isBinding && tgt->kind == NK::VarExpr &&
                    (!static_cast<VarExpr*>(tgt)->d().declType.empty() || !static_cast<VarExpr*>(tgt)->declare)) {
                    const std::string& nm = static_cast<VarExpr*>(tgt)->name;
                    if (!nm.empty() && nm[0] == '$') {
                        enforceTypedAssign(static_cast<VarExpr*>(tgt), v);
                        lv = lvalue(tgt);
                    }
                }
                // A native container keeps its width across the store, exactly as
                // the scalar path does: `my uint32 ($a, $b) = …` has to wrap at 32
                // bits, and overwriting the Value outright threw the width away.
                int nb = lv->natBits(); bool ns = lv->natSigned, nf = lv->natFloat;
                // (a native NUM slot refuses a Str as a native int one does)
                if (nb && nf && v.t == VT::Str && !v.isAllomorph() && v.hashKind.empty())
                    throwTypedV("X::TypeCheck::Assignment",
                        {{"got", v}, {"expected", Value::typeObj("num")}},
                        "Type check failed in assignment; expected num but got Str (" + typeCheckRepr(v) + ")");
                if (nb && !isBinding && nativeRefusesKind(v, nf))   // `my num ($a, $b) = 1/2, 2e0`
                    throwNativeKind(v, nf, ns);
                if (!nb && !isBinding && v.natBits()) dropNativeTags(v);   // see dropNativeTags
                if (isBinding) raceW(lv) = v;
                else storeThrough(*lv, v);   // (a bound element: `($x, @b[1]) = 1, 2`)
                if (nb && (lv->t == VT::Str || (lv->t == VT::Int && lv->big())))
                    nativeAssignCheck(*lv, nb, nf, tgt->kind == NK::VarExpr
                                           ? static_cast<VarExpr*>(tgt)->name : std::string("$x"), ns);
                if (nb) wrapNative(*lv, nb, ns, nf);
            }
        }
    };
    // a HASH alone on the right, in a Scalar or not, is the list of its pairs,
    // as rtArrayVal makes it for compiled code: `my ($k, $v) = %h` is :a(1) and
    // Any in Rakudo, and $k held the whole Hash
    const std::string& hk = rhs.hashKind;
    if (!isBinding && rhs.t == VT::Hash && rhs.hash() &&
        (hk.empty() || hk == "Map" || !hk.rfind("Set", 0) || !hk.rfind("Bag", 0) || !hk.rfind("Mix", 0))) {
        bind(lst, hashToPairs(rhs));
        return;
    }
    bind(lst, rhs);
}
// `@a[|| @dims] = …` / `%h{|| <a b>, "c"}:delete` (6.e): the runtime list names
// ONE dimension per element, which is exactly a `;` multidim subscript. Present
// the subscript as that — each dimension bound to a hidden `$` variable, so a
// list-valued one still slices — run `f` through the ordinary multidim
// machinery, and put the `||` back.
Value Interpreter::withDimslipAsMultiDim(Index* ix, const std::function<Value()>& f) {
    // the dimensions: each element of the slipped list. `|| @dims` slips what
    // @dims holds; `|| (0,1), 1` slips the comma list that follows, whose
    // items are `(0,1)` and `1` — `@a[(0,1);1]`
    ValueList path;
    auto addSlip = [&](const Expr* e) {
        Value dims = eval(static_cast<const Unary*>(e)->operand.get());
        if (dims.t == VT::Array && dims.arr()) for (auto& d : *dims.arr()) path.push_back(d);
        else if (dims.t == VT::Range) for (auto& d : dims.flatten()) path.push_back(d);
        else path.push_back(dims);
    };
    if (ix->index->kind == NK::ListExpr) {
        for (auto& it : static_cast<ListExpr*>(ix->index.get())->items) {
            if (it->kind == NK::Unary && static_cast<Unary*>(it.get())->op == "dimslip")
                path.push_back(eval(static_cast<Unary*>(it.get())->operand.get()));
            else path.push_back(eval(it.get()));
        }
    }
    else addSlip(ix->index.get());
    auto le = std::make_unique<ListExpr>();
    le->semicolon = true;
    for (size_t k = 0; k < path.size(); k++) {
        std::string nm = "$\x01dimslip" + std::to_string(k);
        tctx().cur->define(nm, path[k]);
        auto ve = std::make_unique<VarExpr>(nm);
        ve->line = ix->line;
        le->items.push_back(std::move(ve));
    }
    ExprPtr saved = std::move(ix->index);
    const bool savedMD = ix->multiDim;
    ix->index = std::move(le);
    ix->multiDim = true;
    struct Restore { Index* ix; ExprPtr& saved; bool md;
        ~Restore() { ix->index = std::move(saved); ix->multiDim = md; } } restore{ix, saved, savedMD};
    return f();
}
// Set ops that return a Bool (membership/subset/equality). Over a junction
// operand these COLLAPSE per the junction kind (like `==`/`eq`); the Set-valued
// producers ((|)/(&)/(-)/…) instead build a junction of Sets.
bool isSetPredicateStr(const std::string& o) {
    static const std::set<std::string> ops = {
        "(elem)", "∈", "(!elem)", "∉", "(cont)", "∋", "(!cont)", "∌",
        "(<=)", "⊆", "(<)", "⊂", "(>=)", "⊇", "(>)", "⊃", "(==)", "≡", "(!=)", "≢", "(<>)",
    };
    return ops.count(o) > 0;
}
// …and a TYPE OBJECT decides the flavour too, but only under `(+)`: `Mix (+) Mix`
// is a Mix holding the type object twice, while `Mix (|) Mix` is a plain Set and
// `Mix (.) Mix` a Bag, both holding it as an ordinary element. (Rakudo's
// candidate sets differ exactly there — `(+)` has a Mixy pair that an UNDEFINED
// Mix still matches; the others resolve through Any.)
static int settyTierOperand(const std::string& op, const Value& v);
// An unhandled Failure operand detonates when a set operator uses it.
static void setOpCheckFailure(const Value& v) {
    if (v.t == VT::Hash && v.hashKind == "Failure") {
        std::string msg = "Failure";
        if (v.hash()) { auto it = v.hash()->find("message"); if (it != v.hash()->end()) msg = it->second.toStr(); }
        throw RakuError{Value::typeObj("X::AdHoc"), msg};
    }
}
// Note the element a key stands for, for setWrap to give back. An operand that
// is a Set, Bag or Mix already holds each element in a shared cell, and the
// result shares it; an element of a list gets a cell of its own, once.
// (a plain Str keys on its own content and needs no carried element)
static bool setRepNeeded(const Value& v) {
    return !(v.t == VT::Str && v.hashKind.empty() && v.enumName().empty() && (v.s.empty() || *v.s.c_str() != '\x01'));
}
static void setRep(SetReps& reps, const std::string& k, const std::shared_ptr<Value>& cell) {
    if (setRepNeeded(*cell)) reps.add(k, cell);
}
static void setRep(SetReps& reps, const std::string& k, const Value& v) {
    if (setRepNeeded(v)) reps.add(k, std::make_shared<Value>(v));
}
const std::shared_ptr<Value>* SetReps::find(const std::string& k) {
    if (!sorted) {   // (two cells under one key hold the same element: either will do)
        std::sort(cells.begin(), cells.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        sorted = true;
    }
    auto it = std::lower_bound(cells.begin(), cells.end(), k, [](const auto& a, const std::string& key) { return a.first < key; });
    return it != cells.end() && it->first == k ? &it->second : nullptr;
}
// Arithmetic over the weights, exact as `+` and `<` are
static int weightCmp(const Value& a, const Value& b) {
    if (a.t == VT::Int && b.t == VT::Int && !a.big() && !b.big()) return a.i < b.i ? -1 : a.i > b.i;
    return applyArith("<", a, b).truthy() ? -1 : applyArith(">", a, b).truthy();
}
static int weightSign(const Value& w) { return w.t == VT::Int && !w.big() ? (w.i > 0) - (w.i < 0) : weightCmp(w, Value::integer(0)); }
static void addWeight(SetWeights& m, const std::string& k, const Value& w) {
    auto slot = m.try_emplace(k, w);
    if (!slot.second) slot.first->second = applyArith("+", slot.first->second, w);
}
// a Pair's value, or a plain Hash's, as a weight
static Value asWeight(const Value& v) { return v.t == VT::Int && v.enumName().empty() && v.hashKind.empty() ? v : quantWeight(v, true); }
// Coerce one operand to key => weight at the JOINT tier. A plain Hash coerces
// per tier: truthy-filtered membership at Set tier, numeric counts at Bag/Mix
// tier ({a => 42, b => 0} is set <a>, but bag (a => 42)). Mix tier keeps
// negative and fractional weights; Set/Bag drop non-positive ones.
SetWeights setWeights(const Value& v, int tier, SetReps& reps) {
    SetWeights m;
    const Value one = Value::integer(1);
    auto none = [tier](const Value& w) { const int g = weightSign(w); return tier == 2 ? g == 0 : g <= 0; };
    // Only an ASSOCIATIVE hash contributes its entries. Plenty of objects are
    // hash-backed here without being one — an Attribute or Parameter
    // meta-object, a Date, a Failure — and each of those is a single ELEMENT:
    // Red's `%!relationships ∪= $attr` added the Attribute's four fields.
    const bool assocHash = v.t == VT::Hash && v.hash() &&
        (v.hashKind.empty() || v.hashKind == "Map" || v.hashKind == "Hash" || v.hashKind == "Stash" ||
         v.hashKind.rfind("Set", 0) == 0 || v.hashKind.rfind("Bag", 0) == 0 || v.hashKind.rfind("Mix", 0) == 0);
    if (assocHash) {
        bool isSetK = v.hashKind.find("Set") == 0;
        bool countK = settyTier(v) >= 1;
        for (auto& kv : *v.hash()) {
            if (tier == 0 && !isSetK && !countK && !kv.second.truthy()) continue;
            Value w = isSetK || (tier == 0 && !countK) ? one : countK ? kv.second : asWeight(kv.second);
            if (none(w)) continue;
            w.pairKeyRawM().reset();   // (the element goes by way of `reps`)
            // an operand that is ALREADY a quanthash carries its elements in the
            // counts' pairKey; forward them so the result can render them too
            // …and an OBJECT HASH indexes by identity, so its index is not an
            // element key: ask the element itself, or `%h{Any} (|) set(…)` came
            // out with two keys for one element and compared unequal to the
            // same set built any other way.
            // (an object hash may instead keep the key in its objKey table)
            if (countK || isSetK) {
                if (auto el = quantElem(*v.hash(), kv.first, kv.second)) setRep(reps, kv.first, el);
                addWeight(m, kv.first, w);
            }
            else {
                const Value el = hashEntryKey(v, kv.first, kv.second);
                const std::string ek = baggyKeyStr(el);
                if (ek != kv.first || el.t != VT::Str) setRep(reps, ek, el);
                addWeight(m, ek, w);
            }
        }
    } else if (v.t == VT::Array || v.t == VT::Range) {
        for (auto& x : v.flatten()) {
            if (x.t == VT::Pair) {
                // a pair in an uncoerced list carries its value as a weight; at
                // Set tier it collapses to presence (falsy pairs drop out), so
                // (:42a,:0b) is {a}, not a weighted map that would skew (^)
                if (!x.pairVal() || (tier == 0 && !x.pairVal()->truthy())) continue;
                const Value w = tier == 0 ? one : asWeight(*x.pairVal());
                if (none(w)) continue;
                const std::string ek = pairElemKey(x);
                setRep(reps, ek, x.pairKeyV());
                if (tier == 0) m[ek] = one; else addWeight(m, ek, w);
            }
            // type objects ARE elements. They must key through baggyKeyStr like every
            // other element, or an operator result and a `set(…)` literal holding the
            // same type object end up with DIFFERENT keys and compare unequal.
            // At SET tier a repeated element is still just one element:
            // `(1,2,2,3) (-) (2,)` is Set(1 3), and `(1,1,2) (==) (1,2)` is
            // True. Counting occurrences here made every duplicate-bearing
            // list behave like a Bag in a plain set operation.
            else { std::string k = baggyKeyStr(x);
                   auto slot = m.try_emplace(k, one);
                   if (slot.second) setRep(reps, k, x);   // (a repeated element is noted once)
                   else if (tier != 0) slot.first->second = rtAdd(slot.first->second, one); }
        }
    } else if (v.t == VT::Pair) {
        const Value w = !v.pairVal() || (tier == 0 && !v.pairVal()->truthy()) ? Value::integer(0) : tier == 0 ? one : asWeight(*v.pairVal());
        if (!none(w)) { const std::string k = pairElemKey(v); setRep(reps, k, v.pairKeyV()); m[k] = w; }
    } else if (v.t == VT::Type || v.t == VT::Any) {
        std::string k = baggyKeyStr(v); setRep(reps, k, v);
        m[k] = one; // (Set) (&) (Set) — the type object is a one-element set
    } else {
        // Nil is an ELEMENT too, like every other type object: `Nil (|) 1` is
        // Set(1 Nil) in Rakudo, not Set(1). Excluding it here also made the
        // scalar case disagree with the list case just above, which has always
        // kept a Nil inside a list.
        std::string k = baggyKeyStr(v); setRep(reps, k, v); m[k] = one;
    }
    return m;
}
// Is this operand a QuantHash at all, and is it the MUTABLE flavour? A set
// operator answers the mutable type when its LEFT operand is mutable —
// `SetHash (|) Set` is a SetHash, `Set (|) SetHash` a Set — which is how
// Rakudo decides it, and rakupp always answered the immutable one.
static bool isQuantHashVal(const Value& v) {
    return v.t == VT::Hash && (v.hashKind == "Set" || v.hashKind == "SetHash" ||
                               v.hashKind == "Bag" || v.hashKind == "BagHash" ||
                               v.hashKind == "Mix" || v.hashKind == "MixHash");
}
// wrap a weight map as the tier's type (Set / Bag / Mix, or their Hash twins).
// `reps` must be the table the operands of `res` were weighed into: a key it
// does not hold comes out as a Str.
Value setWrap(const SetWeights& res, int tier, bool mut, SetReps& reps) {
    Value h = Value::makeHash();
    h.hashKind = tier == 2 ? (mut ? "MixHash" : "Mix")
               : tier == 1 ? (mut ? "BagHash" : "Bag")
                           : (mut ? "SetHash" : "Set");
    for (auto& kv : res) {
        if (const int g = weightSign(kv.second); tier == 2 ? g == 0 : g <= 0) continue;
        Value cnt = tier == 0 ? Value::boolean(true) : kv.second;
        if (auto* cell = reps.find(kv.first)) cnt.pairKeyRawM() = *cell;
        (*h.hash())[kv.first] = std::move(cnt);
    }
    return h;
}
Value setEmpty(int tier) { SetReps none; return setWrap({}, tier, false, none); }
static int settyTierOperand(const std::string& op, const Value& v) {
    int t = settyTier(v);
    if (t == 0 && v.t == VT::Type && (op == "(+)" || op == "\xE2\x8A\x8E")) {
        if (v.s == "Mix" || v.s == "MixHash") return 2;
        if (v.s == "Bag" || v.s == "BagHash") return 1;
    }
    return t;
}
Value setOp(const std::string& op, const Value& l, const Value& r) {
    setOpCheckFailure(l); setOpCheckFailure(r);
    // membership against a RANGE is an arithmetic bounds check — no
    // materialization, so 0..10**42 (and open-ended ranges) work
    // MEMBERSHIP is an IDENTITY question — `'123' (elem) [123]` is False, the
    // Str and the Int are different elements. A Set, Bag or Mix keeps its elements
    // under that identity, so the one entry is looked up; any other operand's
    // ELEMENTS are walked and compared by `.WHICH`. DSL::Shared's fuzzy matcher gates on exactly this: its
    // `(elem)` shortcut fired for a numeric word and skipped the regex walk.
    auto hasElem = [&](const Value& hay, const Value& needle) -> bool {
        const std::string want = whichOf(needle);
        auto elemMatches = [&](const Value& el) { return whichOf(el) == want; };
        if (hay.t == VT::Hash && hay.hash()) {
            bool setK = settyTier(hay) == 0 && !hay.hashKind.empty();
            // A Set, Bag or Mix keys each element by baggyKeyStr, so the one
            // entry that can hold the needle is found by that key, not by a
            // walk of every element (the scaling gate's `run/set-elem`).
            const std::string& hk = hay.hashKind;
            if (!hay.objKeyed && hay.ofType().find(',') == std::string::npos &&
                (hk.compare(0, 3, "Set") == 0 || hk.compare(0, 3, "Bag") == 0 ||
                 hk.compare(0, 3, "Mix") == 0)) {
                auto it = hay.hash()->find(baggyKeyStr(needle));
                if (it == hay.hash()->end()) return false;
                return setK ? it->second.truthy() : it->second.toNum() != 0;
            }
            for (auto& kv : *hay.hash()) {
                double w = hay.hashKind.empty() || setK ? (kv.second.truthy() ? 1.0 : 0.0)
                                                        : kv.second.toNum();
                if (w == 0) continue;
                // An OBJECT-KEYED hash stores its keys as strings (the standing
                // object-hash limitation) — the Int 13 in `my %h{Any}` arrives
                // here as "13", so identity comparison against the real Int can
                // only compare renderings until keys carry objects.
                bool keyShaped = hay.objKeyed ||
                                 hay.ofType().find(',') != std::string::npos; // Hash[V,K]
                if (keyShaped && !kv.second.elemKey()) {
                    // …and when the hash keys by IDENTITY the stored index IS the
                    // identity string, so ask for that one rather than the rendering:
                    // `%h{Any}` holding the Int 13 indexes it "Int|13", which no
                    // amount of stringifying the needle will ever equal.
                    if (kv.first == (hay.objKeyed ? objHashIndex(needle) : needle.toStr())) return true;
                    continue;
                }
                Value el = kv.second.elemKey() ? *kv.second.elemKey() : Value::str(kv.first);
                if (elemMatches(el)) return true;
            }
            return false;
        }
        // the list's own elements, as Rakudo walks them: an itemized Array in it
        // is one element, and `2 ∈ (1, (2, 3))` is False
        if (hay.t == VT::Array || hay.t == VT::Range) {
            for (auto& x : toList(hay)) {
                if (x.t == VT::Pair) { // pair→weight reading, as setWeights has it
                    if (!(x.pairVal() && x.pairVal()->truthy())) continue;
                    Value el = x.pairKeyV();
                    if (elemMatches(el)) return true;
                }
                else if (elemMatches(x)) return true;
            }
            return false;
        }
        if (hay.t == VT::Pair)
            return hay.pairVal() && hay.pairVal()->truthy() &&
                   elemMatches(hay.pairKeyV());
        return elemMatches(hay); // a scalar is a one-element set
    };
    // A RANGE is the Set of what it iterates, as Rakudo coerces it (rakudo#2217):
    // an Int range holds what is an Int between its ends — `½ ∈ ^2` and `1.0 ∈ ^2`
    // are False, `"1" ∈ ^2` too, `True` and `<1>` are in — and any other range the
    // values it steps through, matched by identity (`"aa" ∈ "a".."c"` is False).
    // An endless one is lazy, refused as Rakudo words it.
    auto rangeHas = [&](const Value& rng, const Value& x) -> bool {
        const RangeEnds* re = rangeEnds(rng);
        if (rng.rTo() >= 9000000000000000000LL && !(re && re->to.t == VT::Int))
            throw RakuError{Value::typeObj("X::Cannot::Lazy"), "Cannot (elem) a lazy list"};   // (`∋` too, in Rakudo's words)
        if (rng.ofType() != "Str" && (!re || (re->from.t == VT::Int && re->to.t == VT::Int))) {
            if (x.t != VT::Int && x.t != VT::Bool) return false;   // (an IntStr, a Bool, an Int enum: each is an Int)
            const Value lo = re ? re->from : Value::integer(rng.rFrom()), hi = re ? re->to : Value::integer(rng.rTo());
            return applyArith(rng.rExFrom() ? ">" : ">=", x, lo).truthy() && applyArith(rng.rExTo() ? "<" : "<=", x, hi).truthy();
        }
        return hasElem(rng, x);
    };
    if (op == "(elem)" || op == "∈" || op == "(!elem)" || op == "∉") {
        bool neg = (op == "(!elem)" || op == "∉");
        if (r.t == VT::Range) return Value::boolean(neg ? !rangeHas(r, l) : rangeHas(r, l));
        if (lazySetOperand(r)) throw RakuError{Value::typeObj("X::Cannot::Lazy"), "Cannot " + op + " a lazy list"};
        bool in = hasElem(r, l);
        return Value::boolean(neg ? !in : in);
    }
    if (op == "(cont)" || op == "∋" || op == "(!cont)" || op == "∌") {
        bool neg = (op == "(!cont)" || op == "∌");
        if (l.t == VT::Range) return Value::boolean(neg ? !rangeHas(l, r) : rangeHas(l, r));
        if (lazySetOperand(l)) throw RakuError{Value::typeObj("X::Cannot::Lazy"), "Cannot " + op + " a lazy list"};
        bool in = hasElem(l, r);
        return Value::boolean(neg ? !in : in);
    }
    if (lazySetOperand(l) || lazySetOperand(r))
        throw RakuError{Value::typeObj("X::Cannot::Lazy"),
                        "Cannot " + op + " a lazy list"};
    // joint tier: Mixy > Baggy > Setty; (+) and (.) are Baggy at minimum
    int tier = std::max({settyTierOperand(op, l), settyTierOperand(op, r), setOpMinTier(op)});
    SetReps reps;
    auto a = setWeights(l, tier, reps), b = setWeights(r, tier, reps);
    const Value zero = Value::integer(0);
    auto at = [&zero](const SetWeights& m, const std::string& k) -> const Value& { auto it = m.find(k); return it == m.end() ? zero : it->second; };
    auto minus = [](const Value& x, const Value& y) { return applyArith("-", x, y); };
    if (op == "(<=)" || op == "⊆" || op == "(<)" || op == "⊂" || op == "(>=)" || op == "⊇" ||
        op == "(>)" || op == "⊃" || op == "(==)" || op == "≡" ||
        op == "(!=)" || op == "≢" || op == "(<>)") {
        // Over the UNION of the keys, not each side's own: a Mix weight can be
        // NEGATIVE, and a key absent from a set has the virtual weight 0, which
        // is then GREATER than the weight the other side carries. Walking only
        // each side's own keys missed exactly that case, so `mix() (<=)
        // (a => -1).Mix` said True where 0 ≤ -1 is plainly False.
        bool aSubB = true, bSubA = true;
        std::set<std::string> keys;
        for (auto& kv : a) keys.insert(kv.first);
        for (auto& kv : b) keys.insert(kv.first);
        for (auto& k : keys) {
            const int c = weightCmp(at(a, k), at(b, k));
            if (c > 0) aSubB = false;
            if (c < 0) bSubA = false;
            if (!aSubB && !bSubA) break;
        }
        bool eq = aSubB && bSubA;
        if (op == "(==)" || op == "≡") return Value::boolean(eq);
        if (op == "(!=)" || op == "≢" || op == "(<>)") return Value::boolean(!eq);
        if (op == "(<=)" || op == "⊆") return Value::boolean(aSubB);
        if (op == "(>=)" || op == "⊇") return Value::boolean(bSubA);
        if (op == "(<)" || op == "⊂") return Value::boolean(aSubB && !eq);
        return Value::boolean(bSubA && !eq); // (>) ⊃
    }
    SetWeights res;
    // (a key only one operand has keeps ITS weight — a Mix's negative one too)
    if (op == "(|)" || op == "∪") { res = a; for (auto& kv : b) { auto slot = res.insert(kv); if (!slot.second && weightCmp(slot.first->second, kv.second) < 0) slot.first->second = kv.second; } }
    else if (op == "(&)" || op == "∩") { for (auto& kv : a) if (b.count(kv.first)) res[kv.first] = weightCmp(at(b, kv.first), kv.second) < 0 ? at(b, kv.first) : kv.second; }
    else if (op == "(-)" || op == "∖") {
        if (tier == 2) { res = a; for (auto& kv : b) res[kv.first] = minus(at(res, kv.first), kv.second); } // Mix keeps negatives
        else for (auto& kv : a) { Value d = minus(kv.second, at(b, kv.first)); if (weightSign(d) > 0) res[kv.first] = std::move(d); }
    }
    else if (op == "(^)" || op == "⊖") {
        // symmetric difference is the WEIGHT difference at every tier:
        // Bag(a b(2)) (^) Bag(a b) is bag(b) — for Sets it degenerates to
        // keys-in-exactly-one (|1-1| = 0 drops shared keys)
        for (auto& kv : a) { Value d = minus(kv.second, at(b, kv.first)); res[kv.first] = weightSign(d) < 0 ? minus(zero, d) : d; }
        for (auto& kv : b) if (!a.count(kv.first)) res[kv.first] = kv.second;
    }
    else if (op == "(+)" || op == "⊎") { res = a; for (auto& kv : b) addWeight(res, kv.first, kv.second); }
    else if (op == "(.)" || op == "⊍") { for (auto& kv : a) if (b.count(kv.first)) res[kv.first] = applyArith("*", kv.second, at(b, kv.first)); }
    // MUTABILITY follows the LEFT operand — except symmetric difference, whose
    // candidates are typed on BOTH sides, so `SetHash (^) <a b>` is a plain Set.
    bool mut = isMutableQuantHash(l) &&
               (!(op == "(^)" || op == "\xE2\x8A\x96") || isQuantHashVal(r));
    return setWrap(res, tier, mut, reps);
}
// Multi-arg symmetric difference. Rakudo's (^)/⊖ is a genuine list operator, not
// a left fold: for each key the result weight is (largest − second-largest) over
// the operands' weights, where an operand lacking the key contributes 0. This
// reduces to |a−b| for two operands but diverges from a pairwise fold for three
// or more (e.g. Bag(a×42) ⊖ Bag(a×7) ⊖ Bag(a×43) is a×1, not a×8).
Value setSymDiffN(const ValueList& operands) {
    for (auto& o : operands) {
        setOpCheckFailure(o);
        if (lazySetOperand(o))
            throw RakuError{Value::typeObj("X::Cannot::Lazy"), "Cannot (^) a lazy list"};
    }
    int tier = setOpMinTier("(^)");
    for (auto& o : operands) tier = std::max(tier, settyTier(o));
    std::vector<SetWeights> ws;
    ws.reserve(operands.size());
    std::set<std::string> keys;
    SetReps reps;
    for (auto& o : operands) { ws.push_back(setWeights(o, tier, reps)); for (auto& kv : ws.back()) keys.insert(kv.first); }
    SetWeights res;
    const Value zero = Value::integer(0);
    for (auto& k : keys) {
        // exactly one slot per operand: its weight for k, or 0 if it lacks k
        const Value *t1 = nullptr, *t2 = nullptr;
        for (auto& m : ws) {
            auto it = m.find(k);
            const Value* w = it != m.end() ? &it->second : &zero;
            if (!t1 || weightCmp(*w, *t1) > 0) { t2 = t1; t1 = w; }
            else if (!t2 || weightCmp(*w, *t2) > 0) t2 = w;
        }
        res[k] = applyArith("-", *t1, t2 ? *t2 : zero);
    }
    // The FIRST operand decides mutability — but at SETTY tier it only decides
    // when every operand is itself a QuantHash: `SetHash (^) <b c>` is a plain
    // Set while `SetHash (^) <b c>.Set` is a SetHash. From Baggy up the first
    // operand decides alone, so `BagHash (^) <a b c d>` stays a BagHash. (That
    // asymmetry is Rakudo's candidate set, measured operator by operator.)
    bool mut = !operands.empty() && isMutableQuantHash(operands[0]);
    if (mut && tier == 0) for (auto& o : operands) if (!isQuantHashVal(o)) { mut = false; break; }
    return setWrap(res, tier, mut, reps);
}
// A set operator is N-ARY, and the tier of its answer is the JOINT tier of
// EVERY operand — not of each adjacent pair a left fold happens to see. `(-)`
// over (Set, Set, Mix) is Mixy from the start, so the first step must keep the
// keys whose weight has gone to zero or below: `[(-)] <a b c>, <c d e>, <e f>.Mix`
// ends with d at -1 and e at -2, and a Setty first step had already dropped both.
// Lifting every operand to the joint tier before folding is exactly that rule.
// Only for a MIXED-tier fold of three or more operands; std::nullopt means the
// caller's own left fold is already right. Two operands see their joint tier
// anyway — the pairwise operator computes exactly this — and so does a fold whose
// operands all share a tier; lifting there would only lose what the pairwise
// rules carry (the mutable flavour, the lazy-operand refusal).
std::optional<Value> setOpFoldN(const std::string& op, const ValueList& items) {
    if (items.size() <= 2) return std::nullopt;
    int tier = setOpMinTier(op), first = settyTier(items[0]);
    bool mixed = false;
    for (auto& v : items) { int t = settyTier(v); if (t != first) mixed = true; tier = std::max(tier, t); }
    if (!mixed) return std::nullopt;
    for (auto& v : items) {
        setOpCheckFailure(v);
        if (lazySetOperand(v))
            throw RakuError{Value::typeObj("X::Cannot::Lazy"), "Cannot " + op + " a lazy list"};
    }
    // A non-QuantHash operand reads at ITS OWN tier and is then re-wrapped: a
    // plain Hash is Setty, so its VALUES are truthiness and not weights.
    // `infix:<(-)>({:a<a>}, …, <e f>.Mix)` counts a once; reading "a" as a Mix
    // weight instead tried to numify it.
    auto lift = [tier, &op](const Value& v) {
        int own = std::max(settyTier(v), setOpMinTier(op));
        if (own >= tier) return v;
        SetReps reps;
        auto w = setWeights(v, own, reps);
        return setWrap(w, tier, isMutableQuantHash(v), reps);
    };
    Value acc = lift(items[0]);
    for (size_t k = 1; k < items.size(); k++) acc = setOp(op, acc, lift(items[k]));
    return acc;
}

// The type object of an enum is the tagged list of its pairs (see the enum
// declaration arm); a member VALUE carries the same tag but is not a list.
// It is declared itemized, so a list does not flatten it, and a Scalar holding
// it is no different: `$t.raku` is Color, not the pair list (issue #216).
// Truthiness and every binary operator ask, so the cheap tests go first.
bool isEnumTypeObject(const Value& v) {
    if (v.t != VT::Array || v.enumType().empty() || !v.enumName().empty() || !g_revInterp) return false;
    auto it = g_revInterp->enumPairs_.find(std::string(v.enumType().str()));
    return it != g_revInterp->enumPairs_.end() && it->second.arr() == v.arr();
}

// A CORE enum's type object — Bool, Order, Endian, PromiseStatus, Signal… — is
// a plain type object here, where a declared enum's is its tagged pair list.
// Enumeration's methods on it are answered from the same kind of list
// (coreEnumTable), by the arms a declared enum's reaches: `Bool.keys` was `()`,
// `Order.enums` no method at all, and `Endian.pick(*)` the one type object.
// Empty when `inv` is no core enum or the method is not one of these.
std::optional<Value> Interpreter::coreEnumMethod(const Value& inv, const std::string& m, ValueList& args,
                                                 const std::vector<ExprPtr>* rwArgs) {
    static const std::set<std::string, std::less<>> kTable = {
        "keys", "values", "pairs", "kv", "antipairs", "invert", "enums", "pick", "roll",
        "^enum_values", "enum_values", "^enum_value_list", "enum_value_list", "^enum_from_value", "enum_from_value"};
    if (!kTable.count(m)) return std::nullopt;
    if (inv.t == VT::Bool && m != "enums") return std::nullopt;   // (a Bool's own `.pick`, `.keys`… are a value's)
    const std::string_view type = inv.t == VT::Bool ? std::string_view("Bool") : inv.s.str();
    if (classes_.count(std::string(type))) return std::nullopt;   // (`my class Order` is that class)
    // (a DECLARED enum that arrived as its name — `a.WHAT`, a Parameter's `.type` — is its type object)
    if (auto ep = enumPairs_.find(std::string(type)); inv.t == VT::Type && ep != enumPairs_.end())
        return methodCall(ep->second, m, std::move(args), rwArgs);
    const Value* tbl = coreEnumTable(type);
    if (!tbl) return std::nullopt;
    const std::vector<const Value*>& members = *coreEnumList(type);
    const std::string_view bare = m[0] == '^' ? std::string_view(m).substr(1) : std::string_view(m);
    if (bare == "enum_from_value") {   // the member that has this value, or Mu
        if (args.empty()) return std::nullopt;
        const long long want = args[0].toInt();
        for (const Value* v : members) if ((v->t == VT::Bool ? (long long)v->b : v->toInt()) == want) return *v;
        return Value::typeObj("Mu");
    }
    if (bare == "enum_value_list" || bare == "pick" || bare == "roll") {
        Value vals = Value::array(); vals.isList = true;
        for (const Value* v : members) vals.arr()->push_back(*v);
        return bare == "enum_value_list" ? vals : methodCall(vals, m, std::move(args));
    }
    return methodCall(*tbl, std::string(bare), args, rwArgs);
}

// The enum `v` is — a declared enum's type object, a member of one, a core
// enum's type object or a Bool — by name; empty for anything else.
std::string Interpreter::enumNameOf(const Value& v) {
    if (v.t == VT::Bool) return "Bool";
    if (v.t == VT::Type)   // (a declared enum's too, where only its name arrived: `a.WHAT`, a Parameter's `.type`)
        return (coreEnumTable(v.s.str()) || enumPairs_.count(std::string(v.s.str()))) && !classes_.count(v.s) ? std::string(v.s.str()) : std::string();
    if (v.enumType().empty() || !(v.enumName().empty() ? isEnumTypeObject(v) : v.t != VT::Array)) return std::string();
    return std::string(v.enumType().str());
}

// What an enum's METAOBJECT answers, for its type object and a member alike:
// `.^elems` counts the members, `.^isa` and `.^parents` follow `.^mro` (the
// enum, then its value type's), `.^does` knows Enumeration, `.^roles` is empty
// as Rakudo's is, and a method is looked for on a member — the type object is
// the list of its pairs here and has a list's. `E.^elems` was 1, `E.^isa(Int)`
// False, `E.^roles` no method. Empty for what the general arms answer.
std::optional<Value> Interpreter::enumMetaMethod(const Value& inv, const std::string& mm, ValueList& args) {
    static const std::set<std::string, std::less<>> kMeta = {
        "elems", "mro", "parents", "roles", "isa", "does", "can", "find_method", "lookup", "methods"};
    if (!kMeta.count(mm)) return std::nullopt;
    const std::string et = enumNameOf(inv);
    if (et.empty()) return std::nullopt;
    const bool member = inv.t == VT::Bool || !inv.enumName().empty();
    const Value* core = coreEnumTable(et);
    const Value* tbl = inv.t == VT::Array ? &inv : member && inv.t != VT::Bool ? enumTableOf(inv) : core;
    if (auto ep = enumPairs_.find(et); inv.t == VT::Type && ep != enumPairs_.end()) tbl = &ep->second;
    if (!tbl || !tbl->arr()) return std::nullopt;
    const std::string base = tbl == core ? "Int" : enumBaseType(et);
    auto named = [&](const char* n) {
        for (auto& a : args) if (a.t == VT::Pair && a.namedArg && a.s == n) return !a.pairVal() || a.pairVal()->truthy();
        return false;
    };
    const Value* arg = nullptr;
    for (auto& a : args) if (!(a.t == VT::Pair && a.namedArg)) { arg = &a; break; }
    if (mm == "elems") return Value::integer((long long)tbl->arr()->size());
    if (mm == "roles") { Value none = Value::array(); none.isList = true; return none; }
    if (mm == "mro" || mm == "parents" || mm == "isa") {
        Value chain = methodCall(Value::typeObj(base), "^mro", ValueList{});   // Int, Cool, Any, Mu
        if (mm == "isa") {
            if (!arg) return std::nullopt;
            const std::string want = arg->t == VT::Type ? std::string(arg->s.str()) : enumNameOf(*arg);
            if (want.empty()) return std::nullopt;
            bool is = want == et;
            if (chain.arr()) for (auto& c : *chain.arr()) is = is || c.s.str() == want;
            return Value::boolean(is);
        }
        Value out = Value::array(); out.isList = true;
        if (mm == "mro") out.arr()->push_back(Value::typeObj(et));
        // (`.^parents` stops before Cool unless `:all` asks for the rest)
        if (chain.arr()) for (auto& c : *chain.arr()) {
            if (mm == "parents" && !named("all") && (c.s == "Cool" || c.s == "Any" || c.s == "Mu")) break;
            out.arr()->push_back(c);
        }
        return out;
    }
    if (mm == "does") {   // (any other role is the value type's to answer)
        if (!arg || arg->t != VT::Type) return std::nullopt;
        if (arg->s != "Enumeration") return methodCall(Value::typeObj(base), "^does", std::move(args));
        return Value::boolean(et != "Bool");   // Bool is stored natively, in Rakudo too
    }
    // its methods: Enumeration's own (Rakudo's list), then the value type's
    if (mm == "methods") {
        static const char* const kOwn[] = {"ACCEPTS", "CALL-ME", "COERCE", "Int", "Numeric", "Real", "Str", "WHICH",
            "clone", "enums", "gist", "key", "kv", "new", "pair", "pick", "pred", "raku", "roll", "succ", "value"};
        Value out = Value::array(); out.isList = true;
        for (const char* own : kOwn) {
            const std::string mn = own;
            if (et == "Bool" && (mn == "key" || mn == "value" || mn == "kv" || mn == "pair" || mn == "CALL-ME")) continue;
            Value code; code.t = VT::Code; code.setCode(makePayload<Callable>());
            code.code()->ciM().name = mn; code.code()->ciM().isMethod = true; code.code()->ciM().pkg = et;
            code.code()->ciM().builtin = [mn](Interpreter& I, ValueList& a) -> Value {
                if (a.empty()) return Value::any();
                Value self = a[0]; ValueList rest(a.begin() + 1, a.end());
                return I.methodCall(self, mn, rest);
            };
            out.arr()->push_back(std::move(code));
        }
        if (!named("local")) {
            Value inherited = methodCall(Value::typeObj(base), "^methods", std::move(args));
            if (inherited.t == VT::Array && inherited.arr()) for (auto& c : *inherited.arr()) out.arr()->push_back(c);
        }
        return out;
    }
    // any other method question: Enumeration's and the value type's, which a MEMBER has
    if (member) return std::nullopt;
    const ValueList& ps = *tbl->arr();
    const Value* first = ps.empty() || ps[0].t != VT::Pair ? nullptr : enumMemberNamed(et, std::string(ps[0].s.str()));
    if (!first) return std::nullopt;
    return methodCall(*first, "^" + mm, std::move(args));
}

// The table of the enum a MEMBER belongs to — its declared enum's, found from
// here or by name, or a core enum's — for `.enums`, `.succ` and `.pred`. A
// program's own `enum Endian` beside CORE's: the table that has the member.
const Value* Interpreter::enumTableOf(const Value& member) {
    const std::string type(member.enumType().str());
    auto has = [&](const Value* t) {
        if (t && t->arr()) for (auto& e : *t->arr()) if (e.t == VT::Pair && e.s.str() == member.enumName().str()) return true;
        return false;
    };
    const Value* own = tctx().cur ? tctx().cur->find(type) : nullptr;
    if (!own || own->t != VT::Array) {
        auto ep = enumPairs_.find(type);
        own = ep != enumPairs_.end() && ep->second.t == VT::Array ? &ep->second : nullptr;
    }
    const Value* core = coreEnumTable(type);
    return own && (!core || has(own)) ? own : core && has(core) ? core : own;
}
// …and the member of that enum with this key
const Value* Interpreter::enumMemberNamed(const std::string& type, const std::string& key) {
    if (Value* mv = tctx().cur ? tctx().cur->find(type + "::" + key) : nullptr) return mv;
    return coreEnumValueRef(type + "::" + key);
}

// `E::Member` where E is an enum this scope was GIVEN: a module's importer has
// the type object and the bare members, not a name for each `E::Member`, and
// the enum's own names are its module's. The type object lists its members.
bool enumMemberThrough(const std::string& name, Value& out) {
    const size_t at = name.rfind("::");
    if (at == std::string::npos || at == 0 || !g_revInterp || !g_revInterp->tctx().cur) return false;
    const Value* e = g_revInterp->tctx().cur->find(name.substr(0, at));
    if (!e || !isEnumTypeObject(*e)) return false;
    const std::string key = name.substr(at + 2), type = std::string(e->enumType().str());
    long long idx = 0;
    for (auto& p : *e->arr()) {
        if (p.t != VT::Pair || p.s.str() != key) { idx++; continue; }
        if (const Value* m = g_revInterp->enumMemberNamed(type, key)) { out = *m; return true; }
        const Value val = p.pairVal() ? *p.pairVal() : Value::integer(idx);
        if (val.t == VT::Int && val.big()) { out = val; out.setEnumName(key); }
        else out = Value::enumVal(key, val.t == VT::Int ? val.toInt() : idx);
        if (val.t != VT::Int) out.setPairVal(makePayload<Value>(val));   // (as declareEnum makes it)
        out.setEnumType(type);
        return true;
    }
    return false;
}

// A method on an enum's TYPE OBJECT that is not Enumeration's own (`.keys`,
// `.pairs`, `.pick`… read the members, in MethodCallPart2.cpp): it is Any's
// on a type object, as in Rakudo. Empty when the method is not one of these.
std::optional<Value> Interpreter::enumTypeObjectMethod(const Value& inv, const std::string& m, ValueList& args) {
    const std::string tn = inv.enumType().str();
    // it renders as the TYPE it is: `day.gist` is (day), `.raku` day, and `.Str`
    // the empty string with the uninitialized warning any type object gives
    if (m == "gist") return Value::str(inv.gist());   // by its short name: `B::Idx` is (Idx)
    if (m == "raku" || m == "perl") return Value::str(tn);
    if (m == "Str" || m == "Stringy") { warnUninitStr(inv); return Value::str(""); }
    // an undefined value is False
    if (m == "Bool" || m == "so") return Value::boolean(false);
    if (m == "not") return Value::boolean(true);
    // Mu.Numeric warns and answers `self.new`, which an enum refuses
    // (X::Constructor::BadType); .Num and .Rat want an instance of its value type
    if (m == "Numeric" || m == "Int" || m == "Real") {
        warnUninitNum(inv);
        return methodCall(inv, "new", ValueList{});
    }
    if (m == "Num" || m == "Rat") {
        const std::string vt = enumBaseType(tn);
        throwTypedV("X::Parameter::InvalidConcreteness",
            {{"expected", Value::typeObj(vt)}, {"got", inv}, {"routine", Value::str(m)},
             {"param", Value::str("self")}, {"should-be-concrete", Value::boolean(true)},
             {"param-is-invocant", Value::boolean(true)}},
            "Invocant of method '" + m + "' must be an object instance of type '" + vt +
            "', not a type object of type '" + tn + "'. Did you forget a '.new'?");
    }
    // its pair list is no Array to change: the members stay what was declared
    if (m == "push" || m == "append" || m == "unshift" || m == "prepend" || m == "ASSIGN-POS")
        throwTypedV("X::Assignment::RO", {{"value", inv}, {"typename", Value::str(tn)}},
                    "Cannot modify an immutable '" + tn + "' type object");
    if (m == "pop" || m == "shift" || m == "splice")
        throwTypedV("X::Method::NotFound",
                    {{"typename", Value::str(tn)}, {"method", Value::str(m)}, {"invocant", inv}},
                    "No such method '" + m + "' for invocant of type '" + tn + "'");
    if (m == "tree") return inv;
    // As a LIST it is the one item it is: `.elems` is 1, `.map` calls once,
    // `.head` is the type object, `.join` is "" with the warning
    static const std::set<std::string> kListView = {
        "elems", "end", "list", "List", "Array", "Seq", "Slip", "cache", "flat", "eager",
        "head", "tail", "first", "map", "grep", "sort", "reverse", "unique", "squish",
        "join", "fmt", "Set", "Bag", "Mix", "SetHash", "BagHash", "MixHash", "classify",
        "categorize", "combinations", "permutations", "deepmap", "duckmap", "nodemap",
        "skip", "AT-POS"};
    if (!kListView.count(m)) return std::nullopt;
    Value one = Value::array(); one.isList = true;
    Value item = inv; item.itemized = true;
    one.arr()->push_back(std::move(item));
    return methodCall(one, m, std::move(args));
}

// enum-type coercion: `Color(1)` -> the enum value whose number is 1. `ty` is
// the type object, written by name (evalCall) or held in a variable or a
// container and invoked (`my %h = x => Color; %h<x>(1)`, callNonCode).
Value Interpreter::enumCoerce(const Value& ty, const Value& a) {
    // a MEMBER of this enum coerces to itself
    if (!a.enumName().empty() && a.enumType() == ty.enumType()) return a;
    // …and a value with the enum MIXED IN (`'Today' but day(Tue)`)
    // coerces to its mixed member: the mixin is a method named after
    // the type (roast S12-enums/pseudo-functional's `day($x)`)
    if (a.t == VT::Object || a.t == VT::Str) {
        try {
            ValueList none;
            Value m2 = methodCall(a, std::string(ty.enumType().str()), none);
            if (!m2.enumName().empty() && m2.enumType() == ty.enumType()) return m2;
        } catch (RakuError&) {}
    }
    long long want = a.toInt();
    // a member of ANOTHER enum is no value of this one, whatever its
    // number: `Direction(2 <=> 3)` is Less, which Direction lacks
    const bool foreignMember = !a.enumName().empty() && !a.enumType().empty() && a.enumType() != ty.enumType();
    // A member is found by its VALUE, compared as that value is: a
    // Str-valued enum (`enum S (Strict => "Strict", Lax => "Lax")`) is
    // looked up by string, so `S("Lax")` is Lax — reducing both sides
    // to integers made every Str value 0 and answered the first member.
    if (ty.arr() && !foreignMember) for (auto& pr : *ty.arr()) {
        if (pr.t != VT::Pair || !pr.pairVal()) continue;
        const Value& pv = *pr.pairVal();
        const bool hit = pv.t == VT::Int ? pv.toInt() == want : pv.toStr() == a.toStr();
        if (!hit) continue;
        if (Value* mv = tctx().cur->find(std::string(ty.enumType().str()) + "::" + pr.s)) return *mv;
        Value ev = Value::enumVal(pr.s, want); ev.setEnumType(ty.enumType()); return ev;
    }
    // no member with that value → a FAILURE, as Rakudo's X::Enum::NoValue:
    // it lives until used, and assigning it into an attribute detonates
    // (Date::Event's `dies-ok { .new(:Etype(300)) }`)
    Value f = rakuppNewFailure();
    const std::string msg = "No value '" + a.toStr() + "' found in enum " + std::string(ty.enumType().str());
    // (the exception carries what was asked: `.type` the enum, `.value`
    // the argument — `Direction(Less)` names Direction and Less)
    Value type = ty; type.itemized = false;
    (*f.hash())["exception"] = makeTypedEx("X::Enum::NoValue", {{"type", type}, {"value", a}}, msg);
    (*f.hash())["message"] = Value::str(msg);
    return f;
}

// The repetition count of `xx`. `*` and `+Inf` are legitimate — they ask for an
// endless list — but `NaN` and `-Inf` are not counts at all, and Rakudo refuses
// them with the same X::Numeric::CannotConvert that `Int(NaN)` gives.
void rtXxCountCheck(const Value& v) {
    if (v.t != VT::Num) return;
    if (std::isnan(v.n) || (std::isinf(v.n) && v.n < 0))
        throw RakuError{Value::typeObj("X::Numeric::CannotConvert"),
                        "Cannot convert " + v.toStr() + " to Int"};
}
long long rtXxCount(const Value& v) { return strictInt(v); }
bool rtXxBuildsOnDemand(const Value& count, long long n) { return count.big() || n > kXxEagerMax; }
// A `xx` of a VALUE whose count is past the build cap, generated as it is
// read with its length recorded. `callable` calls the value once per element
// (Rakudo's `(&x, $n)` candidate); otherwise the value itself repeats. The
// interpreter's value path and compiled code (whose left side is then a plain
// value: Codegen.cpp) both come here, so the two answer alike.
Value rtXxOnDemand(const Value& src, const Value& count, bool callable) {
    const bool big = count.big() != nullptr;
    const long long n = big ? -1 : rtXxCount(count);
    auto one = [callable](const Value& v) {
        return callable && g_cbInterp ? g_cbInterp->callCallable(v, ValueList{}) : v;
    };
    Value a = Value::seq();
    auto st = std::make_shared<LazySeqState>();
    st->dropsRead = true;   // never keep what was read (#263)
    xxCountLaziness(*st, big, n);
    st->hasCount = true; st->countVal = big ? count : Value::integer(n);
    auto left = std::make_shared<long long>(n);   // -1: effectively unbounded
    st->appendNext = [src, one, left](ValueList& cache) -> bool {
        if (*left == 0) return false;
        if (*left > 0) --*left;
        size_t before = cache.size();
        rtXxAppend(cache, one(src));
        if (cache.size() == before) cache.push_back(Value::nil()); // empty slip: one Nil per repetition
        return true;
    };
    if (n != 0) { if (*left > 0) --*left; rtXxAppend(*a.arr(), one(src));
                  if (a.arr()->empty()) a.arr()->push_back(Value::nil()); }
    a.extM() = st;
    return a;
}
// Is `op` the reverse metaop over a WORD base — `Rcmp`, `Rdiv`, `Rmin`? The
// symbolic forms are recognised by the non-alphanumeric character after the R,
// but a word base is alphanumeric and would make every identifier starting with
// R (Range, Rat…) look like one, so the bases are listed rather than guessed.
bool reverseWordOp(const std::string& op) {
    static const std::set<std::string> bases = {
        "cmp", "leg", "eqv", "eq", "ne", "lt", "gt", "le", "ge", "before", "after",
        "unicmp", "coll", "div", "mod", "gcd", "lcm", "min", "max", "minmax", "x", "xx",
        "and", "or", "xor", "andthen", "orelse", "notandthen", "o"};
    // the Rs STACK: `RRxx` is a real (if pointless) spelling, and each one
    // reverses again — so count the run rather than looking at just the first
    size_t i = 0; while (i < op.size() && op[i] == 'R') i++;
    if (i == 0 || i >= op.size()) return false;
    // A SYMBOLIC base after two or more Rs (`RR-`, `RRR+`) is a reverse metaop
    // too; the one-R symbolic form is recognised by its own test at each call
    // site, which looks only at the character after the R.
    if (!ascii::isalnum((unsigned char)op[i])) return i >= 2;
    // …and the R over a zip or a cross (rakudo#6128): `RZ`, `RX~`, `RZ+`, `RZcmp`
    if (op[i] == 'Z' || op[i] == 'X') {
        size_t j = i; while (j < op.size() && (op[j] == 'Z' || op[j] == 'X')) j++;
        return j == op.size() || !ascii::isalnum((unsigned char)op[j]) || bases.count(op.substr(j)) > 0;
    }
    return bases.count(op.substr(i)) > 0;
}

// In-place `*=` on a BigInt accumulator. Every guard here is a field that
// `dst = Value::bigint(...)` would have RESET and an in-place mutation would
// instead preserve: an enum identity, a native width, a readonly binding, an
// itemized/Buf tag, a payload slot, or any other cold-block member. Sole
// ownership is two counts, not one — one Value pointing at this cold block, and
// one cold block pointing at this magnitude — because ValueExt is copy-on-write,
// so a shared block hands the same BigInt to a Value that never asked to be
// changed.
bool rtMulAssignBig(Value& dst, const Value& r) {
    // NOT while worker threads are live. `dst = applyArith(...)` already races
    // there — a torn Value copy — but writing over the magnitude is strictly
    // worse: growing it reallocates, so a racing reader that already loaded
    // mag.data() reads freed memory rather than a stale-but-valid limb, and
    // use_count() is itself a check a sibling thread can invalidate before the
    // write. Same predicate ParStripe engages on, for the same reason.
    if (g_cbInterp && g_cbInterp->parallelMode_ &&
        g_cbInterp->liveWorkers_.load(std::memory_order_relaxed) > 0) return false;
    // Sole owner in BOTH dimensions, and each catches a real aliasing shape the
    // other misses. A copy of the Value shares the cold block, so `x.big` stays
    // at one use while two Values plainly reach the magnitude; and a Range built
    // over a big endpoint aliases the SAME shared_ptr<BigInt> into a different
    // cold block (`r.bigM() = to.big()`), so the block can be unshared while the
    // magnitude is not.
    if (dst.x_.use_count() != 1) return false;
    ValueExt& x = *dst.x_;
    if (!x.big || x.big.use_count() != 1) return false;
    if (!dst.enumName().empty() || !dst.enumType().empty() || !dst.hashKind.empty() ||
        dst.itemized || dst.readonly || dst.natBits() || dst.p_ || dst.isList ||
        dst.objKeyed || dst.namedArg)
        return false;
    if (x.pairKey || (x.cont && (x.cont->elemDefault || x.cont->ext || x.cont->shape || !x.cont->ofType.empty())))
        return false;
    const long long m = r.i;
    if (m == 0) { dst = Value::integer(0); return true; }
    // A multiplier past one limb needs the general schoolbook product; only the
    // one-limb case can be written back over the accumulator in a single pass.
    unsigned long long um = m < 0 ? (unsigned long long)(-(m + 1)) + 1ull : (unsigned long long)m;
    if (um >= BigInt::BASE) return false;
    BigInt& b = *x.big;
    b.mulLimbInPlace((uint32_t)um);
    if (m < 0) b.sign = -b.sign;
    // |b| only grew, so it cannot have fallen back inside a machine word — but
    // Value::bigint checks, so this checks too, and the two stay interchangeable.
    if (b.fitsLL()) dst = Value::integer(b.toLL());
    return true;
}
bool objMethodStrHook(const Value& v, const char* method, std::string& out) {
    // a Pod block (a tagged hash) gists as Rakudo's pod-gist, inside a list too
    // (`@pod.gist`, Pod::Load's suite)
    if (g_revInterp && v.t == VT::Hash && v.hashKind == "Pod" && v.hash() && std::strcmp(method, "gist") == 0) {
        try { out = g_revInterp->methodCall(v, "gist", ValueList{}).toStr(); }
        catch (...) { return false; }
        return true;
    }
    // a user class's TYPE OBJECT gists by the class's own method too
    if (g_revInterp && v.t == VT::Type && !v.s.empty() && std::strcmp(method, "gist") == 0) {
        auto ci = g_revInterp->classes_.find(v.s);
        if (ci == g_revInterp->classes_.end() || !ci->second || ci->second->isRole) return false;
        Value* m = ci->second->findMethod(method);
        if (!m || m->t != VT::Code || !m->code() || (m->code()->ci().builtin && !m->code()->ci().compiledMethod)) return false;
        static thread_local int tdepth = 0;
        if (tdepth > 8) return false;
        struct D { D() { tdepth++; } ~D() { tdepth--; } } d;
        ValueList none;
        try { out = g_revInterp->invokeMethod(*m, v, none).toStr(); }
        catch (...) { return false; }
        return true;
    }
    if (!g_revInterp || v.t != VT::Object || !v.obj() || !v.obj()->cls) return false;
    if (v.obj()->cls->delegates(method)) {   // (a `handles <gist>`)
        try { out = g_revInterp->strOf(g_revInterp->methodCall(v, method, ValueList{})); return true; }
        catch (...) { return false; }
    }
    // (a method `--exe` compiled is a builtin Code, and a user's: compiledMethod)
    Value* m = v.obj()->cls->findMethod(method);
    if (!m || m->t != VT::Code || !m->code() || (m->code()->ci().builtin && !m->code()->ci().compiledMethod)) return false;
    static thread_local int depth = 0;
    if (depth > 8) return false;
    struct D { D() { depth++; } ~D() { depth--; } } d;
    ValueList none;
    try { out = g_revInterp->invokeMethod(*m, v, none).toStr(); }
    catch (...) { return false; }
    return true;
}
static const bool g_objMethodStrInstalled = ((g_objMethodStr = &objMethodStrHook), true);
// `f o g` / `f ∘ g`: a callable computing f(g(…)). When f takes several
// arguments, g's result list is SLIPPED into it (`(* + *) o { $_ + 7, $_ * 6 }`
// — Rakudo's `f |g |args`); the composition takes what g takes (a 2-ary g maps
// two at a time) and returns what f returns.
Value composeCode(const Value& fV, const Value& gV) {
    Value code; code.t = VT::Code; code.setCode(makePayload<Callable>());
    bool slip = false;
    if (fV.t == VT::Code && g_revInterp) {
        ValueList none;
        try { slip = g_revInterp->methodCall(fV, "count", none).toNum() > 1; } catch (...) {}
    }
    code.code()->ciM().builtin = [fV, gV, slip](Interpreter& I, ValueList& a) -> Value {
        Value gr = I.callCallable(gV, a);
        if (slip && (gr.t == VT::Array || gr.t == VT::Range) && !gr.itemized)
            return I.callCallable(fV, gr.flatten());
        return I.callCallable(fV, ValueList{ gr });
    };
    if (gV.t == VT::Code && gV.code()) {
        code.code()->ciM().params = gV.code()->ci().params;
        code.code()->ciM().placeholders = gV.code()->ci().placeholders;
        if (gV.code()->ci().isWhateverCode && gV.code()->ci().whateverArity > 1)
            code.code()->ciM().whateverArity = gV.code()->ci().whateverArity;
    }
    if (fV.t == VT::Code && fV.code() && !fV.code()->cold().retType.empty()) code.code()->coldM().retType = fV.code()->cold().retType;
    return code;
}

// Whether a `where` expression reads only what its declaration scope gives
// it — so the Code it makes can be built once there instead of in a fresh
// scope holding `self`, the earlier parameters and `$_` at every check. A
// whitelist over node kinds: anything not named here (a regex, a symbolic
// reference, a declaration, a statement other than an expression) answers
// no. `inBlock` is true inside a block literal, which reads its variables
// when it runs and binds its own `$_`; outside one, only literals, `*`,
// type names and operators over them.
static bool whereReadsStatic(const Expr* e, const std::vector<Param>& sig, bool inBlock) {
    if (!e) return true;
    auto paramNamed = [&](const std::string& n) {
        for (auto& p : sig) {
            if (p.name == n || (!p.captureName.empty() && p.captureName == n)) return true;
            if (p.typeCapture && p.type == n) return true;
        }
        return false;
    };
    auto all = [&](const std::vector<ExprPtr>& v) {
        for (auto& x : v) if (!whereReadsStatic(x.get(), sig, inBlock)) return false;
        return true;
    };
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit:
        case NK::AllomorphLit: case NK::Whatever:
            return true;
        case NK::VarExpr: {
            // Outside a block literal a variable is read when the WhateverCode
            // is MADE (`* > $lim` keeps $lim's value then), so a Code built
            // once would keep a stale one: only a block reads it per call.
            if (!inBlock) return false;
            auto* v = static_cast<const VarExpr*>(e);
            const std::string& n = v->name;
            if (v->declare || n.size() < 2 || paramNamed(n)) return false;
            if (n[1] == '!' || n[1] == '.') return false;          // an attribute: self's
            return true;
        }
        case NK::NameTerm: {
            const std::string& n = static_cast<const NameTerm*>(e)->name;
            return n != "self" && !paramNamed(n) && n.rfind("::?", 0) != 0 && n.rfind("&?", 0) != 0;
        }
        case NK::Binary: { auto* b = static_cast<const Binary*>(e);
            // (a variable may hold a regex: its match is the call's, not the kept Code's scope's)
            if ((b->op == "~~" || b->op == "!~~") && b->rhs && b->rhs->kind == NK::VarExpr) return false;
            return whereReadsStatic(b->lhs.get(), sig, inBlock) && whereReadsStatic(b->rhs.get(), sig, inBlock); }
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(e);
            static const char* const kOk[] = {"-", "+", "!", "?", "~", "not", "so", "^", "+^", "~^", "?^", "++", "--"};
            bool ok = false;
            for (const char* k : kOk) if (u->op == k) { ok = true; break; }
            return ok && whereReadsStatic(u->operand.get(), sig, inBlock);
        }
        case NK::ChainExpr: return all(static_cast<const ChainExpr*>(e)->operands);
        case NK::Ternary: { auto* t = static_cast<const Ternary*>(e);
            return whereReadsStatic(t->cond.get(), sig, inBlock) && whereReadsStatic(t->then.get(), sig, inBlock) &&
                   whereReadsStatic(t->els.get(), sig, inBlock); }
        case NK::Range: { auto* r = static_cast<const RangeExpr*>(e);
            return whereReadsStatic(r->from.get(), sig, inBlock) && whereReadsStatic(r->to.get(), sig, inBlock); }
        case NK::Pair: { auto* p = static_cast<const PairExpr*>(e);
            return whereReadsStatic(p->keyExpr.get(), sig, inBlock) && whereReadsStatic(p->value.get(), sig, inBlock); }
        case NK::ListExpr: return all(static_cast<const ListExpr*>(e)->items);
        case NK::ArrayLit: return all(static_cast<const ArrayLit*>(e)->items);
        case NK::HashLit: return all(static_cast<const HashLit*>(e)->items);
        case NK::InterpStr: return all(static_cast<const InterpStr*>(e)->parts);
        case NK::Index: { auto* i = static_cast<const Index*>(e);
            return whereReadsStatic(i->base.get(), sig, inBlock) && whereReadsStatic(i->index.get(), sig, inBlock); }
        case NK::MethodCall: { auto* m = static_cast<const MethodCall*>(e);
            for (const char* k : {"match", "subst", "parse", "subparse", "ACCEPTS"}) if (m->method == k) return false;   // (so is theirs)
            return !m->methodExpr && (inBlock || m->inv) && whereReadsStatic(m->inv.get(), sig, inBlock) &&
                   all(m->args); }
        case NK::Call: {
            if (!inBlock) return false;   // (evaluated when the WhateverCode is made, as a variable is)
            auto* c = static_cast<const Call*>(e);
            static const char* const kNo[] = {"EVAL", "EVALFALLBACK", "callsame", "callwith", "nextsame",
                                              "nextwith", "samewith", "nextcallee", "lastcall", "callframe",
                                              "return", "temp", "let"};
            for (const char* k : kNo) if (c->name == k) return false;
            return whereReadsStatic(c->callee.get(), sig, inBlock) && all(c->args);
        }
        case NK::BlockExpr: {
            auto* b = static_cast<const BlockExpr*>(e);
            if (b->isSub || b->isMethodTerm || !b->phaser.empty()) return false;
            for (auto& bp : b->params)
                if (bp.defaultVal || bp.whereExpr || bp.subSig || bp.codeSig) return false;
            for (auto& st : b->body) {
                if (st->kind != NK::ExprStmt) return false;
                if (!whereReadsStatic(static_cast<const ExprStmt*>(st.get())->e.get(), sig, true)) return false;
            }
            return true;
        }
        default: return false;
    }
}

namespace {
// (cmp, lit, op: the `where` is `* OP <Int literal>`, a comparison whereQuick answers for a plain Int)
struct WhereCodeCache { const Env* scope; Value code; signed char cmp = 0; long long lit = 0; const std::string* op = nullptr; };
}
// `where * > 0`, `where * == 1`, `where 0 <= *`: the comparison as a number
// 1-6 (< <= > >= == !=, the argument on the left) and the literal, or 0.
static signed char whereCmpShape(const Expr* e, long long& lit, const std::string*& op) {
    if (!e || e->kind != NK::Binary) return 0;
    auto* b = static_cast<const Binary*>(e);
    static const char* const ops[] = {"<", "<=", ">", ">=", "==", "!="};
    static const signed char flipped[] = {3, 4, 1, 2, 5, 6};   // `0 < *` is `* > 0`
    signed char k = 0;
    for (int i = 0; i < 6; i++) if (b->op == ops[i]) k = (signed char)(i + 1);
    if (!k || !b->lhs || !b->rhs) return 0;
    auto star = [](const Expr* x) {
        return x->kind == NK::Whatever && !static_cast<const WhateverExpr*>(x)->hyper &&
               !static_cast<const WhateverExpr*>(x)->curryClosed;
    };
    auto intLit = [](const Expr* x) { return x->kind == NK::IntLit && static_cast<const IntLit*>(x)->big.empty(); };
    const bool left = star(b->lhs.get()) && intLit(b->rhs.get());
    if (!left && !(intLit(b->lhs.get()) && star(b->rhs.get()))) return 0;
    lit = static_cast<const IntLit*>(left ? b->rhs.get() : b->lhs.get())->v;
    op = &b->op;
    return left ? k : flipped[k - 1];
}
// What such a `where` says of `v`, for a plain machine Int: what the Code
// staticWhereCode built answers (its applyArith), without the call. -1 for any
// other `where` or value, or while an operator of that spelling may be shadowed.
int Interpreter::whereQuick(const Param& p, const Value& v) {
    auto* c = static_cast<const WhereCodeCache*>(p.whereCode.get());
    if (!c || !c->cmp || v.t != VT::Int || v.big() || !v.hashKind.empty() || !v.enumName().empty() ||
        !v.enumType().empty() || (g_lexShadowMask.load(std::memory_order_relaxed) && lexShadowPossible(*c->op)))
        return -1;
    switch (c->cmp) {
        case 1: return v.i < c->lit;
        case 2: return v.i <= c->lit;
        case 3: return v.i > c->lit;
        case 4: return v.i >= c->lit;
        case 5: return v.i == c->lit;
        default: return v.i != c->lit;
    }
}

// The Code a parameter's `where` makes, built once for the declaration scope
// `scope` and reused by every later check from it — or null, when the `where`
// reads something per call (whereReadsStatic), does not make a Code, or was
// built for another scope (a candidate recreated by its enclosing routine).
// Built in a scope of its own under `scope`, so the Code closes over nothing a
// call supplies; the cache keeps that scope, and so `scope`, alive.
const Value* Interpreter::staticWhereCode(const Param& p, const std::vector<Param>& sig,
                                          const std::shared_ptr<Env>& scope) {
    signed char st = p.whereStatic;
    if (st < 0) p.whereStatic = st = whereReadsStatic(p.whereExpr.get(), sig, false) ? 1 : 0;
    if (st == 0 || !scope) return nullptr;
    if (auto* c = static_cast<const WhereCodeCache*>(p.whereCode.get()))
        return c->scope == scope.get() ? &c->code : nullptr;
    auto env = makeSlabShared<Env>();
    env->parent = scope;
    auto saved = tctx().cur; tctx().cur = env;
    Value cv;
    try { cv = eval(p.whereExpr.get()); } catch (...) { tctx().cur = saved; p.whereStatic = 0; return nullptr; }
    tctx().cur = saved;
    if (!(cv.t == VT::Code && cv.code() && (cv.code()->ci().isWhateverCode || cv.code()->ci().isBlock))) {
        p.whereStatic = 0;
        return nullptr;
    }
    auto* mine = new WhereCodeCache{scope.get(), std::move(cv)};
    // (a WhateverCode with no operator captured where it was written: whateverInfixCurry)
    if (mine->code.code()->ci().isWhateverCode) {
        mine->cmp = whereCmpShape(p.whereExpr.get(), mine->lit, mine->op);
        if (mine->cmp && g_lexInfixLookup && g_lexInfixLookup(*mine->op)) mine->cmp = 0;
    }
    auto* won = static_cast<const WhereCodeCache*>(p.whereCode.publish(mine));
    if (won != mine) delete mine;
    return won->scope == scope.get() ? &won->code : nullptr;
}

// callPlainMethod's question of a parameter no dispatch has judged: no
// `where` on it, or one whereQuick passes for this argument. Anything else —
// a `where` that fails, or one that has to be called — is the full binder's.
bool Interpreter::plainWherePasses(const Callable& c, const Param& p, const Value& arg, ExecContext& tcx) {
    if (!p.whereExpr) return !p.hadWhere;
    return staticWhereCode(p, *c.ci().params, c.closure ? c.closure : tcx.cur) && whereQuick(p, arg) == 1;
}

// --- the multi-dispatch cache (INTERP-SPEED-PLAN tier 1, item 4) ------------
// A dispatcher remembers the argument shape of one dispatch and the candidate
// that won it, and a later call with the same shape goes straight to that
// candidate. Sound only where the winner cannot depend on anything but the
// shape, so both sides are narrow:
//   the arguments — each a plain Int, Num or Str (no tag, enum, allomorph or
//   native), an instance of a class or its type object, keyed by its kind and its ClassInfo;
//   (a named one by the parameter name it is too: dispatchNameIndex);
//   the candidates — every parameter a `$` typed by a name whose
//   match depends only on that key (an unconstrained one, a core numeric or
//   string type, a user class), with no `where`, literal, coercion, capture,
//   sub-signature, default (of a positional), `is rw` or native type.
// The entry is published once and names its candidate by index; it is good
// while the candidate count and the symbol generation are what they were.
// A sub's entry may instead say that NO candidate takes the shape (kNoCandidate),
// so the dispatch goes straight to its fallback, the built-in an operator or a
// routine name has: Math::NumberTheory's six `infix:<gcd>` candidates, none
// for two Ints, were all scored at every `$_ gcd $n` before the built-in
// answered, ~11,000 instructions a call. The fallback itself still runs.
//
// A candidate may also carry a `where` on a positional, or be one for a literal
// (`multi f(0)`, which is `Int $ where 0`) (WHERE-AWARE entries):
// then the winner depends on the values, but only through the outcomes of
// those `where`s. The entry knows which candidates match the shape at all, and
// keeps a table from the outcomes to the winner; a call evaluates the
// candidates' `where`s (each candidate up to its first failure, as scoring
// does), and an outcome the table has not seen runs the full dispatch with the
// outcomes given to it (nothing is evaluated twice), which fills the slot.
extern std::atomic<uint64_t> g_symbolGen;
namespace {
constexpr int kWhereMaxCand = 8;    // candidates a where-aware entry covers
constexpr int kWhereMaxBits = 6;    // `where`s and literals in all: the table has 1 << this slots
constexpr uint32_t kNoCandidate = UINT32_MAX;   // DispatchCacheEntry::best: the fallback answers
// A dispatcher's cache is a list of these, newest first: one per argument
// shape, published whole and never changed after but for `win`. A shape is
// cached once per symbol generation; past kMaxShapes current entries, or
// kMaxEntries in all (stale ones included), nothing more is added.
constexpr int kMaxShapes = 8;
constexpr int kMaxEntries = 16;
struct DispatchCacheEntry {
    const DispatchCacheEntry* next = nullptr;
    uint64_t gen; uint32_t ncand; uint32_t nkey; uint32_t best; uint64_t key[8];
    // where-aware (nwhere > 0): per candidate, its first outcome bit and how
    // many it has; which candidates match the shape; per outcome pattern, the
    // winner (-1: not known yet)
    uint8_t nwhere = 0;
    uint8_t woff[kWhereMaxCand] = {}, wcnt[kWhereMaxCand] = {};
    uint8_t relevant = 0;
    mutable std::atomic<int8_t> win[1 << kWhereMaxBits];   // filled after the entry is published
    DispatchCacheEntry() { for (auto& w : win) w.store(-1, std::memory_order_relaxed); }
};
// One argument's key: its kind (and definedness), and its class. False when
// its match may depend on more than that.
inline bool dispatchArgKey(const Value& v, uint64_t& k0, uint64_t& k1) {
    if (!v.hashKind.empty() || !v.enumName().empty() || !v.enumType().empty()) return false;
    switch (v.t) {
        case VT::Int: case VT::Num: case VT::Str:
            if (v.isAllomorph()) return false;
            // a native's width, sign and kind are part of its shape
            k0 = (uint64_t)v.t | (uint64_t)v.natBits() << 8 | (uint64_t)v.natSigned << 16 |
                 (uint64_t)v.natFloat << 17;
            k1 = 0;
            return true;
        case VT::Object:
            if (!v.obj() || !v.obj()->cls || v.obj()->hasBoxed) return false;
            k0 = (uint64_t)v.t; k1 = (uint64_t)(uintptr_t)v.obj()->cls.get(); return true;
        case VT::Type: {   // (a class's own type object: undefined, and matched by the class)
            const ClassInfo* ci = g_cbInterp ? g_cbInterp->classOfTypeObject(v) : nullptr;
            if (!ci) return false;
            k0 = (uint64_t)v.t; k1 = (uint64_t)(uintptr_t)ci; return true;
        }
        case VT::Bool: k0 = (uint64_t)v.t; k1 = 0; return true;
        // a Rat matches by its type alone, and a FatRat is one by a flag
        case VT::Rat:
            k0 = (uint64_t)v.t | (uint64_t)v.fatRat() << 18;
            k1 = 0;
            return true;
        default: return false;
    }
}
// Which of the names the candidates' named parameters answer to `n` is,
// counted through all of them from 1 (the names are scoreCandidate's: the key,
// the aliases, the variable's own); 0xffffffff for one that none has. A named
// argument counts in a dispatch by that and by its value's key alone.
inline uint64_t dispatchNameIndex(const Callable& c, std::string_view n) {
    uint64_t at = 0;
    for (auto& cand : c.cold().candidates) {
        const Callable* cc = cand.code();
        if (!cc || !cc->ci().params) continue;
        for (auto& p : *cc->ci().params) {
            if (!p.named) continue;
            if (++at; !p.namedKey.empty() && p.namedKey == n) return at;
            for (auto& ak : p.aliasKeys) if (++at; ak == n) return at;
            if (++at; (p.namedKey.empty() || p.aliasBoth) && p.name.size() > 1 && std::string_view(p.name).substr(1) == n) return at;
        }
    }
    return 0xffffffff;
}
inline bool dispatchKey(const Callable& c, const Value* self, const ValueList& as, uint64_t* key, uint32_t& n) {
    n = 0;
    if (as.size() + (self ? 1 : 0) > 4) return false;
    if (self && !dispatchArgKey(*self, key[0], key[1])) return false;
    if (self) n = 2;
    for (auto& a : as) {
        if (a.t == VT::Pair && a.namedArg) {
            // (a where-aware entry counts its arguments by position)
            if (c.ci().dispatchCacheable != 1 || !a.pairVal() || !dispatchArgKey(*a.pairVal(), key[n], key[n + 1])) return false;
            key[n] |= dispatchNameIndex(c, a.s) << 32;
        }
        else if (!dispatchArgKey(a, key[n], key[n + 1])) return false;
        n += 2;
    }
    return true;
}
}  // namespace

Callable::DispatchCacheSlot::~DispatchCacheSlot() {
    for (auto* e = static_cast<const DispatchCacheEntry*>(p.load(std::memory_order_relaxed)); e;) {
        const DispatchCacheEntry* nx = e->next;
        delete e;
        e = nx;
    }
}

// Whether every candidate's parameters are ones a cached answer can stand for:
// 1, or 2 when some carry a positional `where` (a where-aware entry), else 0.
template <typename Classes, typename Subsets>
static int dispatchCandidatesCacheable(const Callable& c, const Classes& classes, const Subsets& subsets) {
    int wheres = 0;
    bool named = false;
    // (`Rat`, `FatRat`, `Complex` and `Bool` too: no key's kind is one by value)
    static const std::set<std::string> kNominal = {"", "Any", "Mu", "Int", "Str", "Num", "Real",
                                                   "Numeric", "Cool", "Stringy", "Rat", "FatRat",
                                                   "Complex", "Bool"};
    for (auto& cand : c.cold().candidates) {
        const Callable* cc = cand.code();
        if (!cc) return false;
        if (cc->ci().isProto || cc->ci().isProtoBody) continue;
        if (!cc->ci().params || cc->ci().isDefaultCand || !cc->cold().wrappers.empty()) return 0;
        for (auto& p : *cc->ci().params) {
            if (p.slurpy && p.sigil == '%' && !p.whereExpr) continue;   // a method's implicit *%_
            if (p.slurpy || p.sigil != '$' || p.hadWhere ||
                p.subSig || p.codeSig || p.coerce || p.typeCapture || p.isRw || !p.shapeDims.empty())
                return 0;
            // a named one matches by its name and type, whatever it defaults to
            // (an attribute's, `:$!x`, has a name of its own rules)
            if (p.named) {
                if (p.whereExpr || p.litVal || p.name.size() < 2 || p.name[1] == '!' || p.name[1] == '.') return 0;
                named = true;
            }
            else if (p.defaultVal || p.optional) return 0;
            if (p.whereExpr || p.litVal) {
                if (p.invocant) return 0;
                wheres++;
                if (p.litVal) continue;   // (typed by its literal)
            }
            if (kNominal.count(p.type)) continue;
            auto it = classes.find(p.type);
            if (it == classes.end() || !it->second || it->second->isRole || subsets.count(p.type) ||
                p.type.find('[') != std::string::npos)
                return 0;
        }
    }
    if (!wheres) return 1;
    return !named && wheres <= kWhereMaxBits && c.cold().candidates.size() <= (size_t)kWhereMaxCand ? 2 : 0;
}

const Value* Interpreter::dispatchToBuiltin() {
    static const Value mark;   // compared by address, never called
    return &mark;
}

// The entry for this argument shape under the current symbol generation, or null
static const DispatchCacheEntry* dispatchCacheFind(const Callable& c, const uint64_t* key, uint32_t n) {
    const uint64_t gen = g_symbolGen.load(std::memory_order_relaxed);
    const size_t ncand = c.cold().candidates.size();
    for (auto* e = static_cast<const DispatchCacheEntry*>(c.dispatchCache.p.load(std::memory_order_acquire)); e; e = e->next) {
        if (e->gen != gen || e->ncand != ncand || e->nkey != n) continue;
        uint32_t k = 0;
        while (k < n && key[k] == e->key[k]) k++;
        if (k == n) return e;
    }
    return nullptr;
}

const Value* Interpreter::dispatchCacheLookup(Callable& c, const Value* self, const ValueList& as,
                                              uint32_t* pattern, bool builtinOk, const void** hit) {
    if (pattern) *pattern = UINT32_MAX;
    uint64_t key[8]; uint32_t n;
    if (!dispatchKey(c, self, as, key, n)) return nullptr;
    const DispatchCacheEntry* e = dispatchCacheFind(c, key, n);
    if (!e) return nullptr;
    if (hit) *hit = e;
    if (e->best == kNoCandidate) return builtinOk ? dispatchToBuiltin() : nullptr;
    if (!e->nwhere) return &c.cold().candidates[e->best];
    if (!pattern) return nullptr;
    // the outcomes of the matching candidates' `where`s, in declaration order
    uint32_t bits = 0;
    for (uint32_t ci = 0; ci < e->ncand; ci++) {
        if (!((e->relevant >> ci) & 1) || !e->wcnt[ci]) continue;
        const Value& cand = c.cold().candidates[ci];
        size_t i = 0;
        int k = 0;
        for (auto& p : *cand.code()->ci().params) {
            if (p.named || p.invocant || p.slurpy) continue;
            if (i >= as.size()) break;
            if (p.whereExpr || p.litVal) {
                if (!(p.litVal ? literalParamAccepts(p, as[i]) : paramWherePasses(cand, p, as[i], i, as, self))) break;
                bits |= 1u << (e->woff[ci] + k);
                k++;
            }
            i++;
        }
    }
    const int8_t w = e->win[bits].load(std::memory_order_relaxed);
    if (w >= 0) return &c.cold().candidates[(size_t)w];
    *pattern = bits;
    return nullptr;
}

bool Interpreter::dispatchWhereBits(const Callable& c, const Value* cand, uint32_t pattern, WhereAssume& out, const void* hit) {
    auto* e = static_cast<const DispatchCacheEntry*>(hit);
    if (!e || !e->nwhere || cand < c.cold().candidates.data() || cand >= c.cold().candidates.data() + e->ncand) return false;
    const size_t ci = (size_t)(cand - c.cold().candidates.data());
    out.next = 0;
    // a candidate that does not match the shape has no outcomes: assumed failed
    out.bits = ((e->relevant >> ci) & 1) ? (pattern >> e->woff[ci]) & ((1u << e->wcnt[ci]) - 1) : 0;
    return true;
}

void Interpreter::dispatchCacheRecord(Callable& c, uint32_t pattern, const Value* best, const void* hit) {
    auto* e = static_cast<const DispatchCacheEntry*>(hit);
    if (!e || !e->nwhere || pattern >= (1u << kWhereMaxBits) || !best ||
        best < c.cold().candidates.data() || best >= c.cold().candidates.data() + e->ncand)
        return;
    e->win[pattern].store((int8_t)(best - c.cold().candidates.data()), std::memory_order_relaxed);
}

int Interpreter::dispatchByShape(Callable& c) { return dispatchCandidatesCacheable(c, classes_, subsets_); }

void Interpreter::dispatchCacheStore(Callable& c, const Value* self, const ValueList& as, const Value* best) {
    const uint32_t ncand = (uint32_t)c.cold().candidates.size();
    if (c.ci().dispatchCacheable < 0 || c.ci().dispatchCacheN != ncand) {
        c.ci().dispatchCacheable = (signed char)dispatchCandidatesCacheable(c, classes_, subsets_);
        c.ci().dispatchCacheN = ncand;
    }
    if (c.ci().dispatchCacheable != 1 && c.ci().dispatchCacheable != 2) return;
    // no candidate: only where no `where` could have decided it
    if (!best && c.ci().dispatchCacheable != 1) return;
    uint64_t key[8]; uint32_t nkey;
    if (!dispatchKey(c, self, as, key, nkey) ||
        (best && (best < c.cold().candidates.data() || best >= c.cold().candidates.data() + ncand)))
        return;
    // (this shape is there already, or the list is full)
    const uint64_t gen = g_symbolGen.load(std::memory_order_relaxed);
    const void* head = c.dispatchCache.p.load(std::memory_order_acquire);
    if (dispatchCacheFind(c, key, nkey)) return;
    int all = 0, current = 0;
    for (auto* x = static_cast<const DispatchCacheEntry*>(head); x; x = x->next) { all++; if (x->gen == gen) current++; }
    if (all >= kMaxEntries || current >= kMaxShapes) return;
    auto* e = new DispatchCacheEntry;
    std::memcpy(e->key, key, sizeof key);
    e->nkey = nkey;
    e->gen = gen;
    e->ncand = ncand;
    e->best = best ? (uint32_t)(best - c.cold().candidates.data()) : kNoCandidate;
    if (c.ci().dispatchCacheable == 2) {
        // which candidates match the shape (scored with every `where` assumed
        // to pass, which evaluates none), and each one's outcome bits
        uint8_t off = 0;
        for (uint32_t ci = 0; ci < ncand; ci++) {
            const Value& cand = c.cold().candidates[ci];
            const Callable* cc = cand.code();
            if (!cc || cc->ci().isProto || cc->ci().isProtoBody) continue;
            uint8_t nw = 0;
            for (auto& p : *cc->ci().params) if (p.whereExpr || p.litVal) nw++;
            WhereAssume all; all.bits = ~uint64_t(0);
            if (scoreCandidate(cand, as, nullptr, self, &all) < 0) continue;
            e->relevant |= (uint8_t)(1u << ci);
            e->woff[ci] = off; e->wcnt[ci] = nw;
            off = (uint8_t)(off + nw);
        }
        if (off == 0 || off > kWhereMaxBits) { delete e; return; }
        e->nwhere = off;
    }
    // prepended; another thread's entry published meanwhile wins, and this one
    // goes (a later dispatch of the shape stores it again)
    e->next = static_cast<const DispatchCacheEntry*>(head);
    const void* expected = head;
    if (!c.dispatchCache.p.compare_exchange_strong(expected, e, std::memory_order_release,
                                                    std::memory_order_relaxed))
        delete e;
}


// --- does a block read `@_`? ---------------------------------------------
// A block called with arguments got an `@_` of them on every call, though
// Rakudo gives one only to a block that mentions it. Whether this one can is
// decided once: a whitelist walk of the body, nested blocks included (one
// called with no arguments falls through to the enclosing `@_`), where any
// node it does not know — an EVAL, a symbolic reference, a regex or a
// substitution whose text names `@_`/`%_` — counts as reading it.
static bool exprMayReadAtArgs(const Expr* e);
static bool stmtsMayReadAtArgs(const std::vector<StmtPtr>& v);
static bool paramsMayReadAtArgs(const std::vector<Param>& ps) {
    for (auto& p : ps)
        if (exprMayReadAtArgs(p.defaultVal.get()) || exprMayReadAtArgs(p.whereExpr.get()) ||
            (p.subSig && paramsMayReadAtArgs(*p.subSig)))
            return true;
    return false;
}
static bool blockMayReadAtArgs(const Block* b) { return b && stmtsMayReadAtArgs(b->stmts); }
static bool textNamesAtArgs(const std::string& t) {
    return t.find("@_") != std::string::npos || t.find("%_") != std::string::npos;
}
static bool exprMayReadAtArgs(const Expr* e) {
    if (!e) return false;
    auto any = [](const std::vector<ExprPtr>& v) {
        for (auto& x : v) if (exprMayReadAtArgs(x.get())) return true;
        return false;
    };
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit: case NK::AllomorphLit:
        case NK::Whatever: case NK::NameTerm: case NK::SelfTerm:
            return false;
        case NK::VarExpr: {
            auto* v = static_cast<const VarExpr*>(e);
            if (v->name == "@_" || v->name == "%_") return true;
            return exprMayReadAtArgs(v->d().declDefault.get()) || exprMayReadAtArgs(v->d().declShape.get());
        }
        case NK::Binary: { auto* b = static_cast<const Binary*>(e);
            return exprMayReadAtArgs(b->lhs.get()) || exprMayReadAtArgs(b->rhs.get()); }
        case NK::Unary: return exprMayReadAtArgs(static_cast<const Unary*>(e)->operand.get());
        case NK::Assign: { auto* a = static_cast<const Assign*>(e);
            return exprMayReadAtArgs(a->target.get()) || exprMayReadAtArgs(a->value.get()); }
        case NK::Call: { auto* c = static_cast<const Call*>(e);
            if (c->name == "EVAL" || c->name == "EVALFALLBACK" || c->name == "evalbytes") return true;
            return exprMayReadAtArgs(c->callee.get()) || any(c->args); }
        case NK::MethodCall: { auto* m = static_cast<const MethodCall*>(e);
            if (m->method == "EVAL") return true;
            return exprMayReadAtArgs(m->inv.get()) || exprMayReadAtArgs(m->methodExpr.get()) || any(m->args); }
        case NK::Index: { auto* i = static_cast<const Index*>(e);
            return exprMayReadAtArgs(i->base.get()) || exprMayReadAtArgs(i->index.get()); }
        case NK::Ternary: { auto* t = static_cast<const Ternary*>(e);
            return exprMayReadAtArgs(t->cond.get()) || exprMayReadAtArgs(t->then.get()) ||
                   exprMayReadAtArgs(t->els.get()); }
        case NK::Range: { auto* r = static_cast<const RangeExpr*>(e);
            return exprMayReadAtArgs(r->from.get()) || exprMayReadAtArgs(r->to.get()); }
        case NK::Pair: { auto* p = static_cast<const PairExpr*>(e);
            return exprMayReadAtArgs(p->keyExpr.get()) || exprMayReadAtArgs(p->value.get()); }
        case NK::ListExpr: return any(static_cast<const ListExpr*>(e)->items);
        case NK::ArrayLit: return any(static_cast<const ArrayLit*>(e)->items);
        case NK::HashLit: return any(static_cast<const HashLit*>(e)->items);
        case NK::InterpStr: return any(static_cast<const InterpStr*>(e)->parts);
        case NK::ChainExpr: return any(static_cast<const ChainExpr*>(e)->operands);
        case NK::NqpOp: return any(static_cast<const NqpOp*>(e)->args);
        case NK::RegexLit: return textNamesAtArgs(static_cast<const RegexLit*>(e)->pattern);
        case NK::SubstLit: { auto* sl = static_cast<const SubstLit*>(e);
            return textNamesAtArgs(sl->pattern) || textNamesAtArgs(sl->repl); }
        case NK::BlockExpr: { auto* b = static_cast<const BlockExpr*>(e);
            return paramsMayReadAtArgs(b->params) || stmtsMayReadAtArgs(b->body); }
        default: return true;   // SymbolicRef and anything not listed
    }
}
static bool stmtMayReadAtArgs(const Stmt* s) {
    if (!s) return false;
    switch (s->kind) {
        case NK::ExprStmt: return exprMayReadAtArgs(static_cast<const ExprStmt*>(s)->e.get());
        case NK::ReturnStmt: return exprMayReadAtArgs(static_cast<const ReturnStmt*>(s)->value.get());
        case NK::Block: return blockMayReadAtArgs(static_cast<const Block*>(s));
        case NK::LastStmt: case NK::NextStmt: case NK::RedoStmt: case NK::EmptyStmt: return false;
        case NK::IfStmt: { auto* i = static_cast<const IfStmt*>(s);
            for (auto& br : i->branches)
                if (exprMayReadAtArgs(br.first.get()) || blockMayReadAtArgs(br.second.get())) return true;
            for (auto& bp : i->branchParams) if (paramsMayReadAtArgs(bp)) return true;
            return paramsMayReadAtArgs(i->elseParams) || blockMayReadAtArgs(i->elseBlock.get()); }
        case NK::WhileStmt: { auto* w = static_cast<const WhileStmt*>(s);
            return exprMayReadAtArgs(w->cond.get()) || paramsMayReadAtArgs(w->params) ||
                   blockMayReadAtArgs(w->body.get()); }
        case NK::RepeatStmt: { auto* r = static_cast<const RepeatStmt*>(s);
            return exprMayReadAtArgs(r->cond.get()) || blockMayReadAtArgs(r->body.get()); }
        case NK::ForStmt: { auto* f = static_cast<const ForStmt*>(s);
            return exprMayReadAtArgs(f->list.get()) || paramsMayReadAtArgs(f->params) ||
                   blockMayReadAtArgs(f->body.get()); }
        case NK::LoopStmt: { auto* l = static_cast<const LoopStmt*>(s);
            return exprMayReadAtArgs(l->init.get()) || exprMayReadAtArgs(l->cond.get()) ||
                   exprMayReadAtArgs(l->incr.get()) || blockMayReadAtArgs(l->body.get()); }
        case NK::GivenStmt: { auto* g = static_cast<const GivenStmt*>(s);
            return exprMayReadAtArgs(g->topic.get()) || paramsMayReadAtArgs(g->params) ||
                   paramsMayReadAtArgs(g->elseParams) || blockMayReadAtArgs(g->body.get()) ||
                   blockMayReadAtArgs(g->elseBody.get()); }
        case NK::WhenStmt: { auto* w = static_cast<const WhenStmt*>(s);
            return exprMayReadAtArgs(w->cond.get()) || blockMayReadAtArgs(w->body.get()); }
        default: return true;   // declarations, `use`, and anything not listed
    }
}
static bool stmtsMayReadAtArgs(const std::vector<StmtPtr>& v) {
    for (auto& s : v) if (stmtMayReadAtArgs(s.get())) return true;
    return false;
}
// `inv».&code` / `inv».$code`, the extra arguments riding along (`@a».&f(2)`
// calls f($_, 2)): the interpreter's MethodCall eval and compiled code's
// rtIndirectMethod both call it.
//
// Each leaf is the container it stands in, as the argument of `f(@a[0])` is:
// an `is rw`, `is raw` or `\x` parameter and a block's `$_` store into the
// element. Code that only reads its argument is handed the value (storesIntoArg),
// and so is any code whose list may hold containers that cannot be found.
Value Interpreter::hyperCodeCall(const Value& inv, const Value& mv, const ValueList& extra, bool allMode,
                                 Expr* invExpr, const std::vector<ExprPtr>* argExprs) {
    if (!inv.itemized) seqUse(inv, SeqUse::Iterate);   // a Seq is read once
    const bool places = storesIntoArg(mv, extra.size());
    if (places) forceLazy(inv);
    // The extra arguments ride along: `@a».&f(2)` calls f($_, 2).
    auto call = [&](const Value& el) {
        ValueList as; as.push_back(el);
        for (auto& x : extra) as.push_back(x);
        return callCallable(mv, as);
    };
    auto one = [&](const Value& el, const Value& place) {
        return places ? deproxy(callWithPlace(mv, el, place, extra, argExprs)) : call(el);
    };
    auto valueOf = [&](const Value& el) { return !places ? el : el.isCell() ? *el.cellS() : deproxy(el); };
    const Value fixed = Value::any();   // (the place of a value that is in no container, and Nil one that is not known)
    // …and the places the items of a slice or of a list of variables name,
    // which the list itself does not hold
    ValueList named;
    const bool known = places && placesAnswered(invExpr, inv, named), literal = known && immutableLoopSource(invExpr);
    auto placeAt = [&](const Value& src, size_t i) {
        if (!places) return fixed;
        if (&src == &inv && i < named.size()) return named[i];
        Value place = placeOfElem(src, i);
        if (place.t == VT::Any && !place.isCell() && !(&src == &inv ? known : literal)) place = Value::nil();
        return place;
    };
    // A NODAL routine answers about each NODE and does not
    // descend: `(<a b>, <c d e>)».&elems` is (2, 3), for the
    // built-in `&elems`, for List's own `elems` method object
    // and for a `sub … is nodal` alike. `.+`/`.*` hand back
    // each answer as the List of its one candidate.
    const bool nodalCode = mv.t == VT::Code && mv.code() &&
        (mv.code()->ci().isNodal || (mv.code()->ci().builtin && isNodalMethod(mv.code()->ci().name)));
    if (nodalCode && !(inv.t == VT::Hash && inv.hash())) {
        Value out = Value::array(); out.isList = true;
        const bool array = inv.t == VT::Array && inv.arr();
        const ValueList els = array ? *inv.arr() : inv.flatten();
        for (size_t i = 0; i < els.size(); i++) {
            Value r = one(valueOf(els[i]), array ? placeAt(inv, i) : fixed);
            if (allMode) { Value l = Value::array({r}); l.isList = true; r = std::move(l); }
            out.arr()->push_back(std::move(r));
        }
        return out;
    }
    // a callable hyper is Rakudo's deepmap, like a non-nodal
    // method: nested lists keep their shape with the LEAVES
    // mapped (`((1,2),(3,4))».&f`), an Array stays an Array,
    // and a Slip — in the source or returned — splices
    std::function<Value(const Value&)> deep, deepHash;
    auto plainHash = [](const Value& v) { return v.t == VT::Hash && v.hash() && v.hashKind.empty(); };
    deepHash = [&](const Value& h) {
        Value hout = Value::makeHash();
        auto leaf = [&](const std::string& key, const Value& held) {
            const Value v = valueOf(held);
            (*hout.hash())[key] = v.t == VT::Array && v.arr() ? deep(v) : plainHash(v) ? deepHash(v)
                                : one(v, places ? placeOfValue(h, key) : fixed);
        };
        if (!places) for (auto& kv : *h.hash()) leaf(kv.first, kv.second);
        else {   // (the code may add a key, or take one away)
            const ValueHash held = *h.hash();
            for (auto& kv : held) leaf(kv.first, kv.second);
        }
        return hout;
    };
    deep = [&](const Value& src) -> Value {
        Value out = Value::array();
        auto emit = [&](const Value& el, const Value& place) {
            bool nested = el.t == VT::Array && el.arr() && !isJunction(el);
            if (plainHash(el)) {
                out.arr()->push_back(deepHash(el));
                return;
            }
            Value r = nested ? deep(el) : one(el, place);
            if ((nested && el.s == "Slip") ||
                (r.t == VT::Array && r.arr() && r.s == "Slip")) {
                for (auto& x : *r.arr()) out.arr()->push_back(x);
                return;
            }
            out.arr()->push_back(std::move(r));
        };
        if (src.t == VT::Array && src.arr()) {
            if (!places) for (auto& el : *src.arr()) emit(el, fixed);
            else for (size_t i = 0; i < src.arr()->size(); i++) {   // (…and may grow or empty the array)
                const Value held = (*src.arr())[i];
                emit(valueOf(held), placeAt(src, i));
            }
        }
        else if (places && src.t == VT::Object && src.obj() && src.obj()->hasBoxed && selfContainer(src.obj()->boxed()) == '@') {
            const Value own = src.obj()->boxed();   // (`class C is Array`: the elements are its own)
            for (size_t i = 0; i < own.arr()->size(); i++) { const Value held = (*own.arr())[i]; emit(valueOf(held), placeOfElem(own, i)); }
        }
        // (anything else iterates: `(100 .. 103)».&prime`)
        else
            for (auto& el : src.flatten()) emit(el, fixed);
        out.isList = !(src.t == VT::Array && !src.isList);
        return out;
    };
    if (plainHash(inv)) return deepHash(inv);
    // …and a QuantHash maps its WEIGHTS, keeping its kind:
    // `$bag».&{ 3 }` is the same keys, each weighing 3
    if (inv.t == VT::Hash && inv.hash() && quantValueType(inv.hashKind.str()))
        return hyperQuantWeights(inv, [&](const Value& w, const std::string& key) { return one(w, places ? placeOfValue(inv, key) : fixed); });
    forceLazy(inv);
    return deep(inv);
}

// Whether the arity pre-check applies to a callable, and its bounds
// (CallInfo::arityShape): decided once, by the first call the program writes
// or the first time the lean lane asks (plainSubShape).
void decideArityShape(Callable& c) {
    {
        signed char applies = (c.ci().hadSig &&
            // a POINTY block has a real signature too: `-> { }(23)` and
            // `-> $x { }()` die when the caller invokes it directly
            !c.ci().isMethod && !c.ci().isProto && !c.ci().isMultiDispatcher &&
            !c.ci().isWhateverCode && !c.cold().isNative && (!c.ci().builtin || c.ci().programCode()) && !c.cold().hasPrimed &&
            (c.ci().placeholders.empty() || (c.ci().builtin && c.ci().params)) && !c.ci().usesArgs) ? 1 : 0; // `sub f { @_ }` slurps implicitly
        if (applies) {
            bool unbounded = false;
            int maxPos = 0, reqPos = 0;
            if (c.ci().params)
                for (auto& p : *c.ci().params) {
                    if (p.invocant || p.named) continue;
                    // `*%h` takes NAMED arguments only; `*$f` takes one positional
                    if (p.slurpy && p.sigil == '%') continue;
                    if (p.slurpy && p.sigil == '$' && !p.subSig) { maxPos++; continue; }
                    if (p.slurpy || p.sigil == '|') { unbounded = true; continue; }   // `\x` is one positional
                    // an @-positional historically absorbs capture-interpolated
                    // argument lists (foo(|$c) with sub foo(@arr) — roast-blessed),
                    // and the interpolation is invisible after flattening: treat it
                    // as unbounded for the too-many test (still required below)
                    if (p.sigil == '@') unbounded = true;
                    maxPos++;
                    if (!p.optional && !p.defaultVal && !p.litVal) reqPos++;
                }
            c.ci().arityMaxPos = maxPos; c.ci().arityReqPos = reqPos; c.ci().arityUnbounded = unbounded;
        }
        c.ci().arityShape = applies;
    }
}

// The arity a call's positionals must meet, Rakudo's errors when they do not
// (callCallableRaw, for a call the program writes): a signature's bounds, a
// pointy block's included (`-> { }(23)`, `-> $x { }()`), and a block or
// routine compiled natively by the same rule.
void Interpreter::checkCallArity(Callable& c, const ValueList& args, const std::vector<ExprPtr>* rwArgs,
                                 const std::string* writtenName) {
    if (c.ci().arityShape < 0) decideArityShape(c);
    if (c.ci().arityShape == 1) {
        const bool unbounded = c.ci().arityUnbounded;
        const int maxPos = c.ci().arityMaxPos, reqPos = c.ci().arityReqPos;
        // Pairs are ambiguous at this level (a quoted-key pair binds
        // positionally), so the too-many test counts only non-Pair positionals
        // and the too-few test credits every pair that is NOT a named argument —
        // reject only what can never fit. A named argument, including one a
        // flattened capture or `|$pair` contributed, binds to no positional and
        // is not credited: `sub f($a) {…}; f(|(a => 42))` used to bind nothing
        // and run with $a undefined where Rakudo reports too few positionals
        // (S02-literals/pairs.t, S02-types/capture.t).
        // A Pair the call site passed POSITIONALLY (`f("x" => 5)`, a quoted key)
        // is a positional like any other value, and one too many is refused
        // (Rakudo: "Too many positionals passed"); only a call through the
        // syntax (`writtenName`) can tell the two apart, so the others keep
        // the old leniency.
        int posStrict = 0, pairish = 0;
        for (auto& a : args) { if (isNamedArg(a)) continue; if (a.t == VT::Pair) pairish++; else posStrict++; }
        const int posCounted = writtenName && *writtenName == c.ci().name ? posStrict + pairish : posStrict;
        if (posStrict + pairish < reqPos || (!unbounded && posCounted > maxPos)) {
            std::string prof, sigt;
            for (auto& a : args) {
                if (isNamedArg(a)) continue;
                if (!prof.empty()) prof += ", ";
                prof += a.typeName();
            }
            if (c.ci().params)
                for (auto& p : *c.ci().params) {
                    if (p.invocant) continue;
                    if (!sigt.empty()) sigt += ", ";
                    sigt += (p.slurpy ? "*" : "") + std::string(p.named ? ":" : "") +
                            p.name + (p.optional && !p.named ? "?" : "");
                }
            // "Will never work" is what Rakudo says when the COMPILER can count
            // the arguments: a call that names the routine and flattens nothing.
            // Through a variable (`my &g = &f; g(…)`, `$block()`) or with a `|`
            // slip, or beside a named argument (`g(:a)`), only the run finds out, and
            // the run says how many it expected (Rakudo-checked wording, an X::AdHoc
            // — thrown as our X::Signature::ArityMismatch, which IS one and says more).
            bool slipped = std::any_of(args.begin(), args.end(), [](const Value& a) { return isNamedArg(a); });
            if (rwArgs)
                for (auto& ae : *rwArgs)
                    if (ae && ae->kind == NK::Unary && static_cast<const Unary*>(ae.get())->op == "|") { slipped = true; break; }
            if (!writtenName || *writtenName != c.ci().name || slipped) {
                const int got = posStrict + pairish;
                const bool few = got < reqPos;
                // (worded by the real slurpies: an `@` counted unbounded above only for the too-many test)
                bool unbounded = false;
                if (c.ci().params) for (auto& p : *c.ci().params) unbounded = unbounded || (!p.invocant && !p.named && (p.sigil == '|' || (p.slurpy && p.sigil != '%' && (p.sigil != '$' || p.subSig))));
                std::string expected;
                if (unbounded) expected = "at least " + std::to_string(reqPos) + " arguments";
                else if (reqPos == maxPos)
                    expected = std::to_string(reqPos) + (reqPos == 1 ? " argument" : " arguments");
                else expected = std::to_string(reqPos) + (maxPos == reqPos + 1 ? " or " : " to ") +
                                std::to_string(maxPos) + " arguments";
                throw RakuError{Value::typeObj("X::Signature::ArityMismatch"),
                    std::string(few ? "Too few" : "Too many") + " positionals passed; expected " + expected +
                    " but got " + (few && unbounded ? "only " : "") + std::to_string(few ? got : posCounted)};
            }
            {
                Value argTypes = Value::array(); argTypes.isList = true;
                for (auto& a : args) if (!isNamedArg(a)) argTypes.arr()->push_back(Value::str(a.typeName()));
                throwTypedV("X::TypeCheck::Argument",
                    {{"objname", Value::str(c.ci().name)}, {"signature", Value::str("(" + sigt + ")")},
                     {"arguments", argTypes}},
                    "Calling " + c.ci().name + "(" + prof + ") will never work with "
                    "declared signature (" + sigt + ")");
            }
        }
        // A LITERAL argument whose type can never satisfy the parameter's core
        // nominal type is Rakudo's compile-time X::TypeCheck::Argument
        // ("Calling f(Str) will never work"), not a binding failure: the call
        // site alone decides it. Only the plain one-to-one shape is judged —
        // no named or flattened arguments — and only an unadorned core type.
        // (…and only a call that NAMES the routine: through a variable —
        // `my &h = -> Int $n {…}; h('nope')` — the compiler cannot know, and the
        // run fails BINDING, X::TypeCheck::Binding::Parameter, as in Rakudo)
        if (rwArgs && rwArgs->size() == args.size() && c.ci().params &&
            writtenName && !c.ci().name.empty() && *writtenName == c.ci().name) {
            static const std::set<std::string> kCore = {"Int", "Str", "Num", "Rat", "Complex", "Bool"};
            size_t i = 0;
            bool bad = false;
            for (auto& p : *c.ci().params) {
                if (p.invocant || p.named) continue;
                if (p.slurpy || p.sigil != '$' || i >= args.size()) break;
                const Expr* ae = (*rwArgs)[i].get();
                const Value& av = args[i++];
                if (!ae || isNamedArg(av)) break;
                const bool lit = ae->kind == NK::StrLit || ae->kind == NK::InterpStr || ae->kind == NK::IntLit ||
                                 (ae->kind == NK::NumLit && !static_cast<const NumLit*>(ae)->imaginary);
                // (a parameter with a DEFAULT is left to binding: Rakudo's
                // `sub h(Int $ = 5)` called h("x") fails at run time)
                if (lit && kCore.count(p.type) && !p.coerce && !p.whereExpr && !p.hadWhere && !p.defaultVal &&
                    !p.subSig && !p.typeCapture && !rtTypeMatch(av, p.type)) { bad = true; break; }
            }
            if (bad) {
                std::string prof, sigt;
                for (auto& a : args) { if (!prof.empty()) prof += ", "; prof += a.typeName(); }
                for (auto& p : *c.ci().params) {
                    if (p.invocant) continue;
                    if (!sigt.empty()) sigt += ", ";
                    sigt += p.type.empty() ? p.name : p.name.empty() ? p.type : p.type + " " + p.name;
                }
                Value argTypes = Value::array(); argTypes.isList = true;
                for (auto& a : args) argTypes.arr()->push_back(Value::str(a.typeName()));
                throwTypedV("X::TypeCheck::Argument",
                    {{"objname", Value::str(c.ci().name)}, {"signature", Value::str("(" + sigt + ")")},
                     {"arguments", argTypes}, {"protoguilt", Value::boolean(c.ci().isMultiDispatcher)}},
                    "Calling " + c.ci().name + "(" + prof + ") will never work with "
                    "declared signature (" + sigt + ")");
            }
        }
    }
}

// A named argument no parameter takes, unless a `*%` or `|` one does:
// "Unexpected named argument" (Rakudo). A proto's signature decides for its
// candidates; a natively compiled block or routine's for itself.
void Interpreter::refuseUnknownNamed(const std::vector<Param>* params, const ValueList& as) {
    if (std::none_of(as.begin(), as.end(), [](const Value& a) { return isNamedArg(a); })) return;   // (the usual call)
    std::set<std::string> keys;
    if (params)
        for (auto& p : *params) {
            if (p.takesAnyNamed()) return;
            if (!p.named) continue;
            if (!p.namedKey.empty()) keys.insert(p.namedKey);
            else if (p.name.size() > 1) keys.insert(p.name.substr(1));
            if (p.aliasBoth && p.name.size() > 1) keys.insert(p.name.substr(1));
            for (auto& k : p.aliasKeys) keys.insert(k);
        }
    for (auto& a : as)
        if (isNamedArg(a) && !keys.count(a.s.copyText()))
            throw RakuError{Value::typeObj("X::AdHoc"), "Unexpected named argument '" + a.s + "' passed"};
}

bool Interpreter::blockTakesAtArgs(Callable& c) {
    signed char v = c.ci().blockAtArgs;
    if (v < 0) {
        v = (!c.ci().isBlock || !c.ci().body || stmtsMayReadAtArgs(*c.ci().body) ||
             (c.ci().params && paramsMayReadAtArgs(*c.ci().params))) ? 1 : 0;
        c.ci().blockAtArgs = v;
    }
    return v != 0;
}

// --- does a body reach its `state` frame? ----------------------------------
// Every Callable made a `state` Env on its first call, between its closure and
// each call's frame: where its `state` variables, `once`'s cache, a flip-flop's
// state and its phasers' closure live. A body with none of them paid for it
// anyway — a closure made per iteration (`try { }`, a `.map({ … })` inside a
// loop) once per iteration, and a kept closure that had run carried it: 192
// bytes. Whether a body can reach it is decided once, by a whitelist walk like
// the `@_` one above, nested blocks included. Anything it does not know counts
// as reaching it: a declaration, an EVAL, a regex with a code block, a phaser,
// and a pseudo-package name (`OUTER::` steps through the chain, and the `state`
// frame is one of its links).
//
// InPlace asks the same walk a second question: can a `try`, `do` or `quietly`
// block run where it stands instead of being called (runsInPlace)? On top of a state frame, that
// rules out what only the call gives a block: `@_`/`%_`, a placeholder, `&?BLOCK`
// and the other `?` names, `temp`/`let` (restored at the call's exit), `fail`
// and `leave` (answered by it), a `when`/`default` (whose match ends the block,
// not the `given` around it), callframe and the redispatchers.
template <bool InPlace> static bool exprMayUseState(const Expr* e);
template <bool InPlace> static bool stmtsMayUseState(const std::vector<StmtPtr>& v);
template <bool InPlace> static bool paramsMayUseState(const std::vector<Param>& ps) {
    for (auto& p : ps)
        if (exprMayUseState<InPlace>(p.defaultVal.get()) || exprMayUseState<InPlace>(p.whereExpr.get()) ||
            (p.subSig && paramsMayUseState<InPlace>(*p.subSig)))
            return true;
    return false;
}
template <bool InPlace> static bool blockMayUseState(const Block* b) {
    return b && (!b->phaser.empty() || b->isCatch || stmtsMayUseState<InPlace>(b->stmts));
}
static bool textMayRunCode(const std::string& t) {
    return t.find('{') != std::string::npos || t.find("state") != std::string::npos;
}
static bool nameIsPseudo(const std::string& n) {
    for (const char* p : {"MY::", "OUR::", "OUTER", "CALLER", "LEXICAL", "UNIT::", "SETTING", "DYNAMIC", "CLIENT"})
        if (n.find(p) != std::string::npos) return true;
    return false;
}
static bool callNeedsOwnCall(const std::string& n) {
    for (const char* p : {"temp", "let", "fail", "leave", "callframe", "nextsame", "callsame", "nextwith", "callwith",
                          "samewith", "nextcallee", "lastcall", "succeed", "proceed"})
        if (n == p) return true;
    // (what the parser makes of `OUTER::<$x>`, `MY::<$x>:exists`, `OUTER::.keys` and `CLIENT::<…>`: each counts
    // scopes outward from the one it runs in, so a block that says one keeps the scope it would count from)
    return n.compare(0, 6, "__sym-") == 0 || n == "__pseudo-stash" || n == "__client-lookup";
}
template <bool InPlace> static bool exprMayUseState(const Expr* e) {
    if (!e) return false;
    auto any = [](const std::vector<ExprPtr>& v) {
        for (auto& x : v) if (exprMayUseState<InPlace>(x.get())) return true;
        return false;
    };
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit: case NK::AllomorphLit:
        case NK::Whatever: case NK::SelfTerm:
            return false;
        case NK::NameTerm: return nameIsPseudo(static_cast<const NameTerm*>(e)->name);
        case NK::VarExpr: {
            auto* v = static_cast<const VarExpr*>(e);
            if (v->viaPseudoPkg || v->pkgSymbol || nameIsPseudo(v->name)) return true;
            if (v->declare && v->d().declScope == "state") return true;
            if (InPlace && (v->name == "@_" || v->name == "%_" ||
                            (v->name.size() > 1 && (v->name[1] == '^' || v->name[1] == ':' || v->name[1] == '?'))))
                return true;
            return exprMayUseState<InPlace>(v->d().declDefault.get()) || exprMayUseState<InPlace>(v->d().declShape.get());
        }
        case NK::Binary: { auto* b = static_cast<const Binary*>(e);
            if (b->op.find("ff") != std::string::npos) return true;   // a flip-flop
            return exprMayUseState<InPlace>(b->lhs.get()) || exprMayUseState<InPlace>(b->rhs.get()); }
        case NK::Unary: { auto* u = static_cast<const Unary*>(e);
            if (u->op == "once") return true;
            return exprMayUseState<InPlace>(u->operand.get()); }
        case NK::Assign: { auto* a = static_cast<const Assign*>(e);
            return exprMayUseState<InPlace>(a->target.get()) || exprMayUseState<InPlace>(a->value.get()); }
        case NK::Call: { auto* c = static_cast<const Call*>(e);
            if (c->name == "EVAL" || c->name == "EVALFALLBACK" || c->name == "evalbytes" ||
                c->name == "EVALFILE" || nameIsPseudo(c->name)) return true;
            if (InPlace && callNeedsOwnCall(c->name)) return true;
            return exprMayUseState<InPlace>(c->callee.get()) || any(c->args); }
        case NK::MethodCall: { auto* m = static_cast<const MethodCall*>(e);
            if (m->method == "EVAL") return true;
            return exprMayUseState<InPlace>(m->inv.get()) || exprMayUseState<InPlace>(m->methodExpr.get()) || any(m->args); }
        case NK::Index: { auto* i = static_cast<const Index*>(e);
            return exprMayUseState<InPlace>(i->base.get()) || exprMayUseState<InPlace>(i->index.get()); }
        case NK::Ternary: { auto* t = static_cast<const Ternary*>(e);
            return exprMayUseState<InPlace>(t->cond.get()) || exprMayUseState<InPlace>(t->then.get()) ||
                   exprMayUseState<InPlace>(t->els.get()); }
        case NK::Range: { auto* r = static_cast<const RangeExpr*>(e);
            return exprMayUseState<InPlace>(r->from.get()) || exprMayUseState<InPlace>(r->to.get()); }
        case NK::Pair: { auto* p = static_cast<const PairExpr*>(e);
            return exprMayUseState<InPlace>(p->keyExpr.get()) || exprMayUseState<InPlace>(p->value.get()); }
        case NK::ListExpr: return any(static_cast<const ListExpr*>(e)->items);
        case NK::ArrayLit: return any(static_cast<const ArrayLit*>(e)->items);
        case NK::HashLit: return any(static_cast<const HashLit*>(e)->items);
        case NK::InterpStr: return any(static_cast<const InterpStr*>(e)->parts);
        case NK::ChainExpr: return any(static_cast<const ChainExpr*>(e)->operands);
        case NK::NqpOp: return any(static_cast<const NqpOp*>(e)->args);
        case NK::RegexLit: return textMayRunCode(static_cast<const RegexLit*>(e)->pattern);
        case NK::SubstLit: { auto* sl = static_cast<const SubstLit*>(e);
            return textMayRunCode(sl->pattern) || textMayRunCode(sl->repl); }
        case NK::BlockExpr: { auto* b = static_cast<const BlockExpr*>(e);
            return paramsMayUseState<InPlace>(b->params) || stmtsMayUseState<InPlace>(b->body); }
        default: return true;   // SymbolicRef and anything not listed
    }
}
template <bool InPlace> static bool stmtMayUseState(const Stmt* s) {
    if (!s) return false;
    switch (s->kind) {
        case NK::ExprStmt: return exprMayUseState<InPlace>(static_cast<const ExprStmt*>(s)->e.get());
        case NK::ReturnStmt: return exprMayUseState<InPlace>(static_cast<const ReturnStmt*>(s)->value.get());
        case NK::Block: return blockMayUseState<InPlace>(static_cast<const Block*>(s));
        case NK::LastStmt: case NK::NextStmt: case NK::RedoStmt: case NK::EmptyStmt: return false;
        case NK::IfStmt: { auto* i = static_cast<const IfStmt*>(s);
            for (auto& br : i->branches)
                if (exprMayUseState<InPlace>(br.first.get()) || blockMayUseState<InPlace>(br.second.get())) return true;
            for (auto& bp : i->branchParams) if (paramsMayUseState<InPlace>(bp)) return true;
            return paramsMayUseState<InPlace>(i->elseParams) || blockMayUseState<InPlace>(i->elseBlock.get()); }
        case NK::WhileStmt: { auto* w = static_cast<const WhileStmt*>(s);
            return exprMayUseState<InPlace>(w->cond.get()) || paramsMayUseState<InPlace>(w->params) ||
                   blockMayUseState<InPlace>(w->body.get()); }
        case NK::RepeatStmt: { auto* r = static_cast<const RepeatStmt*>(s);
            return exprMayUseState<InPlace>(r->cond.get()) || blockMayUseState<InPlace>(r->body.get()); }
        case NK::ForStmt: { auto* f = static_cast<const ForStmt*>(s);
            return exprMayUseState<InPlace>(f->list.get()) || paramsMayUseState<InPlace>(f->params) ||
                   blockMayUseState<InPlace>(f->body.get()); }
        case NK::LoopStmt: { auto* l = static_cast<const LoopStmt*>(s);
            return exprMayUseState<InPlace>(l->init.get()) || exprMayUseState<InPlace>(l->cond.get()) ||
                   exprMayUseState<InPlace>(l->incr.get()) || blockMayUseState<InPlace>(l->body.get()); }
        case NK::GivenStmt: { auto* g = static_cast<const GivenStmt*>(s);
            return exprMayUseState<InPlace>(g->topic.get()) || paramsMayUseState<InPlace>(g->params) ||
                   paramsMayUseState<InPlace>(g->elseParams) || blockMayUseState<InPlace>(g->body.get()) ||
                   blockMayUseState<InPlace>(g->elseBody.get()); }
        case NK::WhenStmt: { auto* w = static_cast<const WhenStmt*>(s);
            if (InPlace) return true;
            return exprMayUseState<InPlace>(w->cond.get()) || blockMayUseState<InPlace>(w->body.get()); }
        default: return true;   // declarations, `use`, and anything not listed
    }
}
template <bool InPlace> static bool stmtsMayUseState(const std::vector<StmtPtr>& v) {
    for (auto& s : v) if (stmtMayUseState<InPlace>(s.get())) return true;
    return false;
}
// An `if` branch that cannot tell whether it has a scope of its own: it puts
// no name into one (no pad of its own, and flatLoopBody's scan of the
// positions that share the scope finds no declaration), and nothing in it, at
// any depth, asks a scope for what only its own gives: a `temp` or a `let` to
// undo at its end, a phaser or a CATCH, a `when`, a pseudo-package that counts
// scopes (`OUTER::`), a placeholder, `&?BLOCK`, `leave`, callframe, an EVAL
// (runsInPlace's walk, with the same answer for everything it does not know).
// Such a block runs in the scope around it, as the statement of an `if`
// modifier always has. Decided once: both walks read the syntax alone, and
// the pad is laid out before any of the owner's code runs.
bool Interpreter::scopelessBlock(Block* b) {
    signed char v = b->scopeless;
    if (v < 0) {
        v = !b->padLayout && flatLoopBody(b) && !blockMayUseState<true>(b) ? 1 : 0;
        b->scopeless = v;
    }
    return v == 1;
}
// Does a block written as a statement hold state: a `state` variable, a
// `once`, an anonymous `$`, a flip-flop? Rakudo makes a new closure of such a
// block each time its statement is evaluated (an `if`, `given`, `when` or
// bare block; a loop makes its body's once for the whole loop, and takes
// execBlockBare), and state belongs to the closure: it starts afresh then.
// The walk a loop asks of its body (mayHaveStateDecl), so what it does not
// know counts as holding some; a phaser's or a CATCH's state stays where it
// was, with the block around it.
// t/siblings/families/state-belongs-to-the-block-it-is-written-in.txt
bool Interpreter::blockHoldsState(Block* b) {
    signed char v = b->holdsState;
    if (v < 0) {
        v = b->phaser.empty() && !b->isCatch && mayHaveStateDecl(b) ? 1 : 0;
        b->holdsState = v;
    }
    return v == 1;
}
signed char Interpreter::decideStateFrame(Callable& c) {
    signed char v = (!c.ci().body || stmtsMayUseState<false>(*c.ci().body) ||
                     (c.ci().params && paramsMayUseState<false>(*c.ci().params))) ? 1 : 0;
    c.ci().stateFrameNeed = v;
    return v;
}
// (declared here and not in the function: MSVC gives a block-scope declaration
// the global namespace, and the link fails)
bool ownsWhen(const std::vector<StmtPtr>& ss);   // InterpreterCore.cpp
bool Interpreter::runsInPlace(BlockExpr* be) {
    signed char v = be->inPlace;
    if (v >= 0) return v == 1;
    // (a body with a `when` of its own is where a `succeed` ends: the call takes it)
    const bool ok = be->params.empty() && !be->isSub && !be->isPointy && be->phaser.empty() &&
                    !ownsWhen(be->body) && !stmtsMayUseState<true>(be->body);
    // the layout the call would have attached (attachPads, same arguments, so
    // the same cached layout), resolved once here instead of on every run
    std::shared_ptr<const PadLayout> L;
    if (ok) L = resolvePads(be->body, &be->params, false, nullptr, nullptr);
    static std::mutex mu;
    std::lock_guard<std::mutex> lk(mu);
    if (be->inPlace < 0) {
        be->inPlaceLayout = std::move(L);
        be->inPlace = ok ? 1 : 0;
    }
    return be->inPlace == 1;
}


// A right side declLaneRhs can evaluate: a literal, a plain `$` lexical, an
// operator it computes, or a ternary over those whose condition it computes
// and of whose branches at least one it can give (`$n ?? 1 !! Nil`, the
// shape of rakudo#1416's `nqp::if`: the other branch takes the full path)
static bool declLaneRhsShape(const Expr* rhs) {
    switch (rhs->kind) {
        case NK::IntLit: return static_cast<const IntLit*>(rhs)->big.empty();
        case NK::NumLit: { auto* n = static_cast<const NumLit*>(rhs);
                           return !n->isRat && !n->imaginary; }
        case NK::StrLit: return true;
        case NK::VarExpr: { auto* ve = static_cast<const VarExpr*>(rhs);   // a plain `$` lexical
                            return !ve->declare && ve->name.size() > 1 && ve->name[0] == '$' &&
                                   (nameLetterAt(ve->name, 1) || ve->name[1] == '_') &&
                                   !ve->nativeStrRead && !ve->nativeIntRead && !ve->nativeNumRead; }
        case NK::Binary: {   // an operator declLaneRhs computes: `+ - * / %` or a comparison
            const std::string& op = static_cast<const Binary*>(rhs)->op;
            if (op.size() == 1) return std::strchr("+-*/%<>", op[0]) != nullptr;
            return op.size() == 2 && op[1] == '=' && std::strchr("<>=!", op[0]) != nullptr;
        }
        case NK::Ternary: { auto* t = static_cast<const Ternary*>(rhs);
            return t->cond && t->then && t->els && declLaneRhsShape(t->cond.get()) &&
                   (declLaneRhsShape(t->then.get()) || declLaneRhsShape(t->els.get())); }
        default: return false;
    }
}

// `COND ?? A !! B` on the declaration lane: the condition, then the branch it
// picks, each as declLaneRhs computes them, so false still means nothing ran
// that the full path's second look would notice (the condition reads only).
// The picked branch is shape-checked here, as plainDeclLane checks a whole
// right side: declLaneRhs would read a Rat literal (`?? 2.5 !! 3`) as a Num.
bool Interpreter::declLaneTernary(Ternary* t, Value& out) {
    const int fb = tryCondBool(t->cond.get());
    Value c;
    if (fb < 0 && !declLaneRhs(t->cond.get(), c)) return false;
    Expr* pick = (fb >= 0 ? fb != 0 : boolify(c)) ? t->then.get() : t->els.get();
    return declLaneRhsShape(pick) && declLaneRhs(pick, out);
}

// (everything but the type: untyped, or with `typed` one of the five a lane
// may take, answered as its code — 1 Int, 2 Str, 3 Num, 4 Rat, 5 Bool)
static int plainDeclTraits(const VarExpr* v, bool typed) {
    // (`$` and a letter or underscore: no twigil, no special variable)
    if (!v->declare || v->d().declScope != "my" || v->name.size() < 2 || v->name[0] != '$' ||
        !(nameLetterAt(v->name, 1) || v->name[1] == '_' || anonScalarSlot(v->name)) || v->name == "$_" || v->synthTopic || v->heredocOuter || v->d().stateInParens ||
        !v->d().declStubType.empty() || !v->d().declCoerce.empty() ||
        v->d().declDefault || v->d().declDynamic || v->d().declExport || v->d().declSmiley || v->d().declWhereExpr ||
        v->d().declHasWhere || v->d().declMyConstant || v->pkgSymbol || !v->d().containerIs.empty() ||
        v->d().declShape || v->d().declTypeExpr || v->d().namedBind || v->viaPseudoPkg || v->processScoped ||
        v->nativeStrRead || v->nativeIntRead || v->nativeNumRead)
        return 0;
    const std::string& ty = v->d().declType;
    if (!typed) return ty.empty();
    if (const int core = ty == "Int" ? 1 : ty == "Str" ? 2 : ty == "Num" ? 3 : ty == "Rat" ? 4 : ty == "Bool" ? 5 : 0) return core;
    // (6: a name that may be a class's. Whether it is one is asked at the store: classOfTypeName)
    return !ty.empty() && nominalDeclType(ty) && typeNameLead(ty[0]) && ty.find_first_of("[(,") == std::string::npos && !isKnownTypeName(ty) ? 6 : 0;
}
int Interpreter::plainTypedDecl(const VarExpr* v) { return plainDeclTraits(v, true); }
// The declaration lane's target (Assign::simpleSlot 6): `my $name` with
// nothing on it that lvalue's declaration arm or the full path's store would
// act on — no type, coercion, default, `where`, smiley, trait, shape or
// container type — and a right side declLaneRhs can evaluate (6), or a method
// call or a Pair (16: declCallLane). `my Int $name` with nothing else on it is 17: the
// same lane, for a right side that gives an Int (anything else goes the full way).
signed char Interpreter::plainDeclLane(const VarExpr* v, const Expr* rhs) {
    const int ty = plainDeclTraits(v, true);
    if (ty == 6) return rhs && rhs->kind == NK::MethodCall ? 23 : 0;
    if (ty) return rhs && declLaneRhsShape(rhs) ? 16 + ty : 0;
    if (!plainDeclTraits(v, false)) return 0;
    if (rhs && (rhs->kind == NK::MethodCall || rhs->kind == NK::Pair)) return 16;
    return rhs && declLaneRhsShape(rhs) ? 6 : 0;
}

bool plainIntSlotValue(const Value& v);   // (InterpreterCore.cpp)
bool intOpAssignInPlace(Interpreter& I, Value* slot, const Value& rhs, signed char sv);
// `$x += …`, `-=`, `*=` into a slot declared `my Int $x` and nothing more
// (PadLayout::typed 1) that holds a plain Int — typedStore's arm for them. An
// Int computed from Ints is an Int, which no table of the name's could
// refuse. False only before anything is evaluated; once the right side has
// run the op= is answered here, its result checked as the full path checks
// one (evalAssign, compoundCheckSlot) when it is no longer an Int.
bool Interpreter::intTypedStore(Assign* a, Value* slot, signed char sv) {
    if (!plainIntSlotValue(*slot) || slot->natBits()) return false;
    Value rhs = eval(a->value.get());
    if (rhs.t == VT::Int && rhs.hashKind.empty() && rhs.enumType().empty() && !rhs.natBits()) {
        static const char* const kOps[] = {"", "", "+", "-", "*"};
        if (!intOpAssignInPlace(*this, slot, rhs, sv)) opAssignArith(slot, kOps[(int)sv], rhs);
        return true;   // (Int op Int: an Int, a big one past a machine word)
    }
    // anything else: what the untyped lane's tail computes, then the type check
    const std::string op = a->written().substr(0, a->written().size() - 1);   // (`×=` asks `&infix:<×>`)
    const std::string bop(1, "  +-*"[(int)sv]);
    Value nv;
    bool overloaded = false;
    if (rhs.t == VT::Object)
        if (Value* f = tctx().cur->find("&infix:<" + op + ">"))
            try { nv = callCallable(*f, ValueList{*slot, rhs}); overloaded = true; }
            catch (RakuError& e) { if (!infixDeclined(e)) throw; }
    if (!overloaded && rhs.t != VT::Object && sv <= 3 && (rhs.hashKind == "Duration" || rhs.hashKind == "Instant")) {
        nv = applyArith(bop, *slot, rhs);
        tagTemporal(bop, *slot, rhs, nv);
    }
    else if (!overloaded && rhs.t != VT::Object) { nv = *slot; opAssignArith(&nv, bop, rhs); }   // (a Failure, not a throw)
    else if (!overloaded) nv = applyArith(bop, *slot, rhs);
    if (!(nv.t == VT::Int && nv.hashKind.empty() && nv.enumType().empty()))
        enforceTypedAssign(static_cast<VarExpr*>(a->target.get())->name, nv);   // (throws with the slot untouched)
    slotStore(slot, std::move(nv));
    return true;
}

// What the lane stores into a `my T $x` unasked: a value that is T and nothing
// else — no enum, mixin, allomorph or native behind it (no cold block, but an
// Int's magnitude past a machine word), so no table of the name's could refuse
// it and the full path would store it as it is.
bool plainOfType(const Value& v, int ty) {
    if (!v.hashKind.empty() || v.natBits() || v.natSigned || v.natFloat) return false;
    switch (ty) {
        case 1: return v.t == VT::Int && v.pk_ == PK::None && (!v.x_ || (v.big() && v.enumName().empty() && v.enumType().empty()));
        case 2: return v.t == VT::Str && v.pk_ == PK::None && !v.x_;
        case 3: return v.t == VT::Num && v.pk_ == PK::None && !v.x_;
        case 4: return v.t == VT::Rat && v.pk_ == PK::Rat && !v.x_ && !v.fatRat();
        case 5: return v.t == VT::Bool && v.pk_ == PK::None && !v.x_;
    }
    return false;
}

// `$x = EXPR` into a slot declared `my T $x` and nothing more, T one of five
// core types (PadLayout::typed, `ty`) — the assignment lane's arm for it, as
// intTypedStore is for an Int's `+=`, `-=`, `*=`. The full path walks the scopes for
// the name's where, smiley, coercion and default tables on every store, nine
// look-ups by name, after a thousand instructions of finding out that this is
// a plain store: 4,924 for `$t = 3` where an untyped `$y = 3` is 559
// (BOTTLENECK-PLAN 3.2).
//
// The right side is evaluated once, here. A value that is plainly a T
// (plainOfType) is stored. Anything else — a value of another type, of a
// subtype, an allomorph, a type object, Nil, a Failure — is the full path's to
// judge and to word: the value is held (ExecContext::heldRhs) and evalAssign
// runs again, taking it where it would have evaluated the right side (rhsOf).
//
// 0 with nothing evaluated: the slot holds what a wholesale store would lose,
// or the program has given a core type's name to a type of its own. 1 stored.
// 2 the full path ran and made the store (or threw); what the assignment
// answers is the slot either way. RAKUPP_TYPEDSTORE_CHECK=1 (or a file's
// path) reports a stored value that does not name its type as T, and a held
// one the full path never asked for.
static FILE* const g_typedStoreReport = [] {
    const char* p = std::getenv("RAKUPP_TYPEDSTORE_CHECK");
    FILE* f = p && p[0] == '/' ? std::fopen(p, "a") : nullptr;
    return p ? (f ? f : stderr) : nullptr;
}();
// An assignment's right side in the full path's hands while this lives
// (ExecContext::heldRhs). A hold of an outer assignment's is put back: its full
// path has not asked yet.
struct HeldRhs {
    ExecContext& t; const Assign* a; const Assign* of; Value v; const std::string& file;
    HeldRhs(ExecContext& tc, const Assign* as, Value&& rhs, const std::string& f)
        : t(tc), a(as), of(tc.heldRhsFor), v(std::move(tc.heldRhs)), file(f) { t.heldRhs = std::move(rhs); t.heldRhsFor = as; }
    ~HeldRhs() {
        if (RAKUPP_UNLIKELY(g_typedStoreReport != nullptr) && t.heldRhsFor == a) {
            fprintf(g_typedStoreReport, "[typedstore] %s:%d: the full path never asked for the right side\n", file.c_str(), a->line);
            std::fflush(g_typedStoreReport);
        }
        t.heldRhsFor = of; t.heldRhs = std::move(v);
    }
};
extern std::atomic<int> g_attrInitWatchers;   // InterpreterOperators.cpp (noteAttrInit)
// `$!name = EXPR` for a `str` or a `num` attribute, attrAssignLane's arm for
// them: a plain Str, or a plain Num, is what the slot holds. Any other value is
// held for the full path, which refuses it in its own words. Null: nothing evaluated.
Value* Interpreter::attrNativeStore(Assign* a, ObjectData* od, const std::string& bare, bool num) {
    if (tctx().heldRhsFor == a || touched(Touch::CoreName) || g_attrInitWatchers.load(std::memory_order_relaxed)) return nullptr;
    auto plain = [&](const Value& s) {
        return !s.isCell() && !s.x_ && !s.readonly && s.hashKind.empty() && s.t == (num ? VT::Num : VT::Str) &&
               (!s.natBits() || (num && s.natBits() == 64 && s.natFloat));
    };
    auto it = od->attrs.find(bare);
    if (it == od->attrs.end() || !plain(it->second)) return nullptr;
    Value rv = evalValueOf(a->value.get());
    it = od->attrs.find(bare);
    if (it != od->attrs.end() && plain(it->second) && plainOfType(rv, num ? 3 : 2)) {
        Value* slot = &it->second;
        ParStripe ws(*this, slot); raceAttr(od, slot, RaceAcc::Write); // torn-copy contract
        if (num) slot->n = rv.n;
        else { rv.readonly = rv.immutableBind = rv.itemized = false; *slot = std::move(rv); }
        return slot;
    }
    HeldRhs hold(tctx(), a, std::move(rv), srcFile_);
    evalAssign(a, true);
    return od->attrs[bare].deref();
}
int Interpreter::typedStore(Assign* a, Value* slot, int ty, bool sink) {
    // (an Int sum of two Ints, as before this lane took anything else: first, and nothing more asked)
    if (ty == 1 && a->value->kind == NK::Binary && plainIntSlotValue(*slot) && !slot->natBits() &&
        fusedIntAssign(static_cast<Binary*>(a->value.get()), slot))
        return 1;
    return typedStoreValue(a, slot, ty, sink);
}
[[gnu::noinline]] int Interpreter::typedStoreValue(Assign* a, Value* slot, int ty, bool sink) {
    FILE* const report = g_typedStoreReport;
    auto* tv = static_cast<VarExpr*>(a->target.get());
    ExecContext& t = tctx();
    if (t.heldRhsFor == a || touched(Touch::CoreName)) return 0;
    if (slot->x_ || slot->readonly || !slot->hashKind.empty() || (slot->t == VT::Object && ty != 6) || slot->natBits()) return 0;
    const ClassInfo* const cls = ty == 6 ? classOfTypeName(padOwnerLayout(tv)->typedName[tv->padSlot]) : nullptr;
    if (ty == 6 && !cls) return 0;
    auto isOne = [&](const Value& v) { return cls ? objectIsA(v, cls) && plainStoredValue(v) : plainOfType(v, ty); };
    if (ty == 2 && slot->t == VT::Str && a->value->kind == NK::Binary &&
        selfCatAssign(static_cast<Binary*>(a->value.get()), slot, t.cur.get()))
        return 1;
    Value rv = evalValueOf(a->value.get());
    // (a boxed `$` takes a native's value, not the native: `$t = $n + 1` over a `my int $n`)
    if (RAKUPP_UNLIKELY(rv.natBits() || rv.natSigned || rv.natFloat)) {
        Value boxed = rv;
        dropNativeTags(boxed);
        if (isOne(boxed)) rv = std::move(boxed);
    }
    if (isOne(rv)) {
        static const char* const kName[] = {"", "Int", "Str", "Num", "Rat", "Bool"};
        if (RAKUPP_UNLIKELY(report != nullptr) && !cls && rv.typeName() != kName[ty]) {
            fprintf(report, "[typedstore] %s:%d: `%s = …` stores a %s as a plain %s\n", srcFile_.c_str(), a->line,
                    tv->name.c_str(), rv.typeName().c_str(), kName[ty]);
            std::fflush(report);
        }
        rv.readonly = rv.immutableBind = false;
        SlotStripe ws(*this, slot, RaceAcc::Write);   // torn-copy contract
        *slot = std::move(rv);
        return 1;
    }
    HeldRhs hold(t, a, std::move(rv), srcFile_);
    evalAssign(a, sink);
    return 2;
}

// --- The element-store lane (Assign::simpleSlot 22, and 7 once the packed
// lane has passed) ----------------------------------------------------------
// `@a[KEY] = EXPR`, `%h{KEY} = EXPR`, `$h<k> = …`, `@!a[$i] = …` and
// `@m[$i][$j] = …`: one element of a container that is already there. The full
// path reaches that store after a thousand instructions of asking what else the
// statement might be, and four walks to the container (BOTTLENECK-PLAN 3.2).
//
// The lane takes a plain Array or Hash — no default, shape, lazy source or key
// type; no element type but one of the five plainOfType knows — and a key that
// is a Str or an Int. Each side is evaluated once, in the full path's order: a
// call's key, which may name a slice, before the right side, and any other key
// after it. The container is looked up when both have run, since either may
// have replaced it. Whatever turns out not to be plain by then (a value
// of another type, a key that is a list, an element bound to something) goes to
// the full path with the value and the key as they are: elemStoreHeld.
//
// Does this key name several elements, going by how it is written? As
// evalAssignInner's sliceSubscript has it, for the kinds the lane takes: 0 no,
// 1 its value decides (a call), -1 the lane does not take it.
static int elemLaneKey(const Expr* k) {
    switch (k->kind) {
        case NK::IntLit: return static_cast<const IntLit*>(k)->big.empty() ? 0 : -1;
        case NK::StrLit: case NK::InterpStr: case NK::Ternary: return 0;
        case NK::VarExpr: {
            auto* v = static_cast<const VarExpr*>(k);
            return !v->declare && v->name.size() > 1 && v->name[0] == '$' ? 0 : -1;
        }
        case NK::Unary: {
            const std::string& o = static_cast<const Unary*>(k)->op;
            return opEq(o, "+") || opEq(o, "-") || opEq(o, "~") || opEq(o, "++") || opEq(o, "--") ? 0 : -1;
        }
        case NK::Binary: {
            static const char* const kOps[] = {"+", "-", "*", "/", "%", "~", "div", "mod", "+&", "+|", "+^", "+<", "+>", "**", "x"};
            for (const char* o : kOps) if (static_cast<const Binary*>(k)->op == o) return 0;
            return -1;
        }
        case NK::Index: {
            auto* ix = static_cast<const Index*>(k);
            return ix->index && !ix->multiDim && !ix->semicolonSub && !ix->zen && ix->adverb.empty() &&
                   elemLaneKey(ix->index.get()) == 0 ? 0 : -1;
        }
        case NK::MethodCall: return 1;
        case NK::Call: return static_cast<const Call*>(k)->name == "lazy" ? -1 : 1;
        default: return -1;
    }
}
// …and the container in front of it: a lexical, an attribute, or an element
// named by literals and plain variables (which may be read twice)
static bool elemLaneBase(const Expr* b) {
    if (b->kind == NK::VarExpr) {
        auto* v = static_cast<const VarExpr*>(b);
        if (v->declare || v->name.size() < 2 || !std::strchr("@%$", v->name[0]) || v->viaPseudoPkg || v->pkgSymbol ||
            v->processScoped || v->name.find("::") != std::string::npos)
            return false;
        return nameLetterAt(v->name, 1) || v->name[1] == '_' || (v->name[1] == '!' && v->name.size() > 2);
    }
    // (…or what an attribute's accessor answers, `$obj.name`: elemLanePlace asks that it is one)
    if (b->kind == NK::MethodCall) {
        auto* m = static_cast<const MethodCall*>(b);
        if (!m->args.empty() || m->methodExpr || m->meta || m->hyper || m->maybe || m->allMode || m->bang || m->mutate ||
            !m->methodQual.empty() || !m->inv || m->inv->kind != NK::VarExpr) return false;
        auto* v = static_cast<const VarExpr*>(m->inv.get());
        return !v->declare && v->name.size() > 1 && v->name[0] == '$' && (nameLetterAt(v->name, 1) || v->name[1] == '_') &&
               !v->viaPseudoPkg && !v->pkgSymbol && !v->processScoped && v->name.find("::") == std::string::npos;
    }
    if (b->kind != NK::Index) return false;
    auto* ix = static_cast<const Index*>(b);
    if (ix->multiDim || ix->semicolonSub || ix->zen || !ix->adverb.empty() || !ix->index || !ix->base) return false;
    const NK k = ix->index->kind;
    return (k == NK::IntLit || k == NK::StrLit || k == NK::VarExpr) && elemLaneKey(ix->index.get()) == 0 &&
           elemLaneBase(ix->base.get());
}
// The operators elemOpLane takes, by kind: '?' runs its right side only to
// store it, 'n' starts an element that is not there from its own neutral
// value, 'o' leaves such an element to the full path; 0 is none of them.
struct ElemOp { const char* name; char kind; signed char fast; };   // (fast: intOpAssignInPlace's code)
static ElemOp elemOpOf(const std::string& op) {
    const size_t n = op.size();
    if (n < 2 || op[n - 1] != '=') return {nullptr, 0, 0};
    if (n == 2) switch (op[0]) {
        case '+': return {"+", 'n', 2};
        case '-': return {"-", 'n', 3};
        case '*': return {"*", 'n', 4};
        case '~': return {"~", 'n', 0};
        case '/': return {"/", 'o', 0};
        case '%': return {"%", 'o', 0};
        default: return {nullptr, 0, 0};
    }
    static const ElemOp kOps[] = {{"//", '?', 0}, {"||", '?', 0}, {"&&", '?', 0}, {"**", 'o', 0}, {"+&", 'o', 0}, {"+|", 'o', 0},
                                  {"+^", 'o', 0}, {"+<", 'o', 0}, {"+>", 'o', 0}, {"min", 'o', 0}, {"max", 'o', 0}, {"div", 'o', 0}, {"mod", 'o', 0}};
    for (const ElemOp& o : kOps) if (op.compare(0, n - 1, o.name) == 0) return o;
    return {nullptr, 0, 0};
}
bool Interpreter::elemStoreShape(const Assign* a) {
    if (!a->target || a->target->kind != NK::Index || !a->value || a->userOp || a->containerSigil ||
        !(opEq(a->op, "=") || elemOpOf(a->op).kind))
        return false;
    auto* ix = static_cast<const Index*>(a->target.get());
    if (ix->multiDim || ix->semicolonSub || ix->zen || !ix->adverb.empty() || !ix->index || !ix->base ||
        elemLaneKey(ix->index.get()) < 0 || !elemLaneBase(ix->base.get()))
        return false;
    // (a List keeps its items' containers, `.head(n)` the array's: ExecContext::keepListOf)
    if (a->value->kind == NK::MethodCall) {
        auto* m = static_cast<const MethodCall*>(a->value.get());
        return m->method != "head" && m->method != "tail";
    }
    return a->value->kind != NK::ListExpr;
}

// An Array or a Hash with nothing about it that a store into an element asks:
// -1 no, 0 one that takes any value, else the code of the element type
// (PadLayout::typed's).
// (`cls`: the asker takes an element type that may name a class, 6)
static int elemLanePlain(const Value& c, bool isHash, bool cls = false) {
    if (isHash ? c.t != VT::Hash || c.objKeyed || !c.hash() : c.t != VT::Array || c.isList || (c.pk_ != PK::List && !c.packedLive()))
        return -1;
    if (!c.hashKind.empty()) return -1;
    if (!c.x_) return 0;
    const std::string& t = c.ofType();
    int ty = 0;
    if (!t.empty()) {   // (a compare by text costs 40 instructions, and this is asked of every store)
        const char* s = t.data();
        auto is = [&](const char (&w)[4]) { return s[0] == w[0] && s[1] == w[1] && s[2] == w[2]; };
        if (t.size() == 3) ty = is("Int") ? 1 : is("Str") ? 2 : is("Num") ? 3 : is("Rat") ? 4 : -1;
        else ty = t.size() == 4 && is("Boo") && s[3] == 'l' ? 5 : -1;
        if (ty < 0 && cls && typeNameLead(s[0])) ty = 6;
    }
    if (ty < 0 || c.elemDefault() || c.ext() || c.shape() || c.elemView() || !c.enumName().empty() || !c.enumType().empty()) return -1;
    return ty;
}
static bool plainHashValue(const Value& v) { return v.t == VT::Hash && v.hashKind.empty() && !v.objKeyed && v.hash(); }
// a key the lane reads as it is: a Str, or a machine Int
// (…that is its own key in a Set, Bag or Mix too: strElemKey marks one that begins with \x01)
static bool elemLaneKeyPlain(const Value& k) {
    return (k.t == VT::Int || k.t == VT::Str) && k.pk_ == PK::None && !k.x_ && k.hashKind.empty() && !k.natBits() &&
           (k.t == VT::Int || k.s.empty() || *k.s.c_str() != '\x01');
}
static std::string_view intKeyText(long long i, char (&buf)[24]) {
    return {buf, (size_t)(std::to_chars(buf, buf + sizeof buf, i).ptr - buf)};
}

Value* Interpreter::elemLanePlace(Expr* be) {
    Env* const cur = tctx().cur.get();
    if (be->kind == NK::VarExpr) {
        auto* ve = static_cast<VarExpr*>(be);
        if (ve->name[1] != '!') {
            Value* p = padPtrIn(ve, cur);
            return p ? p : cur->find(ve->name);
        }
        Value* selfp = cur->findSelf();
        // (a BUILD whose writes are watched for `is required`, a CStruct: the full path's)
        if (!selfp || selfp->t != VT::Object || !selfp->obj() || !selfp->obj()->cls || !selfp->obj()->cls->repr.empty() ||
            g_attrInitWatchers.load(std::memory_order_relaxed))
            return nullptr;
        ObjectData* od = selfp->obj();
        std::string buf;
        auto it = od->attrs.find(attrSlotFor(od, ve, buf));
        return it == od->attrs.end() ? nullptr : it->second.deref();
    }
    if (be->kind == NK::MethodCall) {
        auto* m = static_cast<MethodCall*>(be);
        auto* iv = static_cast<VarExpr*>(m->inv.get());
        const Value* o = padPtrIn(iv, cur);
        if (!o && !(o = cur->find(iv->name))) return nullptr;
        if (o->t != VT::Object || !o->hashKind.empty() || !o->obj() || !o->obj()->cls || !o->obj()->cls->repr.empty() || o->obj()->hasBoxed) return nullptr;
        const ClassAttr* at = plainAccessorAttr(o->obj()->cls.get(), m->method);
        if (!at || (at->sigil != '@' && at->sigil != '%')) return nullptr;
        Value* c = const_cast<Value*>(plainAccessorSlot(*o, m->method))->deref();
        return c->t == VT::Hash || c->t == VT::Array ? c : nullptr;   // (an attribute not there yet answers a shared Any)
    }
    auto* ix = static_cast<Index*>(be);
    Value* c = elemLanePlace(ix->base.get());
    if (!c || elemLanePlain(*c, ix->isHash) < 0 || c->packedLive()) return nullptr;
    const Expr* ke = ix->index.get();
    std::string_view text;
    char buf[24];
    long long i = 0;
    bool isInt = true;
    if (ke->kind == NK::IntLit) i = static_cast<const IntLit*>(ke)->v;
    else if (ke->kind == NK::StrLit) { text = static_cast<const StrLit*>(ke)->v; isInt = false; }
    else {
        auto* kv = static_cast<const VarExpr*>(ke);
        const Value* k = padPtrIn(kv, cur);
        if (!k) k = cur->find(kv->name);
        if (!k || !elemLaneKeyPlain(*k)) return nullptr;
        if ((isInt = k->t == VT::Int)) i = k->i; else text = k->s.str();
    }
    if (ix->isHash) {
        auto it = c->hash()->find(isInt ? intKeyText(i, buf) : text);
        return it == c->hash()->end() ? nullptr : &it->second;
    }
    ValueList* l = c->arr();
    return isInt && i >= 0 && i < (long long)l->size() ? &(*l)[(size_t)i] : nullptr;
}

// `my Int %h; %h<b> = "s"`: the refused store had made its key already
void Interpreter::dropNewKeys(Value& h, size_t had) {
    ParStripe gs(*this, h.hash());
    while (h.hash()->size() > had) {   // (insertion order: the newest is the last)
        std::string last;
        for (auto& kv : *h.hash()) last = kv.first;
        h.hash()->erase(last);
    }
}

[[gnu::noinline]] void Interpreter::elemStoreHeld(Assign* a, Value&& rhs, const Expr* keyE, Value&& key, Value& out, bool sink) {
    ParkedSubscriptsScope parked{*this};
    if (keyE) parkSubscript(keyE, std::move(key));
    HeldRhs hold(tctx(), a, std::move(rhs), srcFile_);
    out = evalAssign(a, sink);
}

bool Interpreter::elemStoreLane(Assign* a, Value& out, bool sink) {
    auto* ix = static_cast<Index*>(a->target.get());
    if (a->op.size() != 1 || ix->multiDim || tctx().heldRhsFor == a || RAKUPP_RACE_ON()) return false;
    // (a store beside other threads goes under the container's stripe: the full path's)
    auto threads = [this] { return parallelMode_ && liveWorkers_.load(std::memory_order_acquire) > 0; };
    Value* c = elemLanePlace(ix->base.get());
    int ty;
    if (!c || (ty = elemLanePlain(*c, ix->isHash, true)) < 0 || threads()) return false;
    const ClassInfo* const cls = ty == 6 ? classOfTypeName(c->ofType()) : nullptr;
    if (ty == 6 && !cls) return false;
    // (a native array is packed, or no business of this lane's; a name may say `:D` of its elements)
    if (ty && touched(Touch::CoreName)) return false;
    if (ix->base->kind == NK::VarExpr && elemSmileyOf(static_cast<VarExpr*>(ix->base.get())->name)) return false;

    Expr* const ke = ix->index.get();
    const NK kk = ke->kind;
    Value kv;
    const bool keyFirst = kk == NK::MethodCall || kk == NK::Call ||   // (…and `$i++`, which the right side may read)
                          (kk == NK::Unary && opEq(static_cast<Unary*>(ke)->op, static_cast<Unary*>(ke)->op[0] == '+' ? "++" : "--"));
    if (keyFirst) kv = subscriptKey(ke);
    Value rv = evalValueOf(a->value.get());
    // the key: a literal's text or number, a variable read where it is, anything else in `kv`
    const Value* k = &kv;
    const bool literal = kk == NK::IntLit || kk == NK::StrLit;
    if (kk == NK::VarExpr) {
        auto* kx = static_cast<VarExpr*>(ke);
        if (const Value* p = padPtr(kx); p && elemLaneKeyPlain(*p)) k = p;
    }
    if (!literal && !keyFirst && k == &kv) kv = subscriptKey(ke);
    auto held = [&] { elemStoreHeld(a, std::move(rv), k == &kv && !literal ? ke : nullptr, std::move(kv), out, sink); return true; };
    if (!literal && !elemLaneKeyPlain(*k)) return held();
    const bool isInt = literal ? kk == NK::IntLit : k->t == VT::Int;
    if (!isInt && !ix->isHash) return held();
    const long long i = !isInt ? 0 : literal ? static_cast<IntLit*>(ke)->v : (long long)k->i;

    if (rv.t == VT::Hash && rv.hashKind == proxyKind()) return held();
    if (RAKUPP_UNLIKELY(rv.natBits() || rv.natSigned || rv.natFloat)) dropNativeTags(rv);   // (a boxed element takes the value)
    // (the container as it is now: either side may have filled it, or put another in its place)
    if (!(kk == NK::IntLit || kk == NK::StrLit) || (a->value->kind != NK::IntLit && a->value->kind != NK::StrLit)) {
        c = elemLanePlace(ix->base.get());
        if (!c || elemLanePlain(*c, ix->isHash, true) != ty || (cls && classOfTypeName(c->ofType()) != cls) || threads()) return held();
    }
    if (rv.t == VT::Nil) rv = nilElemDefault(rv, *c);   // (a reset, whatever the type)
    else if (ty && !(cls ? objectIsA(rv, cls) : plainOfType(rv, ty))) return held();
    rv.readonly = rv.immutableBind = false;
    if ((rv.t == VT::Array || rv.t == VT::Hash || rv.t == VT::Range) && !rv.itemized) rv.itemized = true;

    Value* slot;
    if (ix->isHash) {
        char buf[24];
        slot = &(*c->hash())[isInt ? intKeyText(i, buf) : literal ? std::string_view(static_cast<StrLit*>(ke)->v) : k->s.str()];
    }
    else {
        if (c->packedLive()) {   // (an untyped array that packed itself: a word stays one)
            PackedArr* pa = c->packed();
            if (i >= 0 && i <= (long long)pa->w.size() && plainWordValue(rv, pa->isNum)) {
                if (i == (long long)pa->w.size()) { if (i >= (1LL << 20)) growToIndexCheck(i); pa->w.push_back(0); }
                if (pa->isNum) std::memcpy(&pa->w[(size_t)i], &rv.n, 8); else pa->w[(size_t)i] = rv.i;
                if (anyRwLinks_) rwWriteThrough(ix);
                out = std::move(rv);
                return true;
            }
        }
        ValueList& l = *c->arr();
        if (i < 0 || i > (long long)l.size()) return held();   // (a store past the end leaves a gap)
        if (i == (long long)l.size()) { if (i >= (1LL << 20)) growToIndexCheck(i); l.push_back(Value::hole()); }
        slot = &l[(size_t)i];
    }
    // (an element bound to a value, to a variable or to a Proxy)
    if (slot->readonly || slot->isCell() || slot->natBits() || (slot->t == VT::Hash && slot->hashKind == proxyKind())) return held();
    *slot = std::move(rv);
    if (!sink) out = *slot;
    if (anyRwLinks_) rwWriteThrough(ix);
    return true;
}

// `%h{$k}:exists` and `:!exists` (Index::fastShape 4 and 5): the container found
// as elemStoreLane finds one, and the key a literal or a plain variable, so a
// container or a key that is not plain has had nothing run for it.
bool Interpreter::existsLane(Index* idx, Value& out) {
    if (idx->fastShape < 0) {
        const bool yes = opEq(idx->adverb, "exists"), no = opEq(idx->adverb, "!exists");
        const Expr* k = idx->index.get();
        const bool key = k && (k->kind == NK::StrLit || ((k->kind == NK::IntLit || k->kind == NK::VarExpr) && elemLaneKey(k) == 0));
        idx->fastShape = (yes || no) && key && !idx->multiDim && !idx->zen && !idx->semicolonSub && idx->base && elemLaneBase(idx->base.get())
                             ? (yes ? 4 : 5) : 0;
    }
    if (idx->fastShape < 4 || touched(Touch::Ext) || RAKUPP_RACE_ON()) return false;
    const Value* c = elemLanePlace(idx->base.get());
    if (!c || elemLanePlain(*c, true, true) < 0) return false;
    std::string_view text;
    char buf[24];
    const Expr* ke = idx->index.get();
    if (ke->kind == NK::StrLit) text = static_cast<const StrLit*>(ke)->v;
    else if (ke->kind == NK::IntLit) text = intKeyText(static_cast<const IntLit*>(ke)->v, buf);
    else {
        auto* kv = static_cast<const VarExpr*>(ke);
        const Value* k = padPtrIn(kv, tctx().cur.get());
        if (!k) k = tctx().cur->find(kv->name);
        if (!k || !elemLaneKeyPlain(*k)) return false;
        text = k->t == VT::Int ? intKeyText(k->i, buf) : std::string_view(k->s.str());
    }
    out = Value::boolean((c->hash()->find(text) != c->hash()->end()) == (idx->fastShape == 4));
    return true;
}

// `%h = %other` and `%!name = $obj.other`: the store hashStore makes, past the
// full path's ladder, when the container is as plain as elemStoreLane's and the
// right side answers a plain Hash (hashAssignShape passed the node). Any other
// value is held for the full path. Null: nothing was evaluated.
bool Interpreter::hashAssignShape(const Assign* a) {
    if (!a->target || a->target->kind != NK::VarExpr || !a->value || a->userOp || a->containerSigil || !opEq(a->op, "=")) return false;
    auto* v = static_cast<const VarExpr*>(a->target.get());
    return !v->declare && v->name[0] == '%' && v->d().declCoerce.empty() && elemLaneBase(v) &&
           (a->value->kind == NK::VarExpr || a->value->kind == NK::MethodCall);
}
Value* Interpreter::hashAssignLane(Assign* a) {
    auto* tv = static_cast<VarExpr*>(a->target.get());
    if (tctx().heldRhsFor == a || RAKUPP_RACE_ON() || anyRwLinks_) return nullptr;
    auto place = [&]() -> Value* {
        Value* c = elemLanePlace(tv);
        return c && !c->readonly && !c->immutableBind && !c->itemized && elemLanePlain(*c, true, true) >= 0 &&
               !(parallelMode_ && liveWorkers_.load(std::memory_order_acquire) > 0) ? c : nullptr;
    };
    if (!place()) return nullptr;
    if (tv->name[1] == '!') {   // (an attribute's own checks, past its element type, are the full path's)
        const ClassAttr* at = attrDeclHere(tctx().cur->findSelf()->obj()->cls.get(), '%', tv->attrBare);
        if (!at || at->sigil != '%' || at->where || at->coerce || at->defConstraint || !at->containerIs.empty()) return nullptr;
    }
    Value rv = evalValueOf(a->value.get());
    if (Value* c = plainHashValue(rv) ? place() : nullptr) {
        hashStore(*c, rv, true, containerNameOf(tv, '%'));
        return c;
    }
    HeldRhs hold(tctx(), a, std::move(rv), srcFile_);
    evalAssign(a, true);
    return lvalue(tv);
}

// `C[k] OP= v` for the containers elemStoreLane takes: the key, the right side
// and the element once each, in that order. The full path asked as much of the
// statement as it does for `=`, resolved the container twice, and made the
// element before the right side ran, so one that died left `%h<a>` behind.
//
// A value the operator's own arm is not plainly for (an object, an enum, a
// Duration, a Proxy, an undefined right side), an element that is bound, and a
// result its container would refuse are the full path's, with the key and the
// right side as they are (elemStoreHeld); what is seen before the right side
// runs goes there with the key alone.
static bool plainInterpStr(const InterpStr* s) {   // `"x"`: no more than its text
    return s->parts.size() == 1 && s->parts[0] && s->parts[0]->kind == NK::StrLit;
}
static bool elemOpPlain(const Value& v) {
    return (v.t == VT::Int || v.t == VT::Str || v.t == VT::Num || v.t == VT::Rat || v.t == VT::Bool || v.t == VT::Complex) &&
           v.hashKind.empty() && !v.natBits() && v.enumName().empty() && v.enumType().empty();
}
static bool elemBound(const Value& v) {   // …to a value, a variable or a Proxy
    return v.readonly || v.isCell() || v.natBits() || (v.t == VT::Hash && v.hashKind == proxyKind());
}
bool Interpreter::elemOpLane(Assign* a, Value& out, bool sink) {
    auto* ix = static_cast<Index*>(a->target.get());
    ExecContext& t = tctx();
    if (ix->multiDim || t.heldRhsFor == a || t.wholeOpFor == a || RAKUPP_RACE_ON()) return false;
    const ElemOp op = elemOpOf(a->op);
    const bool isHash = ix->isHash;
    auto threads = [this] { return parallelMode_ && liveWorkers_.load(std::memory_order_acquire) > 0; };
    Value* c = elemLanePlace(ix->base.get());
    if (!c || !op.kind || threads()) return false;
    const int ty = elemLanePlain(*c, isHash);
    if (ty < 0) return isHash && c->t == VT::Hash && !c->hashKind.empty() && quantOpStore(a, out, true);
    if (ty && touched(Touch::CoreName)) return false;
    if (ix->base->kind == NK::VarExpr && elemSmileyOf(static_cast<VarExpr*>(ix->base.get())->name)) return false;
    if (op.kind != '?' && RAKUPP_UNLIKELY(g_lexShadowMask.load(std::memory_order_relaxed) != 0) &&
        lexShadowPossible(a->uniSpelled ? a->written().substr(0, a->written().size() - 1) : std::string(op.name)))
        return false;

    // the key. `rest`: neither side can run anything that reaches the container
    Expr* const ke = ix->index.get();
    const NK kk = ke->kind, vk = a->value->kind;
    const bool literal = kk == NK::IntLit || kk == NK::StrLit, named = kk == NK::VarExpr;
    const bool rest = vk == NK::IntLit || vk == NK::StrLit || vk == NK::NumLit || vk == NK::VarExpr ||
                      (vk == NK::InterpStr && plainInterpStr(static_cast<const InterpStr*>(a->value.get())));
    Value kv;
    const Value* k = &kv;
    if (named) {
        auto* kx = static_cast<VarExpr*>(ke);
        const Value* p = padPtrIn(kx, t.cur.get());
        if (!p) p = t.cur->find(kx->name);
        if (!p || !elemLaneKeyPlain(*p)) return false;
        if (rest) k = p; else kv = *p;
    }
    else if (!literal) kv = subscriptKey(ke);
    // (the full path from here: the key is not evaluated again)
    auto whole = [&] {
        if (literal || named) return false;
        struct Mark { ExecContext& t; const Assign* was; ~Mark() { t.wholeOpFor = was; } } mark{t, t.wholeOpFor};
        ParkedSubscriptsScope parked{*this};
        parkSubscript(ke, std::move(kv));
        t.wholeOpFor = a;
        out = evalAssign(a, sink);
        return true;
    };
    if (!literal && !named) {
        if (!elemLaneKeyPlain(kv)) return whole();
        c = elemLanePlace(ix->base.get());
        if (!c || elemLanePlain(*c, isHash) != ty || threads()) return whole();
    }
    const bool isInt = literal ? kk == NK::IntLit : k->t == VT::Int;
    const long long i = !isInt ? 0 : literal ? static_cast<IntLit*>(ke)->v : (long long)k->i;
    if (!isHash && (!isInt || i < 0)) return whole();
    char buf[24];
    auto text = [&]() -> std::string_view {
        return isInt ? intKeyText(i, buf) : literal ? std::string_view(static_cast<StrLit*>(ke)->v) : std::string_view(k->s.str());
    };
    // (an untyped array that packed itself answers the word it has)
    Value word;
    auto element = [&]() -> Value* {
        if (isHash) { auto it = c->hash()->find(text()); return it == c->hash()->end() ? nullptr : &it->second; }
        if (PackedArr* pa = c->packedLive() ? c->packed() : nullptr) {
            if (i >= (long long)pa->w.size()) return nullptr;
            word = pa->at((size_t)i);
            return &word;
        }
        ValueList& l = *c->arr();
        return i < (long long)l.size() ? &l[(size_t)i] : nullptr;
    };
    // (the right side may put another container in this one's place, or clear
    // it: the element is the one the statement named before it ran)
    Value home;
    if (!rest) home = *c;
    auto again = [&] {
        if (rest && vk != NK::VarExpr) return true;
        Value* now = elemLanePlace(ix->base.get());
        if (rest) return (c = now) && elemLanePlain(*c, isHash) == ty;   // (a Proxy's FETCH is code too)
        c = now && now->t == home.t && (isHash ? now->hash() == home.hash() : now->packedLive() ? now->packed() == (home.packedLive() ? home.packed() : nullptr) : !home.packedLive() && now->arr() == home.arr()) ? now : &home;
        return elemLanePlain(*c, isHash) == ty && !threads();
    };
    // (the full path, with the right side run; a store it refuses leaves no key)
    auto held = [&](Value&& rv) {
        const Value h = c && ty && isHash ? *c : Value();
        const size_t n = h.t == VT::Hash ? h.hash()->size() : 0;
        try { elemStoreHeld(a, std::move(rv), literal || k != &kv ? nullptr : ke, std::move(kv), out, sink); }
        catch (RakuError&) { if (h.t == VT::Hash) { Value v = h; dropNewKeys(v, n); } throw; }
        return true;
    };

    if (op.kind == '?') {
        Value own;
        const Value* cur = element();
        if (cur && elemBound(*cur)) return whole();
        if (cur && cur->t == VT::Object) { own = *cur; cur = &own; }   // (its .Bool or .defined runs)
        const char o = op.name[0];
        const bool had = cur;
        if (!cur && o == '&') return whole();
        const bool keep = cur && (o == '|' ? boolify(*cur) : o == '&' ? !boolify(*cur) : topicDefined(*cur));
        if (keep) { if (!sink) out = *cur; return true; }
        Value rv = eval(a->value.get());
        if (rv.t == VT::Hash && rv.hashKind == proxyKind()) rv = deproxy(rv);
        if (!again() || (ty && !plainOfType(rv, ty))) return held(std::move(rv));
        if (RAKUPP_UNLIKELY(rv.natBits() || rv.natSigned || rv.natFloat)) dropNativeTags(rv);
        itemizeScalar(rv);
        if (!rest && had && !element()) { out = std::move(rv); return true; }   // (it took the element away: no place to store in)
        Value took = rtElemStore(*c, literal ? isInt ? Value::integer(i) : Value::str(static_cast<StrLit*>(ke)->v) : *k,
                                 isHash, std::move(rv), "");
        if (!sink) out = std::move(took);
        if (anyRwLinks_) rwWriteThrough(ix);
        return true;
    }

    const bool had = !rest && element();
    if (!rest && !had && ix->base->kind == NK::Index) return whole();   // (the keys on the way are held there: the right side may change one)
    Value rv = eval(a->value.get());
    if (RAKUPP_UNLIKELY(rv.natBits() || rv.natSigned || rv.natFloat)) dropNativeTags(rv);
    if (!again() || !elemOpPlain(rv)) return held(std::move(rv));
    rv.readonly = rv.immutableBind = false;
    Value* slot = element();
    if (slot == &word) {
        PackedArr* pa = c->packed();
        if (!pa->isNum && op.fast && rv.t == VT::Int && !rv.big() ? intOpAssignInPlace(*this, slot, rv, op.fast)
                                                                  : (opAssignArith(slot, op.name, rv), true))
            if (plainWordValue(*slot, pa->isNum)) {
                if (pa->isNum) std::memcpy(&pa->w[(size_t)i], &slot->n, 8); else pa->w[(size_t)i] = slot->i;
                if (!sink) out = std::move(word);
                if (anyRwLinks_) rwWriteThrough(ix);
                return true;
            }
        slot = &(*c->arr())[(size_t)i];   // (not a word any more)
    }
    // (the right side made one of that name: the statement's own held nothing)
    const bool theirs = !rest && !had && slot;
    const bool none = theirs || !slot || slot->t == VT::Any || slot->t == VT::Type || slot->t == VT::Nil;
    if (none ? op.kind != 'n' || (!slot && !isHash) || (slot && elemBound(*slot)) : elemBound(*slot) || !elemOpPlain(*slot)) {
        if (theirs && !elemBound(*slot)) *slot = Value::any();
        if (slot || !had) return held(std::move(rv));
    }
    const bool cat = op.name[0] == '~';
    auto apply = [&](Value* v) {
        if (op.fast && v->t == VT::Int && rv.t == VT::Int ? intOpAssignInPlace(*this, v, rv, op.fast) : cat && catAssignInPlace(v, rv)) return;
        opAssignArith(v, op.name, rv);
    };
    // (an Int by an Int, a Str with more text: of the type the element has)
    if (!none && (!ty || (op.fast && slot->t == VT::Int && rv.t == VT::Int) || (cat && slot->t == VT::Str))) apply(slot);
    else {
        Value nv = !none ? *slot : cat ? Value::str("") : Value::integer(op.name[0] == '*' ? 1 : 0);
        apply(&nv);
        if (had && !slot) { out = std::move(nv); return true; }   // (the right side took the element away)
        if (ty && !plainOfType(nv, ty)) return held(std::move(rv));
        if (!slot) slot = &(*c->hash())[text()];
        *slot = std::move(nv);
    }
    if (!sink) out = *slot;
    if (anyRwLinks_) rwWriteThrough(ix);
    return true;
}

// The container an object of `class H is SetHash { }` (is Hash, is Array) keeps
// its elements in, unless the class has an element protocol of its own; any
// other value is its own answer. A store used to replace the object by a Hash.
Value* boxedElems(Value* p, bool isHash) {
    if (!p || p->t != VT::Object || !p->obj() || !p->obj()->hasBoxed || !p->obj()->cls) return p;
    Value& b = p->obj()->boxed();
    if (isHash ? b.t != VT::Hash || !b.hash() : b.t != VT::Array || !b.arr()) return p;
    const auto& c = p->obj()->cls;
    return c->findMethod(isHash ? "AT-KEY" : "AT-POS") || c->findMethod(isHash ? "ASSIGN-KEY" : "ASSIGN-POS") ? p : &b;
}
// `$sh<k> = v` on a SetHash, BagHash or MixHash, interpreted and compiled: False
// (a weight of 0, or below it in a BagHash) takes the key out. Answers what the
// element then is: a SetHash's existence, else the value stored.
Value Interpreter::quantStore(Value& q, Value kv, Value rhs) {
    // `$b{$word}++`, `$s{$word} = True`: a plain Str key, a weight of 1 or more
    if (!q.x_ && kv.t == VT::Str && elemLaneKeyPlain(kv) && !rhs.x_ && rhs.hashKind.empty() && !rhs.natBits() &&
        ((rhs.t == VT::Int && rhs.pk_ == PK::None && rhs.i > 0) || (rhs.t == VT::Bool && rhs.b && q.hashKind == "SetHash"))) {
        ParStripe gs(*this, q.hash());
        Value out = q.hashKind == "SetHash" ? Value::boolean(true) : Value::integer(rhs.i);
        (*q.hash())[kv.s.str()] = out;
        return out;
    }
    const std::string of = q.ofType();
    if (!of.empty()) {
        // `SetHash[Int()]` keeps the COERCED key: `%qh{"666"} = 1` holds 666
        size_t lp = of.find('(');
        if (lp != std::string::npos && lp > 0 && of.back() == ')' && kv.t != VT::Type) {
            Value ck = coerceToType(kv, of.substr(0, lp));
            if (ck.t == VT::Hash && ck.hashKind == "Failure") sinkValue(ck);
            kv = ck;
        }
        // …and a plain key type (`SetHash[Str]`) refuses what it is not
        else if (of != "Any" && of != "Mu" && lp == std::string::npos && !typeOrSubsetMatches(kv, of))
            throwTypedV("X::TypeCheck::Binding", {{"got", kv}, {"expected", Value::typeObj(of)}},
                        "Type check failed in binding; expected " + of + " but got " +
                        kv.typeName() + " (" + typeCheckRepr(kv) + ")");
    }
    const bool set = q.hashKind == "SetHash";
    const std::string at = hashSubKey(kv, &q);   // (it may run the user's WHICH: not under the stripe)
    const auto elem = baggyKey(kv);
    ParStripe gs(*this, q.hash());
    const bool in = quantPut(*q.hash(), q.hashKind.str(), at, elem, rhs);
    return set ? Value::boolean(in) : rhs;
}

// `$b{k}++`, `--$m{k}` and the rest on one element: the weight it had or, spelled
// before, the one it has now. A SetHash's is the element's EXISTENCE (Bools,
// never counts), and a BagHash has none below 0.
Value Interpreter::quantStep(Value& q, Value k, bool up, bool postfix) {
    const bool set = q.hashKind == "SetHash";
    auto it = q.hash()->find(hashSubKey(k, &q));
    Value was = it != q.hash()->end() ? it->second : set ? Value::boolean(false) : Value::integer(0);
    was.pairKeyRawM() = nullptr;
    if (set) was = Value::boolean(was.truthy());
    const Value now = set ? Value::boolean(up) : applyArith(up ? "+" : "-", was, Value::integer(1));
    const Value took = quantStore(q, std::move(k), now);
    if (postfix) return was;
    return q.hashKind == "BagHash" && now.toNum() < 0 ? Value::integer(0) : took;
}

// `$s<a> -= 1`, `%h<bag>{$k} ||= 2` on one element of a quant hash: the weight
// it has, the operator, and the store `=` makes. (The general path writes the
// place, which left the key behind with a weight of False or 0.)
// (`lane`: elemStoreShape has passed the target)
bool Interpreter::quantOpStore(Assign* a, Value& out, bool lane) {
    auto* ix = static_cast<Index*>(a->target.get());
    if (!lane && (!ix->isHash || a->userOp || ix->multiDim || ix->semicolonSub || ix->zen || !ix->adverb.empty() || !ix->index || !ix->base ||
        elemLaneKey(ix->index.get()) < 0 || !elemLaneBase(ix->base.get())))
        return false;
    Value* q = boxedElems(elemLanePlace(ix->base.get()), true);
    if (!q || q->t != VT::Hash || !q->hash() || (q->hashKind != "SetHash" && q->hashKind != "BagHash" && q->hashKind != "MixHash"))
        return false;
    const std::string_view op(a->op.data(), a->op.size() - 1);
    const bool orOp = op == "||" || op == "or", andOp = op == "&&" || op == "and", dor = op == "//" || op == "orelse";
    if (!orOp && !andOp && !dor && op != "+" && op != "-" && op != "*") return false;
    Value home = *q, kv = subscriptKey(ix->index.get());
    auto it = elemLaneKeyPlain(kv) && kv.t == VT::Str ? home.hash()->find(kv.s.str()) : home.hash()->find(hashSubKey(kv, &home));
    out = it != home.hash()->end() ? it->second : home.hashKind == "SetHash" ? Value::boolean(false) : Value::integer(0);
    if (dor || (orOp && out.truthy()) || (andOp && !out.truthy())) return true;   // (always defined)
    Value rhs = rhsValueOf(a);
    out = quantStore(home, std::move(kv), orOp || andOp ? std::move(rhs) : applyArith(std::string(1, op[0]).c_str(), out, rhs));
    return true;
}

// --- Compiled element stores (RtElem, RtElemRw in Interpreter.h) -----------
//
// `C[k] = v` in a compiled routine wrote into the place rtIndexRef names, and
// asked the container nothing: a SetHash kept the key it was told to drop, an
// `Int %.n` took a Str, a shaped array grew, a Map and a Set took the write,
// and an object with an ASSIGN-KEY of its own was replaced by a Hash. The place
// is still what a container with nothing to ask has (rtElemPlain, inline). Any
// other is judged here: a typed one whose value plainly conforms is written
// where it was, a quant hash has quantStore, and the rest is the interpreter's
// own assignment, run on a node of this routine's: `NAME[$k] = $v`, NAME bound
// to the container.
static ElemNode& elemNode(const char* name, bool isHash) {
    thread_local std::map<std::string, std::unique_ptr<ElemNode>> nodes[2];
    auto& n = nodes[isHash][name];
    if (!n) n = std::make_unique<ElemNode>(name, isHash);
    return *n;
}
// The place `BASE[KEY]` names where rtIndexRef has no rule for BASE: an
// object's own AT-KEY, a Set or a Map (which refuse), a shape's bounds
Value& Interpreter::rtElemPlace(Value& base, const Value& key, bool isHash) {
    ElemNode& n = elemNode(isHash ? "%h" : "@a", isHash);
    ElemScope scope(tctx(), n, base, key);
    Value* p = lvalue(n.ix);
    if (!p) throw RakuError{Value::typeObj("X::Assignment::RO"), "Target is not assignable"};
    return p == scope.held ? base : *p;
}
Value Interpreter::rtElemStore(Value& base, const Value& key, bool isHash, Value v, const char* name) {
    // (a typed container, nearly always: no more to ask when the value plainly conforms)
    const int ty = elemLanePlain(base, isHash);
    if (ty > 0 && elemLaneKeyPlain(key) && plainOfType(v, ty) && !touched(Touch::CoreName))
        return rtIndexRef(base, key, isHash, nullptr) = std::move(v);
    if (!rtElemKeyPlain(key, isHash)) return rtElemStore(base, rtStarKey(base, key), isHash, std::move(v), name);
    if (v.t == VT::Hash && v.hashKind == proxyKind()) { v = deproxy(v); v.itemized = v.t == VT::Array || v.t == VT::Hash; }
    if (v.t == VT::Nil && (rtElemPlain(base, isHash) || (base.t == VT::Hash && !base.hashKind.empty()))) v = Value::any();
    if (rtElemPlain(base, isHash)) return rtIndexRef(base, key, isHash, nullptr) = std::move(v);
    if (!isHash && (rtIsBuf(base) || !nativeElemTypeOf(base).empty())) return rtElemStoreN(*this, base, key, std::move(v), '=');
    if (!ty && elemLaneKeyPlain(key) && v.t != VT::Nil)
        return rtIndexRef(base, key, isHash, nullptr) = std::move(v);
    if (isHash && base.t == VT::Hash && base.hash() &&
        (base.hashKind == "SetHash" || base.hashKind == "BagHash" || base.hashKind == "MixHash"))
        return quantStore(base, key, std::move(v));
    // (an `@.points` of Points: the class itself, where nothing but the type is asked)
    if (v.t == VT::Object && v.obj() && v.obj()->cls && base.x_ && v.obj()->cls->name == base.ofType() && base.hashKind.empty() &&
        !base.elemDefault() && !base.ext() && !base.shape() && !base.elemView() && !base.objKeyed && !base.isList && elemLaneKeyPlain(key))
        return rtIndexRef(base, key, isHash, nullptr) = std::move(v);
    ElemNode& n = elemNode(name, isHash);
    ElemScope scope(tctx(), n, base, key);
    tctx().cur->define("$\x01v", v);
    Value out;
    elemStoreHeld(&n.a, std::move(v), nullptr, Value(), out, false);
    return out;
}
Value& RtElemRw::hold(const Value& k) {
    live = std::uncaught_exceptions();
    held = true;
    // (`$b{$word}++` on a word a BagHash has: its place, judged by what it comes to)
    if (isHash && base.t == VT::Hash && !base.x_ && k.t == VT::Str && elemLaneKeyPlain(k) && base.hashKind == "BagHash" && base.hash())
        if (auto it = base.hash()->find(k.s.str()); it != base.hash()->end() && it->second.t == VT::Int) {
            key.set(k);
            direct = true;
            return it->second;
        }
    key.set(rtElemKeyPlain(k, isHash) ? k : rtStarKey(base, k));
    return tmp.set(rtIndexGet(base, *key, isHash));
}
Value& RtElemRw::store() {
    held = false;
    if (direct && r.t == VT::Int && !r.big() && r.i > 0) return r;
    return tmp.set(I.rtElemStore(base, *key, isHash, direct ? r : std::move(*tmp), name));
}
// --- `C[k] op= EXPR` compiled, EXPR being code that may reach C (RtElemOp) ---
static ValueMap::iterator rtHashFind(const Value& b, const Value& key) {
    char buf[24];
    if (key.t == VT::Str) return b.hash()->find(key.s.str());
    if (key.t == VT::Int && elemLaneKeyPlain(key)) return b.hash()->find(intKeyText((long long)key.i, buf));
    return b.hash()->find(key.toStr());
}
Value* rtPlainSlot(const Value& b, const Value& key, bool isHash) {
    if (b.t != (isHash ? VT::Hash : VT::Array) || !rtElemPlain(b, isHash)) return nullptr;
    if (isHash) { auto it = rtHashFind(b, key); return it == b.hash()->end() ? nullptr : &it->second; }
    if (key.t != VT::Int || key.big() || key.i < 0 || b.ext() || !b.arr() || key.i >= (long long)b.arr()->size()) return nullptr;
    return &(*b.arr())[(size_t)key.i];
}
const Value* rtElemPeek(const Value* base, const Value& key, bool isHash) {
    static const Value none = Value::any();
    if (!base) return nullptr;
    const Value& b = *base->deref();
    if (rtOpUnset(b) && b.enumType().empty()) return &none;
    if (b.t != (isHash ? VT::Hash : VT::Array) || !rtElemPlain(b, isHash)) return nullptr;
    const Value* p = nullptr;
    if (isHash) {
        auto it = rtHashFind(b, key);
        if (it == b.hash()->end()) return &none;
        p = &it->second;
    }
    else {
        const Value k = rtElemKeyPlain(key, false) ? key : rtStarKey(b, key);
        if (k.t != VT::Int || k.big() || k.i < 0 || b.ext() || !b.arr()) return nullptr;
        if (k.i >= (long long)b.arr()->size()) return &none;
        p = &(*b.arr())[(size_t)k.i];
    }
    p = p->deref();
    return p->t == VT::Hash && p->hashKind == proxyKind() ? nullptr : p;
}
void rtOpApply(const char* op, Value& dst, const Value& v) {
    if (op[0] == '+' && !op[1]) dst = rtAdd(dst, v);
    else if (op[0] == '~' && !op[1]) rtCatAssign(dst, v);
    else if (op[0] == ',') rtCommaAssign(dst, v);
    else applyArithInto(op, dst, v);
    if (RAKUPP_UNLIKELY(dst.natBits())) dst = rtItemized(std::move(dst));   // (`max=` by a native: the boxed number)
}
RtElemOp::RtElemOp(Interpreter& i, const char* o, const Value& base, Value& k, bool h, const char* n)
    : I(i), op(o), name(n), isHash(h), key(k) {
    const Value& b = *base.deref();
    if (RAKUPP_UNLIKELY(!rtElemKeyPlain(key, isHash))) key = rtStarKey(b, key);
    held = b.t == VT::Object || b.t == VT::Array || (b.t == VT::Hash && b.hashKind != proxyKind());
    if (!held) return;
    home = b;
    had = rtPlainSlot(home, key, isHash);
}
Value RtElemOp::get(const Value& b) {
    return rtElemValue(isHash ? rtIndexGet(b, key, true) : rtIndexGetP(b, key));
}
Value RtElemOp::put(Value& b, Value v) {
    if (!isHash && rtNatArr(I, b)) return rtElemStoreN(I, b, key, std::move(v), 'o');
    if (had && !rtPlainSlot(b, key, isHash)) return v;
    return rtElem(I, b, key, isHash, name).kept(std::move(v));
}
bool RtElemOp::keeps(const Value& b, Value& cur) {
    cur = get(b);
    if (op[0] == '/') return rtDefinedQ(I, cur);
    return I.boolify(cur) == (op[0] == '|') && !rtLiveFailure(cur);
}
Value RtElemOp::arith(Value& b, const Value& v) {
    const bool plain = rtElemPlain(b, isHash);
    Value* p = plain ? rtPlainSlot(b, key, isHash) : nullptr;
    // (in place: a number by a number, a Str with more text)
    if (p && !p->isCell() && p->t != VT::Object && p->t != VT::Hash && v.t != VT::Object && !b.isList) {
        rtOpApply(op, *p, v);
        return *p;
    }
    // (a List's item, a bound element, a number that is its own element 0: the
    // place rtIndexRef has for it, or its refusal)
    const bool ours = b.t == (isHash ? VT::Hash : VT::Array);
    if (plain && (ours ? b.isList || (p && (p->isCell() || (p->t == VT::Hash && p->hashKind == proxyKind()))) : !rtOpUnset(b))) {
        t_keptItem = {};
        Value& r = rtIndexRef(b, key, isHash, nullptr);
        RtKept kept(r);
        Value x = r;
        rtOpApply(op, x, v);
        r = std::move(x);
        kept.check(I, r);
        return r;
    }
    Value x = p ? *p : plain ? Value::any() : get(b);
    rtOpApply(op, x, v);
    return put(b, std::move(x));
}
Value rtStoredOf(Value v) { return g_cbInterp ? g_cbInterp->deproxy(v) : v; }

// `my $p = Point.new(…)`, `my $n = $obj.count`, `my $p = $k => $v` on the declaration lane
// (Assign::simpleSlot 16). The call is made once, here. A plain value it
// answers (plainStoredValue, PlainValue.h) is stored as declLane stores one: what lvalue's
// declaration arm and the full path's store come to for an untyped, untraited
// `$`. Any other answer, or a name already bound to a container, is held
// (ExecContext::heldCall) while the full path runs, which takes it where it
// would have made the call. RAKUPP_DECLCALL_CHECK=1 sends every such
// declaration down the full path and reports a slot the lane would have
// filled differently, or a call the full path did not ask for.
// (how many Pairs are held just now, on any thread: a Pair's evaluation asks
// its thread's hold only while this is not zero. Asked of the thread at every
// Pair, it cost each one 30 instructions, and `records` half a percent.)
std::atomic<int> g_heldPairs{0};
Value Interpreter::declCallLane(Assign* a, bool sink) {
    // (its value a file's path: the reports are appended there, not written to stderr)
    static FILE* const report = [] {
        const char* p = std::getenv("RAKUPP_DECLCALL_CHECK");
        FILE* f = p && p[0] == '/' ? std::fopen(p, "a") : nullptr;
        return p ? (f ? f : stderr) : nullptr;
    }();
    const bool check = report != nullptr;
    ExecContext& t = tctx();
    auto* tv = static_cast<VarExpr*>(a->target.get());
    Value rv = eval(a->value.get());
    Env* de = t.cur.get();
    while (de->loopFrame && de->parent) de = de->parent.get();
    Value* have = de->localRaw(tv->name);
    // (a Pair a `$` holds as it is too: its key, and its value's container)
    const bool pair = rv.t == VT::Pair && a->value->kind == NK::Pair && rtQueryPlain(rv) && !rv.itemized && !rv.isList && !rv.namedArg;
    // (`my T $p = …`, 23: an instance of the class, whose name is what later stores are checked by)
    const std::string& ty = tv->d().declType;
    const bool plain = (pair || plainStoredValue(rv)) && (ty.empty() || objectIsA(rv, classOfTypeName(ty))) && !(have && (have->isCell() || (have->t == VT::Hash && have->hashKind == "Proxy")));
    if (plain && !RAKUPP_UNLIKELY(check)) {
        rv.readonly = rv.immutableBind = false;
        if (!ty.empty()) de->x().varDefault[tv->name] = Value::typeObj(ty);
        Value& slot = de->define(tv->name, std::move(rv));
        return sink ? Value::any() : slot;
    }
    Value want;
    if (plain) { want = rv; want.readonly = want.immutableBind = false; }
    // (a hold of an outer declaration's is put back: its full path has not asked yet)
    struct Hold {
        ExecContext& t; const Expr* of; Value v; bool pair;
        ~Hold() { t.heldCallOf = of; t.heldCall = std::move(v); if (pair) g_heldPairs.fetch_sub(1, std::memory_order_relaxed); }
    } hold{t, t.heldCallOf, std::move(t.heldCall), a->value->kind == NK::Pair};
    if (hold.pair) g_heldPairs.fetch_add(1, std::memory_order_relaxed);
    t.heldCall = std::move(rv);
    t.heldCallOf = a->value.get();
    Value out = evalAssign(a, sink);
    if (RAKUPP_UNLIKELY(check)) {
        const Value* got = de->localRaw(tv->name);
        if (t.heldCallOf == a->value.get())
            fprintf(report, "[declcall] %s:%d: the full path never asked for the call of `my %s = …`\n", srcFile_.c_str(), a->line, tv->name.c_str());
        else if (plain && !(got && got->sameRep(want)))
            fprintf(report, "[declcall] %s:%d: `my %s = …` differs: the lane stores %s, the full path %s\n", srcFile_.c_str(), a->line,
                    tv->name.c_str(), want.typeName().c_str(), got ? got->typeName().c_str() : "no slot");
        std::fflush(report);
    }
    return out;
}


// The packed-store lane's shape (Assign::simpleSlot 7, PACKED-ARRAY-PLAN batch
// 2): `@name[$i] = EXPR` or `@name[3] = EXPR`, where EXPR has no effects.
// The lane evaluates EXPR before it knows the value fits a word, and a value
// that does not goes the general way, which evaluates EXPR again: so EXPR is
// held to literals, plain lexicals, element reads and arithmetic over them.
static bool packedRhsPure(const Expr* e, int depth = 0) {
    if (!e || depth > 8) return false;
    auto lex = [](const Expr* x, char sigil) {
        if (x->kind != NK::VarExpr) return false;
        auto* ve = static_cast<const VarExpr*>(x);
        return !ve->declare && ve->name.size() > 1 && ve->name[0] == sigil &&
               (nameLetterAt(ve->name, 1) || ve->name[1] == '_');
    };
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::BoolLit: return true;
        case NK::VarExpr: return lex(e, '$');
        case NK::Binary: {
            auto* b = static_cast<const Binary*>(e);
            // (and the numeric tests, whose Bool an int array holds as 0 or 1)
            static const char* kOps[] = {"+", "-", "*", "/", "%", "div", "mod", "+&", "+|", "+^", "+<", "+>", "**",
                                         "%%", "==", "!=", "<", "<=", ">", ">="};
            bool ok = false;
            for (const char* o : kOps) if (b->op == o) { ok = true; break; }
            return ok && packedRhsPure(b->lhs.get(), depth + 1) && packedRhsPure(b->rhs.get(), depth + 1);
        }
        case NK::Index: {
            auto* ix = static_cast<const Index*>(e);
            return !ix->isHash && !ix->multiDim && !ix->semicolonSub && !ix->zen && ix->adverb.empty() &&
                   ix->base && lex(ix->base.get(), '@') && ix->index &&
                   (ix->index->kind == NK::IntLit || packedRhsPure(ix->index.get(), depth + 1));
        }
        default: return false;
    }
}
bool Interpreter::packedStoreShape(const Assign* a) {
    if (!a->target || a->target->kind != NK::Index || a->userOp ||
        !(opEq(a->op, "=") || opEq(a->op, "+=") || opEq(a->op, "-=") || opEq(a->op, "*=")))
        return false;
    auto* ix = static_cast<const Index*>(a->target.get());
    // `@m[$i; $j] = EXPR`: a shaped array's packed row
    if (ix->multiDim) return shapedLaneShape(ix) && packedRhsPure(a->value.get());
    return packedIndexShape(ix) && packedRhsPure(a->value.get());
}
// …and the subscript it takes: `@name[$i]`, `@name[3]`, or a key computed
// with no effects (`@name[$i + 1]`, packedRhsPure), which the general path may
// evaluate a second time
bool Interpreter::packedIndexShape(const Index* ix) {
    if (ix->isHash || ix->multiDim || ix->semicolonSub || ix->zen || !ix->adverb.empty() || !ix->base ||
        ix->base->kind != NK::VarExpr || !ix->index)
        return false;
    auto* bv = static_cast<const VarExpr*>(ix->base.get());
    if (bv->declare || bv->name.size() < 2 || bv->name[0] != '@' ||
        !(nameLetterAt(bv->name, 1) || bv->name[1] == '_'))
        return false;
    const Expr* ie = ix->index.get();
    return ie->kind == NK::IntLit ? static_cast<const IntLit*>(ie)->big.empty() : packedRhsPure(ie);
}

// The word a packed `int`/`num` array holds for `@a[$i]` / `@a[3]`, or for
// `@m[$i; $j]` in a shaped one's packed row: @a a plain lexical that is still
// packed, writable, with no `is default`, and the subscript a machine Int in
// range. Null for anything else, before anything with an effect is evaluated
// (a computed subscript has none: packedIndexShape). With `grow`, a subscript
// at or past the end of an unshaped @a is taken too, up to kPackedGrowGap
// beyond it: the caller grows the words, once it knows it stores one.
PackedArr* Interpreter::packedWordAt(Index* ix, size_t& at, bool grow) {
    if (ix->multiDim) {
        const Value* row = shapedLeafRow(ix, at, true);
        if (!row || row->t != VT::Array || !row->packedLive()) return nullptr;
        return at < row->packed()->w.size() ? row->packed() : nullptr;
    }
    auto* bve = static_cast<VarExpr*>(ix->base.get());
    Value* bp = padPtr(bve);
    if (!bp) bp = tctx().cur->find(bve->name);
    if (!bp || bp->t != VT::Array || !bp->packedLive() || bp->readonly || !bp->hashKind.empty() ||
        bp->elemDefault())
        return nullptr;
    long long i;
    if (ix->index->kind == NK::IntLit) i = static_cast<IntLit*>(ix->index.get())->v;
    else if (ix->index->kind == NK::VarExpr) {
        auto* ive = static_cast<VarExpr*>(ix->index.get());
        Value* ip = padPtr(ive);
        if (!ip) ip = tctx().cur->find(ive->name);
        if (!ip || ip->t != VT::Int || ip->big() || !ip->hashKind.empty()) return nullptr;
        i = ip->i;
    }
    else {
        const Value k = eval(ix->index.get());
        if (k.t != VT::Int || k.big() || !k.hashKind.empty()) return nullptr;
        i = k.i;
    }
    PackedArr* pa = bp->packed();
    // (a self-packed array grows only at its end: a gap holds no 0e0 but holes)
    if (i < 0 || (i >= (long long)pa->w.size() &&
                  (!grow || bp->shape() || i - (long long)pa->w.size() >= kPackedGrowGap ||
                   (pa->selfPacked && i != (long long)pa->w.size()))))
        return nullptr;
    at = (size_t)i;
    return pa;
}

Value Interpreter::subscriptKey(Expr* e) {
    Value k = eval(e);
    detonateFailureKey(k);
    return k;
}

Value Interpreter::dimKey(Expr* e) {
    if (e->kind == NK::Whatever) return Value::whatever();
    Value k = eval(e);
    return isStarKey(k) ? Value::whatever() : k;
}

// evalIndex's array arm for a packed `int` / `num` array read with a
// COMPUTED key (`@a[$i + 1]`; the fast paths take a variable or a literal):
// the word, when the key is a machine Int in range. The arm's arr() unpacks
// the array for good, and every read after it, a --cnp kernel's included,
// would go the long way. The key is evaluated here, once; false leaves it in
// `key` for the arm to use.
bool Interpreter::packedComputedRead(Index* ix, const Value& base, std::optional<Value>& key, Value& out) {
    if (base.t != VT::Array || !base.packedLive() || !base.hashKind.empty() || base.elemDefault() ||
        ix->index->kind == NK::Range)
        return false;
    key = subscriptKey(ix->index.get());
    if (key->t != VT::Int || key->big() || !key->hashKind.empty() || !base.packedLive()) return false;
    const PackedArr* pa = base.packed();
    if (key->i < 0 || key->i >= (long long)pa->w.size()) return false;
    out = pa->at((size_t)key->i);
    return true;
}

// `my num @c = @b`: a packed `int` / `num` array's words, copied into a fresh
// packed body for a full-width array of the same kind. The general path reads
// @b's Values through coerceArray, which unpacks @b for good, so every read of
// it after the copy went the long way (FORTRAN-LESSONS' axpy-loop: 300 ms
// where the same loop over an array built by `»*»` takes 65). False for
// anything else, a shaped or itemized source among it.
bool Interpreter::packedCopy(const Value& rhs, const std::string& keepType, Value& out) {
    if (keepType.empty()) return selfPackCopy(rhs, out);   // (an untyped @c: a self-packing copy)
    if (rhs.t != VT::Array || rhs.itemized || !rhs.packedLive() || !rhs.hashKind.empty() || rhs.ext() || rhs.shape())
        return false;
    const PackedArr* src = rhs.packed();
    if (src->isNum ? keepType != "num" && keepType != "num64" : keepType != "int" && keepType != "int64") return false;
    auto pa = makePayload<PackedArr>();
    pa->isNum = src->isNum;
    pa->w = src->w;
    out = Value::array();
    out.setPacked(pa);
    return true;
}

void checkObjHashKey(const Value& base, Value& k);   // InterpreterCore.cpp
Value nilElemDefault(const Value& v, const Value& container);   // InterpreterCore.cpp

// A NATIVE array stores every element there and then, so it cannot take a
// list that never ends — at either end: `@num = -Inf..0e0` is refused as
// `0e0..Inf` is, with the action and the array's type. (Before a shaped
// store, so not in arrayStore itself.)
void Interpreter::refuseLazyNative(const Value& lv, const Value& rhs) {
    if (isNativeScalarName(lv.ofType()) &&
        (isEndlessLazy(rhs) ||
         ((rhs.t == VT::Range || rhs.t == VT::Array) && rhs.b) ||   // `lazy 1..100`: finite, still lazy
         (rhs.t == VT::Range && (endlessLow(rhs) || endlessHigh(rhs)))))
        throwTypedV("X::Cannot::Lazy",
                    {{"action", Value::str("initialize")}, {"what", Value::str(lv.typeName())}},
                    "Cannot initialize a " + lv.typeName() + " with a lazy list");
}

// What `@a = …` stores into the `@` container `lvRef`, and a bind the
// evalAssign arms before it leave (`:=` of a Range): the strict unboxing a
// native `int`/`num`/`str` array applies to each element, the words a
// full-width one keeps (PACKED-ARRAY-PLAN), the refill that keeps the
// container's identity, and its element type and default. Compiled code
// calls it for a native array (rtNativeArrayNew, rtArrayAssignTo), so the
// two mean the same thing. `dollarSource`: the right side is a `$`
// variable (which itemizes a Range); `tname`: the container's name, for
// messages; `listTrait`: the container was declared `is List`.
void Interpreter::arrayStore(Value& lvRef, Value& rhs, bool isAssign, bool dollarSource, const std::string& tname, bool listTrait) {
    Value* lv = &lvRef;
    const std::string keepType = lv->ofType();
    auto keepDefault = lv->elemDefault();
    // a Blob/Buf assigned to a NATIVE array spreads as its elements
    // (`my uint32 @W = $M`); to an ordinary one it is a single item
    if (isAssign && rhs.t == VT::Str && !rhs.itemized &&
        (rhs.hashKind == "Blob" || rhs.hashKind == "Buf")) {
        raceW(lv) = coerceArray(rhs, isNativeScalarName(lv->ofType()));
    }
    else if (isAssign && rhs.itemized && rhs.t == VT::Range) {
        // a $-container ITEMIZES: `my @r = $r` is ONE element (the
        // Range), unlike the flattening `my @r = 1..5`, and so do
        // `$(1..5)` and `(1..5).item` (Array/List itemization is wider
        // surgery; Range is the roast-tested bit)
        Value one = Value::array();
        one.arr()->push_back(rhs);
        raceW(lv) = one;
    }
    // a JUNCTION is one value, not a list: `my @a = any(3, 4)` holds it
    else if (isAssign && isJunction(rhs)) {
        Value one = Value::array();
        one.arr()->push_back(rhs);
        one.ofTypeM() = keepType; one.elemDefaultM() = keepDefault;
        raceW(lv) = one;
    }
    else {
        // PACKED-ARRAY-PLAN: `my int @a = LO .. HI` fills the words
        // straight from the Range, never building the Values a finite
        // Int Range would flatten to (coerceArray's plain Array of plain
        // Ints, which is what they unpack to). An untyped `my @a = LO .. HI`
        // that would pack itself (selfPack) is filled the same way. No
        // refill packs while worker threads run, typed or not: the packed
        // words replace the storage outside the stripe a refill takes, and
        // eight threads doing `@shared = ^20` freed one payload twice
        // (t/race/array-refill-shared; a `my int @shared` died every run).
        bool packedNow = false;
        Value nv;
        const bool noWorkers = !(parallelMode_ && liveWorkers_.load(std::memory_order_relaxed) > 0);
        const bool selfRange = keepType.empty() && lv->hashKind.empty() && noWorkers;
        if (noWorkers && isAssign && rhs.t == VT::Range && !rhs.rNum() && rhs.ofType().empty() &&
            !rhs.ext() && (keepType == "int" || keepType == "int64" || selfRange) && !keepDefault &&
            lv->t == VT::Array && lv->payloadUnique() && !lv->elemDefault() && !lv->shape()) {
            long long lo = rhs.rFrom() + (rhs.rExFrom() ? 1 : 0);
            long long hi = rhs.rTo() - (rhs.rExTo() ? 1 : 0);
            if (selfRange ? plainIntRange(rhs, lo, hi) && hi >= lo && (unsigned long long)(hi - lo) < (1ull << 31) &&
                                selfPackInts((size_t)(hi - lo) + 1)
                          : hi < lo || (unsigned long long)(hi - lo) < (1ull << 31)) {
                auto pa = makePayload<PackedArr>();
                pa->selfPacked = selfRange;
                if (hi >= lo) {
                    pa->w.reserve((size_t)(hi - lo) + 1);
                    for (long long k = lo; k <= hi; k++) pa->w.push_back(k);
                }
                nv = Value::array();
                nv.setPacked(pa);
                packedNow = true;
            }
        }
        // …and `my num @c = @b` copies @b's words (packedCopy), not its Values
        else if (noWorkers && isAssign && !keepDefault && lv->t == VT::Array && lv->payloadUnique() &&
                 !lv->elemDefault() && !lv->shape()) packedNow = packedCopy(rhs, keepType, nv);
        // (a fresh list hands its buffer over; only rhs.t is read below)
        // (`my @l is List = …` is no Array: its elements stay as the right side has them)
        if (!packedNow) nv = listTrait ? coerceArrayBare(rhs) : coerceArrayTake(rhs);
        // what an `@` container is ASSIGNED is an Array, lazy or not:
        // `my @b = (1, 2 ... *)` reifies on demand but is no Seq (it was
        // the Seq itself, so `.^name` said Seq and `.join` showed none of
        // what indexing had reified). A bind (`sub f(@x)`) keeps the List.
        if (!packedNow && nv.t == VT::Array && nv.ext() && nv.isList &&
            (nv.s == "Seq" || nv.s.empty())) { nv.isList = false; nv.s = std::string(); }
        if (!packedNow && nv.arr()) { // each element enters a container: Nil resets
            Value proto; proto.ofTypeM() = keepType; proto.elemDefaultM() = keepDefault;
            std::string want = elemTypeOfSpec(keepType);
            const ClassInfo* const wantCls = classOfTypeName(want);   // (an instance of it needs no check)
            // `@a = Nil` is a RESET to ONE default element, never a
            // store — so it is not type-checked, and in a TYPED
            // container the element is that type's type object, not a
            // bare Any (Rakudo: `my Bool @r = Nil` is
            // Array[Bool].new(Bool); coerceArray can only synthesise
            // the Any, because it does not know the target's type).
            const bool reset = rhs.t == VT::Nil;
            // a NATIVE numeric array unboxes each element: a Str (or any
            // other non-number) is refused, as Rakudo refuses it
            const bool natNum = !reset && isNativeScalarName(keepType) &&
                                keepType.compare(0, 3, "str") != 0;
            const bool natFloat = natNum && keepType.compare(0, 3, "num") == 0;
            const bool natStr = !reset && keepType == "str";
            // the container's `:D`/`:U` smiley (by its name, `tname`), asked
            // once for the whole list rather than once per element
            const bool smileyCk = elemSmileyOf(tname) != 0;
            for (auto& el : *nv.arr()) {
                const bool hole = el.t == VT::Nil || el.t == VT::Any || el.t == VT::Type;
                // …and unboxes it EXACTLY: an int array takes an Int that
                // fits a machine word (not 1e0, not 2**65), a num array a
                // Num (not 1), a str array a Str (not 1) — Rakudo's STORE
                // refuses each of those rather than converting
                bool refuse = false;
                if (natNum && !hole) {
                    if (natFloat) refuse = el.t != VT::Num && !typeOrSubsetMatches(el, "Num");
                    else refuse = el.t != VT::Int && el.t != VT::Bool && !typeOrSubsetMatches(el, "Int");
                }
                // (an unsigned one holds 64 bits: 2**64 - 1 fits a uint64, and a
                // uint8 as 255, by the rule of a single store, nativeElemStore's)
                if (natNum && !hole && !refuse && !natFloat && el.t == VT::Int && el.big()) {
                    bool sg = true;
                    Value::natWidthOfType(keepType, sg);
                    if (!sg && el.big()->sign < 0)
                        throwTyped("X::AdHoc", {}, "Cannot unbox negative bigint into native unsigned integer");
                    if (sg || el.big()->bitLength() > 64) throwNativeTooWide(el);
                }
                if (refuse)
                    throwTyped("X::AdHoc", {},
                        "This type cannot unbox to a native " +
                        std::string(natFloat ? "number" : "integer") +
                        ": P6opaque, " + el.typeName());
                if (natStr && !hole && !(el.t == VT::Str && el.hashKind.empty()) &&
                    !typeOrSubsetMatches(el, "Str"))
                    throwTyped("X::AdHoc", {},
                        "This type cannot unbox to a native string: P6opaque, " + el.typeName());
                // …and what it stores is the NATIVE value: a NumStr's Num,
                // True's 1, 300 wrapped into an int8 as 44
                if (natNum && !hole) {
                    if (natFloat) {
                        if (el.t != VT::Num || el.isAllomorph() || keepType == "num32")
                            wrapNative(el, keepType == "num32" ? 32 : 64, true, true);
                        el.setNatBits(0); el.natFloat = false;
                    }
                    else {
                        bool sg = true;
                        const int bits = Value::natWidthOfType(keepType, sg);
                        if (el.t != VT::Int || el.isAllomorph() || !el.enumName().empty() ||
                            !el.enumType().empty())
                            el = Value::integer(el.toInt());
                        if (bits > 0) { wrapNative(el, bits, sg); el.setNatBits(0); el.natSigned = false; }
                    }
                }
                // a HOLE (the bare undefined scalar of a never-written
                // slot, not a type object put there) reads as the native
                // type's zero: `my @a; @a[1] = 1; my int @b = @a` is 0, 1
                // (rakudo#2912, S09-typed-arrays/native-*.t)
                if ((natNum || natStr) && el.t == VT::Any) {
                    el = natStr ? Value::str("") : natFloat ? Value::number(0.0) : Value::integer(0);
                    continue;
                }
                // (a defined element is already what the slot stores)
                if (reset || el.t == VT::Nil) el = nilElemDefault(Value::nil(), proto);
                // …and a TYPED one checks it: `my Int @a = 1, "x"` throws
                if (!want.empty() && !reset && !objectIsA(el, wantCls)) {
                    coerceElemValue(*this, want, el);
                    checkElemType(want, el, tname);
                }
                if (smileyCk) checkElemSmiley(tname, want, el);   // `my Int:D @x = Nil` dies
            }
        }
        // PACKED-ARRAY-PLAN: a full-width `int`/`num` array whose every
        // element came out a plain machine Int (Num) — the Value
        // `Value::integer(x)` (`number(x)`) would be, nothing else set —
        // is stored as words, when nothing else holds the container's
        // storage (so the refill's identity has no other observer). It
        // unpacks to exactly those Values the first time anything asks
        // for them as Values.
        if (!packedNow && noWorkers && isAssign && rhs.t != VT::Nil && nv.arr() && lv->t == VT::Array &&
            lv->payloadUnique() && !lv->elemDefault() && !lv->shape() &&
            (keepType == "int" || keepType == "int64" || keepType == "num" || keepType == "num64")) {
            const bool asNum = keepType[0] == 'n';
            bool all = true;
            for (auto& el : *nv.arr())
                if (!plainWordValue(el, asNum)) { all = false; break; }
            if (all) {
                auto pa = makePayload<PackedArr>();
                pa->isNum = asNum;
                pa->w.reserve(nv.arr()->size());
                for (auto& el : *nv.arr()) pa->w.push_back(el.i);   // (`i` and `n` share one word)
                nv.setPacked(pa);
                packedNow = true;
            }
        }
        // …and an UNTYPED one packs itself, on the same terms, when every
        // element is a plain Num (selfPack, JSC-VALUES-2026-11-07)
        if (!packedNow && noWorkers && isAssign && rhs.t != VT::Nil && keepType.empty() && !keepDefault && nv.arr() &&
            lv->t == VT::Array && lv->payloadUnique() && !lv->elemDefault() && !lv->shape() && lv->hashKind.empty())
            packedNow = selfPack(nv);
        // `=` REFILLS the same container (Raku identity): anything bound
        // to @a — a `-> $x` capture, `:=` alias, closure — tracks the change.
        // When the coerced buffer has NO other owner (coerceArray built it
        // fresh, which is every ordinary `@a = list`), its contents MOVE in
        // O(1) instead of being copied a second time — `my @rows =
        // $text.split("\n").map(…)` over 85k rows paid a full elementwise
        // copy here for a buffer about to be thrown away. A shared buffer
        // (a lazy RHS passes its own arr through) still copies: moving out
        // of it would gut the list the RHS still holds.
        if (packedNow) whichCarry(*lv, nv);   // (lv's storage had no other holder: nv's words replace it, and are that Array)
        else if (lv->t == VT::Array && lv->arr() && nv.arr() && lv->arr() != nv.arr()) { raceLen(lv->arr(), RaceAcc::Write);
            // Under the storage's stripe: two threads refilling one array each
            // freed its old buffer, and the second free aborted the process.
            // (A read on another thread takes the element's stripe, not this
            // one, so it may still see the elements mid-refill — the user's
            // race, as an unlocked write is — but swapping the new ones in and
            // freeing the old after the stripe widened that window to a crash.)
            {
                ParStripe ws(*this, lv->arr());
                keptEndsRefill(lv->arr());
                if (nv.payloadUnique()) *lv->arr() = std::move(*nv.arr());
                else                         *lv->arr() = *nv.arr();
            }
            nv.setArr(lv->arrS());
            // …and an Array that was packed when the workers started keeps
            // its body, which answers with the list just refilled: `raceW(lv)
            // = nv` below writing the list in its place freed the body while
            // another thread's refill was reading lv to find it.
            if (!noWorkers && lv->pk_ == PK::Packed) { nv.p_ = lv->p_; nv.pk_ = PK::Packed; }
            // So does its cold block (a `my int @a`'s `of`): writing nv's null
            // there freed it, and the `ofTypeM()` below built another, while
            // the other threads read lv's (every run of eight died).
            if (!noWorkers && lv->x_ && !nv.x_) nv.x_ = lv->x_;
        }
        // A FRESH slot (an attribute a custom BUILD writes first, before
        // any seed) must still own its OWN buffer: storing the coerced
        // value as-is shared the CALLER's array, and the module's later
        // `@!points = @!points.pairs` rewrote the caller's @points
        // (Algorithm::KDimensionalTree's search points turned into
        // index=>point pairs under the caller's feet).
        else if (nv.t == VT::Array && nv.arr() && !nv.payloadUnique()) {
            Value own = Value::array();
            *own.arr() = *nv.arr();
            own.isList = false;
            own.ofTypeM() = nv.ofType();
            nv = own;
        }
        raceW(lv) = nv;
    }
    if (!keepType.empty() && lv->ofType().empty()) lv->ofTypeM() = keepType;
    if (keepDefault && !lv->elemDefault()) lv->elemDefaultM() = keepDefault;
}

// What `%h = …` stores into the `%` container `lvRef` (evalAssign's, and
// `.=`'s into a Hash: assignChecked), and a bind the evalAssign arms before
// it leave: a Map refuses, a Set/Bag/Mix variable takes its one fill, and a
// Hash is refilled where it is, so whatever else holds it sees the new
// contents, keeping its value type, key type, element default and the user
// class it is. `tname`: the container's name, for messages.
void Interpreter::hashStore(Value& lvRef, Value& rhs, bool isAssign, const std::string& tname) {
    Value* lv = &lvRef;
    // A name BOUND to a Map names an immutable container, so assigning a
    // new list of pairs to it is refused outright (sheet HM-14) — it
    // used to replace the Map with a plain Hash and lose the type.
    if (isAssign && lv->t == VT::Hash && lv->hashKind == "Map") throwImmutable(*lv);
    // a plain Hash out of another: what the rest of this comes to, for the
    // entries alone (the container keeps all it says of itself)
    if (int ty; isAssign && plainHashValue(rhs) && !lv->itemized && (ty = elemLanePlain(*lv, true, true)) >= 0 && rhs.hash() != lv->hash()) {
        Value nv = coerceHash(rhs, /*store=*/true, false);
        if (ty) {
            const std::string want = elemTypeOfSpec(lv->ofType());
            const ClassInfo* const cls = classOfTypeName(want);
            const char sm = elemSmileyOf(tname);
            for (auto& kv : *nv.hash()) {
                if (!want.empty() && !objectIsA(kv.second, cls)) { coerceElemValue(*this, want, kv.second); checkElemType(want, kv.second, tname); }
                if (sm) checkElemSmiley(tname, want, kv.second);
            }
        }
        raceKeys(lv->hash(), RaceAcc::Write);
        lv->hash()->takeEntries(std::move(*nv.hash()));
        return;
    }
    static const std::set<std::string> setty = {
        "Set", "SetHash", "Bag", "BagHash", "Mix", "MixHash"};
    std::string keepType = lv->ofType(); // typed container: `my Int %h` keeps Int
    auto keepDefault = lv->elemDefault();    // …and its `is default(…)` element default
    // …and a USER container class keeps its TYPE. `my %h is MyHash = …`
    // declares the variable to BE a MyHash; the assignment replaces the
    // CONTENTS, not the container. Losing it made `%h.^name` answer Hash
    // and `%h ~~ MyHash` False the moment the declaration carried an
    // initialiser — AccountableBagHash's first assertion, with EERPG
    // behind it. (A class with its own STORE never reaches here.)
    std::string keepKind = lv->t == VT::Hash && !lv->hashKind.empty() &&
                           classes_.count(lv->hashKind.str())
                         ? lv->hashKind.str() : std::string();
    if (lv->t == VT::Hash && setty.count(lv->hashKind)) { // my %h is Set = 1,2,3
        // Set/Bag/Mix are immutable — only the initial (empty) fill assigns
        if (lv->hash() && !lv->hash()->empty() &&
            (lv->hashKind == "Set" || lv->hashKind == "Bag" || lv->hashKind == "Mix"))
            throwImmutable(*lv);
        std::string keyT = lv->ofType();
        const bool quant = rhs.t == VT::Hash && rhs.hash() && quantValueType(rhs.hashKind.str());   // (alone, its elements and weights)
        Value nh = makeBaggy(quant ? toList(rhs) : rhs.flatten(), lv->hashKind);
        if (!keyT.empty() && nh.hash()) // parameterized: keys must match `is Bag[Int]`
            for (auto& kv : *nh.hash()) {
                const Value orig = hashEntryKey(nh, kv.first, kv.second);
                if (!typeOrSubsetMatches(orig, keyT))
                    throw RakuError{Value::typeObj("X::TypeCheck::Binding::Parameter"),
                        "Type check failed for " + lv->hashKind + " key; expected " +
                        keyT + " but got " + orig.gist()};
            }
        raceW(lv) = nh;
        lv->ofTypeM() = keyT;
    }
    else {
        // `=` STORES (a Set's pairs land in a plain Hash); `:=` BINDS the
        // right-hand side itself, so `my %s := set <a b>` stays a Set
        bool keepObjKeyed = lv->t == VT::Hash && lv->objKeyed;
        Value nv = coerceHash(rhs, /*store=*/isAssign, keepObjKeyed);
        // a typed hash (`my Int %h = a => "x"`) checks every value in
        if (std::string want = elemTypeOfSpec(keepType); !want.empty() && nv.hash()) {
            const ClassInfo* const cls = classOfTypeName(want);
            for (auto& kv : *nv.hash()) {
                if (!objectIsA(kv.second, cls)) {   // (an instance of the class named needs no more)
                    coerceElemValue(*this, want, kv.second);
                    checkElemType(want, kv.second, tname);
                }
                checkElemSmiley(tname, want, kv.second);   // `my Int:D %h = a => Nil`
            }
        }
        if (lv->t == VT::Hash && lv->hash() && nv.hash() && lv->hash() != nv.hash()) { raceKeys(lv->hash(), RaceAcc::Write);
            // refill in place, keep container identity (coerceHash's copy is taken, not copied again)
            if (nv.payloadUnique()) lv->hash()->takeEntries(std::move(*nv.hash())); else *lv->hash() = *nv.hash();
            nv.setHash(lv->hashS());
        }
        raceW(lv) = nv;
        if (keepObjKeyed) lv->objKeyed = true; // the shape survives refills
        // a COERCION key type (`my %h{Int(Str)} = "10" => 42`): every key
        // is coerced on the way in, as a single-key store does
        if (keepObjKeyed && lv->hash()) {
            Value probe = *lv; if (probe.ofType().empty()) probe.ofTypeM() = keepType;
            const std::string kt = objHashKeyType(probe);
            if (!kt.empty() && kt.back() == ')' && kt.find('(') != std::string::npos) {
                std::vector<std::pair<Value, Value>> ents;
                for (auto& kv : *lv->hash())
                    ents.push_back({hashEntryKey(*lv, kv.first, kv.second), kv.second});
                lv->hash()->clear();
                for (auto& e : ents) {
                    Value k = e.first;
                    checkObjHashKey(probe, k);
                    const std::string key = hashSubKey(k, &probe);
                    Value stored = k; stored.itemized = false;
                    lv->hash()->setObjKey(key, stored);
                    Value sv = e.second;
                    if (sv.hasPairKey()) sv.setPairKey(stored);
                    (*lv->hash())[key] = sv;
                }
            }
        }
    }
    if (!keepType.empty() && lv->ofType().empty()) lv->ofTypeM() = keepType;
    if (keepDefault && !lv->elemDefault()) lv->elemDefaultM() = keepDefault;
    if (!keepKind.empty() && lv->t == VT::Hash) lv->hashKind = keepKind;
}

// '@' or '%' when `v` is an Array or a Hash ITSELF, the container a store
// fills: no item (a Scalar holding one), no List, Seq, Junction or Map.
char Interpreter::selfContainer(const Value& v) {
    if (v.itemized || !v.hashKind.empty()) return 0;
    if (v.t == VT::Array && v.arr() && !v.isList && !isJunction(v)) return '@';
    return v.t == VT::Hash && v.hash() ? '%' : 0;
}

// What `X .= m` stores into X: `v` is what the method answered, `invVal` what
// X evaluated to. (evalMethodCall's `.=`, and a hyper `»op=»` into a variable.)
// `$x OP= Nil` and `$x .= m` answering one, for a variable or a `$!x`: what
// `$x = Nil` does, whose arms know the default it goes back to.
Value Interpreter::storeNil(const VarExpr* v, bool sink) {
    Assign set;
    set.op = "="; set.simpleSlot = 0;
    auto to = std::make_unique<VarExpr>(v->name);
    to->nativeStrRead = v->nativeStrRead;
    set.target = std::move(to);
    set.value = std::make_unique<VarExpr>("$\x01v");
    Value out;
    elemStoreHeld(&set, Value::nil(), nullptr, Value(), out, sink);
    return out;
}
Value Interpreter::assignChecked(Expr* target, Value v, const Value* invVal) {
    // `(Foo.new) .= meth`: an invocant with no container behind it is an
    // OBJECT, and assigning to an object is its STORE (Rakudo's assign to a
    // non-container) — the invocant is already evaluated, so it is not re-run
    // (…parenthesized too: `(my class Foo {…}.new).=foo`)
    std::function<bool(Expr*)> freshObj = [&](Expr* t) -> bool {
        if (t->kind == NK::ListExpr && static_cast<ListExpr*>(t)->items.size() == 1)
            return freshObj(static_cast<ListExpr*>(t)->items[0].get());
        if (t->kind == NK::Call || t->kind == NK::Unary) return true;   // (a `do`/declaration term too)
        if (t->kind != NK::MethodCall) return false;
        const std::string& mn = static_cast<MethodCall*>(t)->method;
        return mn == "new" || mn == "bless" || mn == "clone" || mn == "CREATE";
    };
    // …and the answer is the OBJECT the value was stored into, as an
    // assignment answers its target
    if (invVal && target && freshObj(target) &&
        invVal->t == VT::Object && invVal->obj() && invVal->obj()->cls &&
        invVal->obj()->cls->findMethod("STORE")) {
        methodCall(*invVal, "STORE", ValueList{v});
        return *invVal;
    }
    // `(@a.self) .= lc` — `.self` answers its invocant, container and all, so
    // the store is `@a .= lc`'s (inplace.t). (Of a `$` variable it answers the
    // value: `$x.self .= uc` has no container to write.)
    {
        Expr* it = target;
        if (it && it->kind == NK::ListExpr && static_cast<ListExpr*>(it)->items.size() == 1)
            it = static_cast<ListExpr*>(it)->items[0].get();
        if (it && it->kind == NK::MethodCall) {
            auto* sm = static_cast<MethodCall*>(it);
            if (sm->method == "self" && sm->args.empty() && !sm->meta && !sm->hyper && !sm->methodExpr &&
                sm->inv && sm->inv->kind == NK::VarExpr &&
                std::strchr("@%", static_cast<VarExpr*>(sm->inv.get())->name.c_str()[0]))
                target = sm->inv.get();
        }
    }
    // `@a .= sort .= reverse`: the first `.=` has run, and what it wrote is the
    // second one's target. (Taken as an lvalue it would run again.)
    while (target && target->kind == NK::MethodCall && static_cast<MethodCall*>(target)->mutate &&
           !static_cast<MethodCall*>(target)->hyper && static_cast<MethodCall*>(target)->inv)
        target = static_cast<MethodCall*>(target)->inv.get();
    // A parenthesised list target distributes: `($a, $b) .= reverse` is the
    // mutating form of `($a, $b) = ($a, $b).reverse`, and lvalue() has nothing
    // to hand back for the list itself.
    if (target && target->kind == NK::ListExpr) {
        assignListTarget(static_cast<ListExpr*>(target), v);
        return v;
    }
    // `$s<a> .= not`, `@!l[0] .= Str`: an element of a container that judges its stores
    if (target && target->kind == NK::Index) {
        auto* ix = static_cast<Index*>(target);
        if (Value out; sliceTake(ix, v, out)) return out;
        const NK k = ix->index ? ix->index->kind : NK::ListExpr;
        if ((k == NK::IntLit || k == NK::StrLit || k == NK::VarExpr) && !ix->multiDim && !ix->semicolonSub && !ix->zen &&
            ix->adverb.empty() && ix->base && elemLaneKey(ix->index.get()) == 0 && elemLaneBase(ix->base.get()))
            if (Value* c = elemLanePlace(ix->base.get()); c && (c->t == VT::Hash || c->t == VT::Array) && !rtElemPlain(*c, ix->isHash)) {
                Value home = *c;
                return rtElemStore(home, subscriptKey(ix->index.get()), ix->isHash, std::move(v),
                                   containerNameOf(ix->base.get(), ix->isHash ? '%' : '@').c_str());
            }
    }
    // `X .= m` stores what `X = X.m` stores. An `@` or `%` variable is filled
    // where it is, by the routine `=` fills it with (arrayStore, hashStore):
    // whatever else holds the container sees the new contents, and its element
    // type, default and nativeness check what goes in. `@a .= repeated` stores
    // an Array, not the Seq the method answered, and `%h .= Hash` a Hash.
    // (t/siblings/families/dot-assign-stores-as-assign)
    char fill = 0;          // '@' / '%': the target names an Array / a Hash itself
    Value* lv = nullptr;
    const ClassAttr* at = nullptr;   // the `$` attribute the target is, whose declaration judges the value
    Value held;             // …one that nothing here names (`f() .= head(2)`): the invocant's value is it
    if (target && target->kind == NK::VarExpr) {
        const std::string& nm = static_cast<VarExpr*>(target)->name;
        // (a SHAPED array is already the Array it will be — coercing it would
        // flatten its rows: `my @c[2;2] .= new(:shape(2,2), …)`)
        if (!nm.empty() && nm[0] == '@' && !(v.t == VT::Array && v.shape())) fill = '@';
        else if (!nm.empty() && nm[0] == '%') fill = '%';
        // …and a `$` ITEMIZES it, as `=` does: `$x .= split(',')` is `$(…)` (rakudo#3621)
        else if (!nm.empty() && nm[0] == '$' && (v.t == VT::Array || v.t == VT::Hash || v.t == VT::Range)) v.itemized = true;
    }
    // Any other target is judged by what it EVALUATED to, not by how it is
    // written: an accessor of an `@`/`%` attribute, a method or a sub that
    // answers the Array, a sigilless name, `$x.self`. An Array or a Hash that
    // is no item takes the store into itself (selfContainer), through the
    // value: it shares the container's storage, and nothing runs a second
    // time to find a slot. An element (an Index) is a scalar container
    // whatever it holds. So is a `$` attribute, which holds an Array without
    // the item flag: a method call asks lvalue() whether it named one.
    else if (target && invVal && target->kind != NK::Index && (fill = selfContainer(*invVal))) {
        if (target->kind == NK::MethodCall) {
            tctx().lastLvalueAttr = nullptr;
            try { lv = lvalue(target); } catch (RakuError&) { lv = nullptr; }   // (a read-only route to it is still the Array)
            if (lv && tctx().lastLvalueAttr) { fill = 0; at = tctx().lastLvalueAttr; }
            // …and the slot is used when it is that very Array's (a typed or a packed attribute's own)
            else if (lv && (lv->itemized || lv->t != invVal->t ||
                            (fill == '@' ? lv->arr() != invVal->arr() : lv->hash() != invVal->hash()))) lv = nullptr;
            tctx().lastLvalueAttr = nullptr;
        }
        if (fill && !lv) { held = *invVal; lv = &held; }
    }
    // What is left stores into a scalar container, which holds a list as ONE
    // item: `$o.x .= grep(…)` on a `has $.x is rw`, `rw-sub() .= sort`.
    if (!fill && target && target->kind != NK::VarExpr && target->kind != NK::Index && target->kind != NK::ListExpr &&
        (v.t == VT::Array || v.t == VT::Hash || v.t == VT::Range)) v.itemized = true;
    if (fill) {
        if (!lv) lv = lvalue(target);
        if (lv != &held && lv->readonly) throwNotWritable(*lv);
        v.readonly = v.immutableBind = false;                 // the flag marks the container, not the value
        // (the method answered the container itself: `@a .= push(4)`, `.= self`)
        const bool same = lv->t == v.t && !v.isList && !v.itemized &&
                          (fill == '@' ? v.arr() && lv->arr() == v.arr() : v.hash() && lv->hash() == v.hash());
        if (same) return *lv;
        v.itemized = false;
        if (fill == '%') hashStore(*lv, v, true, containerNameOf(target, '%'));
        else if (lv->shape() && !lv->shape()->empty()) rtShapedStore(*lv, coerceArray(v), lv->ofType());   // (read before the rows are reset)
        else { refuseLazyNative(*lv, v); arrayStore(*lv, v, true, false, containerNameOf(target, '@')); }
        // (a store that replaced the held copy's storage, a Junction's or a Blob's, fills the Array from it)
        if (lv == &held && fill == '@' && held.arr() && invVal->arr() && held.arr() != invVal->arr()) *invVal->arr() = *held.arr();
        if (lv == &held && fill == '%' && held.hash() && invVal->hash() && held.hash() != invVal->hash()) *invVal->hash() = *held.hash();
        return *lv;
    }
    if (target && target->kind == NK::Index) tctx().lastLvalueElemType.clear();
    else if (target && target->kind == NK::NameTerm && invVal && invVal->t == VT::Type) refuseTypeMutate(*invVal);   // `C .= new`: a type object is no container
    // (a Nil resets a scalar to its default, as `=` has it: that assignment)
    if (v.t == VT::Nil && target && target->kind == NK::VarExpr && !static_cast<VarExpr*>(target)->declare &&
        static_cast<VarExpr*>(target)->name[0] == '$' && static_cast<VarExpr*>(target)->name != "$_") return storeNil(static_cast<VarExpr*>(target), false);
    if (!lv) {
        tctx().lastLvalueAttr = nullptr;
        lv = lvalue(target);
        if (target && (target->kind == NK::MethodCall || target->kind == NK::VarExpr)) at = tctx().lastLvalueAttr;
        tctx().lastLvalueAttr = nullptr;
    }
    ClassInfo* const atCls = at ? tctx().lastLvalueAttrCls : nullptr;
    if (lv) {
        // `with @a { .=uc }` — the topic IS @a (or the Hash): the store fills it
        if (target && target->kind == NK::VarExpr && static_cast<VarExpr*>(target)->name == "$_" && tctx().cur)
            if (const char topicFill = selfContainer(*lv)) {
                Env* own = nullptr;
                tctx().cur->findRaw("$_", &own);
                if (own && own->ex && own->ex->topicBindsArray) {
                    v.readonly = v.immutableBind = v.itemized = false;   // (the `$_` itemizing above is a scalar's)
                    if (topicFill == '%') hashStore(*lv, v, true, "$_");
                    else arrayStore(*lv, v, true, false, "$_");
                    return *lv;
                }
            }
        if (lv->readonly) throwNotWritable(*lv);
        v.readonly = v.immutableBind = false;                 // the flag marks the container, not the value
        // a native converts or refuses what it is given, as `=` into it does:
        // `$i .= Str` and `@ints[0] .= Str` die
        const int nb = lv->natBits(); const bool ns = lv->natSigned, nf = lv->natFloat;
        if (nb) { nativeUndefCheck(v, nullptr, lv); nativeAssignCheck(v, nb, nf, containerNameOf(target, '$'), ns); }
        // …and a typed one checks it: `my Int $x = 5; $x .= Str` kept "5"
        else if (at) attrSuits(*at, atCls, v);
        else if (target && target->kind == NK::VarExpr && static_cast<VarExpr*>(target)->name[0] == '$') enforceTypedAssign(static_cast<VarExpr*>(target), v);
        if (target && target->kind == NK::Index)
            if (std::string t = std::exchange(tctx().lastLvalueElemType, {}); !t.empty() && !typeNameLead(t[0]) && isNativeTypeName(t))
                nativeElemStore(t, v, 'o', tctx().lastLvalueElemIdx);
        // a Proxy (a `take-rw` element as the topic) STOREs, as `=` does
        if (lv->t == VT::Hash && lv->hashKind == "Proxy" && lv->hash() && lv->hash()->count("STORE")) {
            Value stored = *lv;
            if (wholeProxy(stored)) v.itemized = false;
            proxyStore(stored, v);
            return deproxy(stored);
        }
        slotStore(lv, std::move(v));
        if (nb) wrapNative(*lv, nb, ns, nf);
        return slotRead(lv);
    }
    return v;
}

// The packed-store lane (simpleSlot 7): `@a[$i] = EXPR` writes the word when
// @a is still packed, the subscript is in range and EXPR's value is a plain
// machine Int (Num, for a `num` array) — what the boxed element would have
// held. False before EXPR is evaluated for any other array, and after it for
// any other value: packedStoreShape held EXPR to an expression with no effects,
// so the general path's second evaluation of it answers the same value. Off
// while worker threads run (a word written there could race the unpack).
// `@m[$i; $j] = EXPR` takes it too, into a shaped array's packed row; and
// `+=`, `-=`, `*=` take it when the result is a word again (an Int that
// overflows, a mixed Int and Num, a user's `infix:<+>` go the general way).
bool Interpreter::packedElemStore(Assign* a, Value& out) {
    auto* ix = static_cast<Index*>(a->target.get());
    if (parallelMode_ && liveWorkers_.load(std::memory_order_relaxed) > 0) return false;
    const char op = opEq(a->op, "=") ? '=' : a->op[0];   // packedStoreShape allowed = += -= *=
    // (a user operator is asked for by the name written: `×=` is `&infix:<×>`'s)
    if (op != '=' && g_lexShadowMask.load(std::memory_order_relaxed) &&
        lexShadowPossible(a->uniSpelled ? a->written().substr(0, a->written().size() - 1) : std::string(1, op)))
        return false;
    size_t i;
    PackedArr* pa = packedWordAt(ix, i, op == '=');
    if (!pa) return false;
    Value v = eval(a->value.get());
    v.readonly = v.immutableBind = false;
    if (v.natBits() == 64 && (pa->isNum ? v.natFloat : v.natSigned && !v.natFloat)) dropNativeTags(v);
    // (an int array holds True as 1; an untyped one that packed itself holds True)
    if (!pa->isNum && !pa->selfPacked && v.t == VT::Bool) v = Value::integer(v.b ? 1 : 0);
    if (!plainWordValue(v, pa->isNum)) return false;
    // past the end (an `=` only): the gap holds the native default, 0 or 0e0,
    // whose bits are all zero — as `my int @a; @a[3] = 7` is (0, 0, 0, 7)
    if (i >= ((size_t)1 << 20)) growToIndexCheck((long long)i);   // (an index past the machine's memory)
    if (i >= pa->w.size()) pa->w.resize(i + 1, 0);
    if (op != '=') {
        if (pa->isNum) {
            double d; std::memcpy(&d, &pa->w[i], 8);
            v.n = op == '+' ? d + v.n : op == '-' ? d - v.n : d * v.n;
        } else {
            const long long w = (long long)pa->w[i];
            long long r;
            if (op == '+' ? add_ovf(w, v.i, &r) : op == '-' ? sub_ovf(w, v.i, &r) : mul_ovf(w, v.i, &r))
                return false;
            v.i = r;
        }
    }
    if (pa->isNum) std::memcpy(&pa->w[i], &v.n, 8);
    else pa->w[i] = v.i;
    if (anyRwLinks_) rwWriteThrough(a->target.get());
    out = std::move(v);
    return true;
}
// `@a[$i]++`, `--@m[$i; $j]` on a packed array: the word steps, as
// plainIntStepTarget steps a boxed element's Int (a Num by 1e0). False, with
// nothing touched, for any other target and on an Int overflow.
bool Interpreter::packedStep(Unary* u, Value& out) {
    Expr* t = u->operand.get();
    if (t->kind != NK::Index || (parallelMode_ && liveWorkers_.load(std::memory_order_relaxed) > 0)) return false;
    auto* ix = static_cast<Index*>(t);
    if (ix->multiDim ? !shapedLaneShape(ix) : !packedIndexShape(ix)) return false;
    size_t i;
    PackedArr* pa = packedWordAt(ix, i);
    if (!pa) return false;
    const bool up = u->op[0] == '+';
    const Value old = pa->at(i);
    if (pa->isNum) {
        const double d = old.n + (up ? 1.0 : -1.0);
        std::memcpy(&pa->w[i], &d, 8);
    } else {
        long long r;
        if (up ? add_ovf(old.i, 1, &r) : sub_ovf(old.i, 1, &r)) return false;
        pa->w[i] = r;
    }
    if (anyRwLinks_) rwWriteThrough(t);
    out = u->postfix ? old : pa->at(i);
    return true;
}

// The innermost row `@m[$i; …; $k]` names in a shaped array, and the position
// in it: @m a plain lexical shaped Array, every subscript an Int literal or a
// plain lexical holding a machine Int inside its dimension, one per dimension.
// Null for anything else, which the general walk answers (its errors are its
// own). Evaluates nothing that has effects. The lanes below call it for the
// shape shapedLaneShape decided.
const Value* Interpreter::shapedLeafRow(Index* ix, size_t& at, bool forWrite) {
    auto* bve = static_cast<VarExpr*>(ix->base.get());
    Value* bp = padPtr(bve);
    if (!bp) bp = tctx().cur->find(bve->name);
    if (!bp || bp->t != VT::Array || !bp->hashKind.empty() || bp->elemDefault() || bp->ext() ||
        (forWrite && bp->readonly))
        return nullptr;
    const auto& shape = bp->shape();
    const auto& dims = static_cast<ListExpr*>(ix->index.get())->items;
    if (!shape || shape->size() != dims.size()) return nullptr;
    const Value* node = bp;
    for (size_t d = 0; d < dims.size(); d++) {
        Expr* de = dims[d].get();
        long long i;
        if (de->kind == NK::IntLit) i = static_cast<IntLit*>(de)->v;
        else {
            auto* ive = static_cast<VarExpr*>(de);
            Value* ip = padPtr(ive);
            if (!ip) ip = tctx().cur->find(ive->name);
            if (!ip || ip->t != VT::Int || ip->big() || !ip->hashKind.empty()) return nullptr;
            i = ip->i;
        }
        if (i < 0 || i >= (*shape)[d]) return nullptr;
        if (d + 1 == dims.size()) { at = (size_t)i; return node; }
        if (node->t != VT::Array || node->pk_ != PK::List) return nullptr;
        const ValueList* l = node->arr();
        if ((size_t)i >= l->size()) return nullptr;
        node = &(*l)[(size_t)i];
    }
    return nullptr;
}
// `@m[$i; $j]` read in that shape: a packed row answers from its words, a
// boxed one with the element itself — what the general walk hands back for
// one scalar subscript per dimension, without building its result list.
bool Interpreter::shapedElemRead(Index* ix, Value& out) {
    size_t at;
    const Value* row = shapedLeafRow(ix, at, false);
    if (!row || row->t != VT::Array) return false;
    if (row->packedLive()) {
        const PackedArr* pa = row->packed();
        if (at >= pa->w.size()) return false;
        out = pa->at(at);
        return true;
    }
    if (row->pk_ != PK::List && row->pk_ != PK::Packed) return false;   // (an unpacked row reads its Values)
    const ValueList* l = row->arr();
    if (at >= l->size()) return false;
    const Value& slot = (*l)[at];
    ParStripe rs(*this, &slot);   // the torn-copy contract, as the 1-D read keeps it
    out = slot;
    return true;
}
// The syntax both lanes need: `@name[A; B; …]` with no adverb, two or more
// subscripts, each an Int literal or a plain `$` lexical.
bool Interpreter::shapedLaneShape(const Index* ix) {
    if (ix->isHash || !ix->multiDim || ix->semicolonSub || ix->zen || !ix->adverb.empty() || !ix->base ||
        ix->base->kind != NK::VarExpr || !ix->index || ix->index->kind != NK::ListExpr)
        return false;
    auto* bv = static_cast<const VarExpr*>(ix->base.get());
    if (bv->declare || bv->name.size() < 2 || bv->name[0] != '@' ||
        !(nameLetterAt(bv->name, 1) || bv->name[1] == '_'))
        return false;
    const auto& dims = static_cast<const ListExpr*>(ix->index.get())->items;
    if (dims.size() < 2) return false;
    for (auto& de : dims) {
        if (de->kind == NK::IntLit) {
            if (!static_cast<const IntLit*>(de.get())->big.empty()) return false;
            continue;
        }
        if (de->kind != NK::VarExpr) return false;
        auto* ve = static_cast<const VarExpr*>(de.get());
        if (ve->declare || ve->name.size() < 2 || ve->name[0] != '$' ||
            !(nameLetterAt(ve->name, 1) || ve->name[1] == '_'))
            return false;
    }
    return true;
}

// Whether an if/unless/with reads a condition's VALUE rather than only its
// truth (IfStmt::condValueUsed): a binder on a branch or on its else, or a
// branch body whose lone placeholder — or implicit @_ — receives the value.
// These are the only readers of `cv`/`lastCond` in exec's IfStmt arm.
bool ifCondValueUsed(const IfStmt* is) {
    if (!is->thenVar.empty() || !is->elseVar.empty() || !is->elseParams.empty()) return true;
    for (auto& v : is->branchVars) if (!v.empty()) return true;
    for (auto& p : is->branchParams) if (!p.empty()) return true;
    for (auto& br : is->branches) {
        if (!br.second) continue;
        if (!computePlaceholders(br.second->stmts).empty()) return true;
        std::set<std::string> ph2;
        for (auto& s2 : br.second->stmts) collectPHStmt(s2.get(), ph2);
        if (ph2.count("@_")) return true;
    }
    return false;
}

bool isDimslipIndex(const Expr* e) {
    if (!e || e->kind != NK::Index) return false;
    auto* ix = static_cast<const Index*>(e);
    if (!ix->index || ix->multiDim) return false;
    auto isSlip = [](const Expr* x) {
        return x->kind == NK::Unary && static_cast<const Unary*>(x)->op == "dimslip";
    };
    if (isSlip(ix->index.get())) return true;
    // `@a[|| (0,1), 1]` — the slip heads a list of further dimensions
    if (ix->index->kind == NK::ListExpr) {
        auto& items = static_cast<const ListExpr*>(ix->index.get())->items;
        return !items.empty() && isSlip(items[0].get());
    }
    return false;
}
// Does this assignment's initializer (syntactically) run a `start`? Cached per node.
bool assignSpawns(const Assign* a) {
    static std::mutex mu;
    static std::unordered_map<const Assign*, bool> cache;
    {
        std::lock_guard<std::mutex> lk(mu);
        auto it = cache.find(a);
        if (it != cache.end()) return it->second;
    }
    std::set<std::string> calls;
    spCallsE(a->value.get(), calls);
    bool r = calls.count("start") > 0 || calls.count("CORE::start") > 0;   // (CORE:: when the unit has a `sub start`)
    std::lock_guard<std::mutex> lk(mu);
    cache[a] = r;
    return r;
}

// The placeholder collectors (`$^a`, `$:n`, `@_`, `$!attr` references): run when
// a block is declared, not per evaluation, so they live here rather than with
// the evaluator in InterpreterCore.cpp.
// The order `$:name` placeholders are first met in, while computePlaceholders
// is listing them: Rakudo lists the named ones as they appear in the source
// (`{ $:c ~ $:a }` is `(:$c!, :$a!)`), where the positional ones sort.
static thread_local std::vector<std::string>* phNamedOrder_ = nullptr;

static void addIfPlaceholder(const std::string& name, std::set<std::string>& out) {
    if (name.size() > 2 && (name[1] == '^' || name[1] == ':')) { // $^a positional, $:n named
        if (name[1] == ':' && phNamedOrder_ &&
            std::find(phNamedOrder_->begin(), phNamedOrder_->end(), name) == phNamedOrder_->end())
            phNamedOrder_->push_back(name);
        out.insert(name);
    }
    else if (name == "@_" || name == "%_") out.insert(name); // implicit slurpies — consumers filter
    else if (name.size() > 2 && name[1] == '!' &&
             (nameLetterAt(name, 2) || name[2] == '_'))
        out.insert(name); // $!attr — attribute references; placeholder consumers filter these
}
void collectPHExpr(const Expr* e, std::set<std::string>& out) {
    if (!e) return;
    switch (e->kind) {
        case NK::VarExpr: addIfPlaceholder(static_cast<const VarExpr*>(e)->name, out); break;
        case NK::Binary: collectPHExpr(static_cast<const Binary*>(e)->lhs.get(), out);
                         collectPHExpr(static_cast<const Binary*>(e)->rhs.get(), out); break;
        case NK::Unary: collectPHExpr(static_cast<const Unary*>(e)->operand.get(), out); break;
        case NK::Assign: collectPHExpr(static_cast<const Assign*>(e)->target.get(), out);
                         collectPHExpr(static_cast<const Assign*>(e)->value.get(), out); break;
        case NK::Call: { auto* c = static_cast<const Call*>(e); collectPHExpr(c->callee.get(), out);
                         for (auto& a : c->args) collectPHExpr(a.get(), out); break; }
        case NK::MethodCall: { auto* m = static_cast<const MethodCall*>(e); collectPHExpr(m->inv.get(), out);
                         for (auto& a : m->args) collectPHExpr(a.get(), out); break; }
        case NK::Index: collectPHExpr(static_cast<const Index*>(e)->base.get(), out);
                        collectPHExpr(static_cast<const Index*>(e)->index.get(), out); break;
        case NK::Ternary: { auto* t = static_cast<const Ternary*>(e); collectPHExpr(t->cond.get(), out);
                         collectPHExpr(t->then.get(), out); collectPHExpr(t->els.get(), out); break; }
        case NK::Range: collectPHExpr(static_cast<const RangeExpr*>(e)->from.get(), out);
                        collectPHExpr(static_cast<const RangeExpr*>(e)->to.get(), out); break;
        case NK::Pair: {
            auto* p = static_cast<const PairExpr*>(e);
            if (p->keyExpr) collectPHExpr(p->keyExpr.get(), out);
            collectPHExpr(p->value.get(), out); break;
        }
        case NK::ListExpr: for (auto& it : static_cast<const ListExpr*>(e)->items) collectPHExpr(it.get(), out); break;
        // `{0 <= $^x < 0.3 ?? 0 !! 1}` — a chained comparison's operands carry
        // placeholders too; without this the block had arity 0 and $^x was Any
        // (Math::NIntegrate's step-function integrand integrated to 0)
        case NK::ChainExpr: for (auto& it : static_cast<const ChainExpr*>(e)->operands) collectPHExpr(it.get(), out); break;
        case NK::ArrayLit: for (auto& it : static_cast<const ArrayLit*>(e)->items) collectPHExpr(it.get(), out); break;
        case NK::HashLit: for (auto& it : static_cast<const HashLit*>(e)->items) collectPHExpr(it.get(), out); break;
        case NK::InterpStr: for (auto& it : static_cast<const InterpStr*>(e)->parts) collectPHExpr(it.get(), out); break;
        case NK::SubstLit: { auto* sl = static_cast<const SubstLit*>(e); // $^a lives in the raw pattern/repl text
            auto scan = [&](const std::string& str) {
                for (size_t i = 0; i + 2 < str.size(); i++)
                    if (str[i] == '$' && str[i + 1] == '^' && ascii::isalpha((unsigned char)str[i + 2])) {
                        size_t j = i + 2; std::string nm = "$^";
                        while (j < str.size() && (ascii::isalnum((unsigned char)str[j]) || str[j] == '_')) nm += str[j++];
                        out.insert(nm);
                    }
            };
            scan(sl->pattern); scan(sl->repl); break; }
        case NK::RegexLit: { // and in a plain regex literal, the same way
            // (but a block inside its code has them for itself: `/ a { @x.sort({ $^b <=> $^a }) } /`)
            const std::string& str = static_cast<const RegexLit*>(e)->pattern;
            int depth = 0;
            for (size_t i = 0; i + 2 < str.size(); i++)
                if (str[i] == '\\') i++;
                else if (str[i] == '{') depth++;
                else if (str[i] == '}') { if (depth) depth--; }
                else if (depth < 2 && str[i] == '$' && str[i + 1] == '^' && ascii::isalpha((unsigned char)str[i + 2])) {
                    size_t j = i + 2; std::string nm = "$^";
                    while (j < str.size() && (ascii::isalnum((unsigned char)str[j]) || str[j] == '_')) nm += str[j++];
                    out.insert(nm);
                }
            break; }
        default: break; // do NOT descend into nested BlockExpr (own scope)
    }
}
void collectPHStmt(const Stmt* s, std::set<std::string>& out) {
    if (!s) return;
    switch (s->kind) {
        case NK::ExprStmt: collectPHExpr(static_cast<const ExprStmt*>(s)->e.get(), out); break;
        case NK::ReturnStmt: collectPHExpr(static_cast<const ReturnStmt*>(s)->value.get(), out); break;
        case NK::Block: for (auto& st : static_cast<const Block*>(s)->stmts) collectPHStmt(st.get(), out); break;
        case NK::IfStmt: { auto* i = static_cast<const IfStmt*>(s);
            for (auto& br : i->branches) { collectPHExpr(br.first.get(), out); collectPHStmt(br.second.get(), out); }
            if (i->elseBlock) collectPHStmt(i->elseBlock.get(), out); break; }
        case NK::WhileStmt: collectPHExpr(static_cast<const WhileStmt*>(s)->cond.get(), out);
                            collectPHStmt(static_cast<const WhileStmt*>(s)->body.get(), out); break;
        case NK::ForStmt: { auto* fs = static_cast<const ForStmt*>(s);
            collectPHExpr(fs->list.get(), out);
            // A block-form loop's placeholders are ITS parameters: `gather { for
            // <a b> { take $^v } }` hands $^v to the loop block, not to the gather's
            // (which then demanded an argument nobody passes). Only the modifier
            // form, which has no block of its own, shares them. Attribute
            // references are the class's wherever they sit, so they still count.
            if (fs->modifier) collectPHStmt(fs->body.get(), out);
            else {
                std::set<std::string> inner;
                collectPHStmt(fs->body.get(), inner);
                for (auto& n : inner) if (n.size() > 1 && n[1] == '!') out.insert(n);
            }
            break; }
        // `EXPR given $^n % 64` — a statement-modifier given/with: BOTH sides may
        // carry placeholders (Digest::SHA3's ROL64 is written exactly this way).
        // Only the MODIFIER form: a block given owns its own scope.
        case NK::GivenStmt: { auto* g = static_cast<const GivenStmt*>(s);
            if (g->modifier) {
                collectPHExpr(g->topic.get(), out);
                if (g->body) for (auto& st : g->body->stmts) collectPHStmt(st.get(), out);
            }
            break; }
        default: break;
    }
}

// The first placeholder written in a routine's OWN statements — nested blocks
// keep theirs — counting `@_` and `%_`, which a signature also forbids
// (`sub f($a) { %_ }` is X::Signature::Placeholder). "" when there is none.
std::string firstOwnPlaceholder(const std::vector<StmtPtr>& body, const std::set<std::string>& paramNames) {
    std::set<std::string> ph;
    auto* savedOrder = phNamedOrder_;
    std::vector<std::string> namedOrder;
    phNamedOrder_ = &namedOrder;
    try {
        for (auto& s : body) {
            if (!s || s->kind == NK::Block || s->kind == NK::ForStmt || s->kind == NK::WhileStmt ||
                s->kind == NK::LoopStmt || s->kind == NK::RepeatStmt || s->kind == NK::IfStmt ||
                s->kind == NK::GivenStmt || s->kind == NK::WhenStmt) continue;
            collectPHStmt(s.get(), ph);
        }
    }
    catch (...) { phNamedOrder_ = savedOrder; throw; }
    phNamedOrder_ = savedOrder;
    // (a body that DECLARES `my @_` / `my %_` names its own variable)
    std::set<std::string> declared = paramNames;   // `sub MAIN(*@_, *%_)` names them
    for (auto& s : body) {
        Expr* e = s && s->kind == NK::ExprStmt ? static_cast<ExprStmt*>(s.get())->e.get() : nullptr;
        if (e && e->kind == NK::Assign) e = static_cast<Assign*>(e)->target.get();
        if (e && e->kind == NK::VarExpr && static_cast<VarExpr*>(e)->declare)
            declared.insert(static_cast<VarExpr*>(e)->name);
        if (s && s->kind == NK::VarDecl) for (auto& dn : static_cast<VarDecl*>(s.get())->names) declared.insert(dn);
    }
    for (auto& n : ph)
        if (((n == "@_" || n == "%_") && !declared.count(n)) || (n.size() > 2 && n[1] == '^')) return n;
    return "";
}

// Which implicit argument lists a body without a signature reads, as
// CodeInfo::implicitArgs records them: 1 = `@_`, 2 = `%_`. (Codegen gives such
// a sub the `*@_` and `*%_` these mean.)
unsigned bodyImplicitArgs(const std::vector<StmtPtr>& body) {
    std::set<std::string> ph;
    for (auto& s : body) collectPHStmt(s.get(), ph);
    return (ph.count("@_") ? 1u : 0u) | (ph.count("%_") ? 2u : 0u);
}

std::vector<std::string> computePlaceholders(const std::vector<StmtPtr>& body) {
    std::set<std::string> ph;
    std::vector<std::string> namedOrder;
    auto* savedOrder = phNamedOrder_;
    phNamedOrder_ = &namedOrder;
    try { for (auto& s : body) collectPHStmt(s.get(), ph); }
    catch (...) { phNamedOrder_ = savedOrder; throw; }
    phNamedOrder_ = savedOrder;
    // the positional ones sorted (std::set is), then the named ones in the
    // order they appear — the order Rakudo's signature lists them in. (The log
    // also saw names from a nested loop block's own scope; only those `ph`
    // kept belong to this body.)
    std::vector<std::string> out;
    for (auto& n : ph) if (n[1] == '^') out.push_back(n); // drop $!attr and @_/%_ refs
    // …sorted by NAME, the sigil ignored: `@^arr, &^cb, %^h` bind in that order
    std::stable_sort(out.begin(), out.end(),
                     [](const std::string& a, const std::string& b) { return a.compare(2, std::string::npos, b, 2, std::string::npos) < 0; });
    for (auto& n : namedOrder) if (ph.count(n)) out.push_back(n);
    return out;
}


// Loop-body flatness (the pads batch's second lever). The asg/loopsum profile
// put the per-iteration cost not in variable LOOKUP (pads fixed that) but in
// the iteration scope itself: a vars.clear() plus a topic re-emplace, two
// million times. When nothing in the body can define a name into the
// iteration scope, the loop may keep one scope and overwrite the topic Value
// in place — perl's foreach aliasing its loop variable to one pad cell.
//
// The scan only needs the SCOPE-SHARING positions: the body's direct
// statements, statements wrapped by modifier forms (`X if C` shares the
// scope), and their expressions (which evaluate with tctx().cur = scope).
// Nested non-modifier statement bodies (if branches, inner loops, bare
// blocks, given/when) all build child envs of their own — a declare there
// never touches the iteration scope. Closures and gather capture the scope,
// but capture is handled DYNAMICALLY (use_count forks the scope), so they
// need no static exclusion here.
static bool flatScanExpr(const Expr* e) {
    if (!e) return true;
    switch (e->kind) {
        case NK::VarExpr: {
            auto* v = static_cast<const VarExpr*>(e);
            if (v->declare) return false;             // `(my $t = …)` mid-expression
            return flatScanExpr(v->d().declDefault.get());
        }
        case NK::SymbolicRef: return false;           // `::('$x') = …` defines by name
        case NK::Call: {
            auto* c = static_cast<const Call*>(e);
            if (nameEvalsCode(c->name)) return false; // declares into the scope
            if (!flatScanExpr(c->callee.get())) return false;
            for (auto& x : c->args) if (!flatScanExpr(x.get())) return false;
            return true;
        }
        case NK::MethodCall: {
            auto* m = static_cast<const MethodCall*>(e);
            if (nameEvalsCode(m->method)) return false; // $path.EVALFILE used to slip this guard
            if (!flatScanExpr(m->inv.get())) return false;
            for (auto& x : m->args) if (!flatScanExpr(x.get())) return false;
            return true;
        }
        case NK::Assign: {
            auto* a = static_cast<const Assign*>(e);
            // `$_ := 43` gives the block a `$_` of its own (evalAssign defines
            // it): a `while` body kept it for the iterations after, where the
            // topic is the outer one again
            if (a->op == ":=" && a->target && a->target->kind == NK::VarExpr &&
                static_cast<const VarExpr*>(a->target.get())->name == "$_")
                return false;
            return flatScanExpr(a->target.get()) && flatScanExpr(a->value.get());
        }
        case NK::Binary: { auto* b = static_cast<const Binary*>(e); return flatScanExpr(b->lhs.get()) && flatScanExpr(b->rhs.get()); }
        case NK::Unary: return flatScanExpr(static_cast<const Unary*>(e)->operand.get());
        case NK::Index: { auto* i = static_cast<const Index*>(e); return flatScanExpr(i->base.get()) && flatScanExpr(i->index.get()); }
        case NK::Ternary: { auto* t = static_cast<const Ternary*>(e); return flatScanExpr(t->cond.get()) && flatScanExpr(t->then.get()) && flatScanExpr(t->els.get()); }
        case NK::ListExpr: for (auto& x : static_cast<const ListExpr*>(e)->items) if (!flatScanExpr(x.get())) return false; return true;
        case NK::ArrayLit: for (auto& x : static_cast<const ArrayLit*>(e)->items) if (!flatScanExpr(x.get())) return false; return true;
        case NK::HashLit: for (auto& x : static_cast<const HashLit*>(e)->items) if (!flatScanExpr(x.get())) return false; return true;
        case NK::InterpStr: for (auto& x : static_cast<const InterpStr*>(e)->parts) if (!flatScanExpr(x.get())) return false; return true;
        case NK::NqpOp: for (auto& x : static_cast<const NqpOp*>(e)->args) if (!flatScanExpr(x.get())) return false; return true;
        case NK::ChainExpr: for (auto& x : static_cast<const ChainExpr*>(e)->operands) if (!flatScanExpr(x.get())) return false; return true;
        case NK::Range: { auto* r = static_cast<const RangeExpr*>(e); return flatScanExpr(r->from.get()) && flatScanExpr(r->to.get()); }
        case NK::Pair: { auto* p = static_cast<const PairExpr*>(e); return flatScanExpr(p->keyExpr.get()) && flatScanExpr(p->value.get()); }
        default: return true; // literals, closures (dynamic fork), regexes ($/ scopes to the routine frame)
    }
}
static bool flatScanStmt(const Stmt* s) {
    if (!s) return true;
    switch (s->kind) {
        case NK::ExprStmt: return flatScanExpr(static_cast<const ExprStmt*>(s)->e.get());
        case NK::VarDecl: case NK::SubDecl: case NK::ClassDecl: case NK::EnumDecl:
        case NK::SubsetDecl: case NK::NamedRegexDecl: case NK::UseStmt:
            return false;                              // all define names in the scope
        case NK::Block: {
            auto* b = static_cast<const Block*>(s);
            // CATCH/CONTROL bind $_/$! here; phasers register per entry; a
            // plain nested block runs in a child env — nothing lands in ours.
            return !b->isCatch && b->phaser.empty();
        }
        case NK::IfStmt: {
            auto* is = static_cast<const IfStmt*>(s);
            for (auto& br : is->branches) {
                if (!flatScanExpr(br.first.get())) return false;
                if (is->modifier && br.second)         // shares this scope
                    for (auto& bs : br.second->stmts) if (!flatScanStmt(bs.get())) return false;
            }
            return true;
        }
        case NK::WhileStmt: {
            auto* w = static_cast<const WhileStmt*>(s);
            if (!flatScanExpr(w->cond.get())) return false;
            if (w->modifier && w->body)
                for (auto& bs : w->body->stmts) if (!flatScanStmt(bs.get())) return false;
            return true;
        }
        case NK::ForStmt: {
            auto* f = static_cast<const ForStmt*>(s);
            if (!flatScanExpr(f->list.get())) return false;
            if (f->modifier && f->body)
                for (auto& bs : f->body->stmts) if (!flatScanStmt(bs.get())) return false;
            return true;
        }
        case NK::GivenStmt: {
            auto* g = static_cast<const GivenStmt*>(s);
            if (!flatScanExpr(g->topic.get())) return false;
            if (g->modifier && g->body)
                for (auto& bs : g->body->stmts) if (!flatScanStmt(bs.get())) return false;
            return true;
        }
        case NK::LoopStmt: {
            auto* l = static_cast<const LoopStmt*>(s);
            // C-style init runs in the LOOP STATEMENT's scope — a `my` there
            // would land in ours when this loop is a direct body statement
            return flatScanExpr(l->init.get()) && flatScanExpr(l->cond.get()) && flatScanExpr(l->incr.get());
        }
        case NK::WhenStmt: return flatScanExpr(static_cast<const WhenStmt*>(s)->cond.get());
        case NK::RepeatStmt: return flatScanExpr(static_cast<const RepeatStmt*>(s)->cond.get());
        case NK::ReturnStmt: return flatScanExpr(static_cast<const ReturnStmt*>(s)->value.get());
        case NK::LastStmt: case NK::NextStmt: case NK::RedoStmt: case NK::EmptyStmt:
            return true;
        default: return false;                          // unknown statement: assume it defines
    }
}
bool Interpreter::flatLoopBody(Block* b) {
    if (!b) return false;
    signed char f = b->flatLoop;
    if (f >= 0) return f == 1;
    bool flat = true;
    for (auto& s : b->stmts) if (!flatScanStmt(s.get())) { flat = false; break; }
    b->flatLoop = flat ? 1 : 0;
    return flat;
}

thread_local std::vector<Interpreter::ParkedSubscript>* Interpreter::parkedPtr_ = nullptr;
static thread_local std::vector<Interpreter::ParkedSubscript> t_parked;   // what parkedPtr_ points at
std::vector<Interpreter::ParkedSubscript>& Interpreter::parkedBind() { return *(parkedPtr_ = &t_parked); }

// The word-shaped infixes — the ones spelled as a bare identifier, which is also
// a spelling a sub can have. THE list: the parser asks it wherever it has to
// tell an infix from a name (Parser::isWordInfixName), and so does the runtime,
// which in a --slim binary has no Parser. Where a TERM belongs such a word is
// a name, and what it names decides; the setting has routines for three.
bool isWordInfixName(std::string_view n) {
    static const std::set<std::string, std::less<>> kWordInfix = {
        "eq", "ne", "lt", "gt", "le", "ge", "cmp", "leg", "eqv", "before", "after",
        "unicmp", "coll", "x", "xx", "and", "or", "xor", "andthen", "orelse", "notandthen",
        "div", "mod", "gcd", "lcm", "but", "does", "min", "max", "minmax",
    };
    return kWordInfix.count(n) > 0;
}
bool wordInfixIsRoutine(std::string_view n) { return n == "min" || n == "max" || n == "minmax"; }

// `C .= new`, `Int .= succ`: `.=` stores into its invocant, and a type object is
// no container (Rakudo's X::Assignment::RO). It used to read as the call
// `C(.= new)`, which died for a reason of its own.
void Interpreter::refuseTypeMutate(const Value& type) {
    throwTypedV("X::Assignment::RO", {{"value", type}},
                "Cannot modify an immutable '" + type.typeName() + "' type object");
}

// The CALL of a type name — `Int(x)`, `Str()`, `Hash(a, b)`, `Int(Any)` — once
// the name is known to be no routine. True with `out` set when the name is a
// type; evalCall runs it, and compiled code reaches it through rtTypeCall, so
// the two read the same rule (typeCall, in TypeCalls.cpp). `parenned`: written
// with parentheses, and no callee expression.
bool Interpreter::typeCallCore(const std::string& name, ValueList& args, bool parenned, Value& out,
                               const std::vector<ExprPtr>* rwArgs) {
    // A type name applied to NOTHING, or to a single TYPE OBJECT, is the
    // COERCION TYPE and not a call: `Int()` is `Int(Any)`, `A(Any)` is
    // `A(Any)`, and both answer a Metamodel::CoercionHOW. Rakudo reads it
    // that way even when the class has a CALL-ME — `A()` is the coercion
    // where `A.()` is the call — so this comes before every coercer below.
    if (parenned && (!rwArgs || rwArgs->size() == args.size())) {   // (written so: `T(|@none)` is a call with nothing)
        // …and only one WRITTEN as a type: `Bool($x)` with $x holding Any is
        // the call, False, as are a call's result and `::("Int")` (a
        // sigilless name is not told from a constant here, so it stays a type)
        const Expr* argE = rwArgs && rwArgs->size() == 1 ? (*rwArgs)[0].get() : nullptr;
        const NameTerm* argNt = argE && argE->kind == NK::NameTerm && !static_cast<const NameTerm*>(argE)->symbolicStrict
                                    ? static_cast<const NameTerm*>(argE) : nullptr;
        bool typeArg = args.size() == 1 && args[0].t == VT::Type && !args[0].namedArg && (!argE || argNt) &&
                       (args[0].ofType().empty() || argNt) && args[0].s.find('(') == std::string::npos;
        // (the type as written: `Int(Str:D)`, `Int(Array[Int])`)
        std::string argText = typeArg ? args[0].typeName() : std::string();
        if (argNt && typeArg && argNt->defConstraint && argText.find(':') == std::string::npos)
            argText += argNt->defConstraint == 1 ? ":D" : argNt->defConstraint == 2 ? ":U" : ":_";
        // A name BOUND to a type first — a role's type capture, `T()` in
        // R[Int], is Int(Any), and `T($v)` coerces to Int — ahead of any
        // registered type, which a capture of the same name never is
        {
            Value bt;
            if ((args.empty() || typeArg) && boundTypeFor(*this, name, bt))
                { out = Value::typeObj(bt.s + "(" + (args.empty() ? std::string("Any") : argText) + ")"); return true; }
        }
        // A MODULE or PACKAGE is a type here too. It is registered in
        // pkgKind_ rather than classes_, so `module foo {}; foo()` was
        // "Undefined routine 'foo'" where Rakudo answers the coercion type
        // `foo(Any)` — the same answer it gives for a class.
        if ((args.empty() || typeArg) &&
            (isKnownTypeName(name) || classes_.count(resolveClassAlias(name)) ||
             subsets_.count(name) || enumPairs_.count(name) || pkgKind_.count(name))) {
            std::string tgt = classes_.count(resolveClassAlias(name))
                                  ? resolveClassAlias(name) : name;
            { out = Value::typeObj(tgt + "(" + (args.empty() ? std::string("Any") : argText) + ")"); return true; }
        }
    }
    if (!parenned && args.empty()) return false;   // (a bare name is the type object, not a call)
    // Which type the name means here: one a scope bound it to (a role's type
    // capture, a constant, a class that took a core type's name), else the
    // registered or the built-in type of that name. No type, no answer.
    Value type;
    const bool core = !touched(Touch::CoreName) && isKnownTypeName(name) && !classes_.count(name);   // (the common call: `Int($x)`)
    if (core) {
        // (one positional and nothing named is the coercion itself: typeCall would only find that out)
        if (bool isEnum = false; args.size() == 1 && !(args[0].t == VT::Pair && args[0].namedArg) &&
                                 (coreEnumMemberByValue(name, 0, isEnum), !isEnum))
            { out = coerceToType(args[0], name, "", nullptr, /*knownBuiltin=*/true); return true; }
        type = Value::typeObj(name);
    }
    else if (Value bt; !classes_.count(name) && capturedType(*this, tctx().cur.get(), name, bt)) type = bt;
    else if (const std::string* own = touched(Touch::CoreName) ? ownNamesake(name) : nullptr) type = Value::typeObj(*own);
    else {
        const std::string& reg = resolveClassAlias(name);
        if (classes_.count(reg)) type = Value::typeObj(reg);
        else if (subsets_.count(reg) || isKnownTypeName(name) || isBlobFamilyName(name)) type = Value::typeObj(name);
        else return false;
    }
    out = typeCall(type, std::move(args), rwArgs);
    return true;
}
Value Interpreter::rtTypeCall(const char* name, ValueList args, bool parenned) {
    Value out;
    if (typeCallCore(name, args, parenned, out)) return out;
    throw RakuError{Value::typeObj("X::AdHoc"), std::string("Undefined routine '") + name + "'"};
}

// A class's parent CLASSES, in the order it named them. A composed role is not
// an ancestor, but a class a role inherits (`role R is Exception`) becomes the
// composer's, so a role in a parent slot is looked through.
static void classParentsInto(ClassInfo* c, std::vector<ClassInfo*>& r, int depth) {
    auto add = [&](ClassInfo* p) {
        if (!p) return;
        if (p->isRole) { if (depth < 16) classParentsInto(p, r, depth + 1); return; }
        if (std::find(r.begin(), r.end(), p) == r.end()) r.push_back(p);
    };
    add(c->parent.get());
    for (auto& p : c->extraParents) add(p.get());
}

static bool c3Merge(ClassInfo* c, std::vector<ClassInfo*>& out, int depth) {
    if (depth > 64) return false;
    std::vector<ClassInfo*> ps;
    classParentsInto(c, ps, 0);
    std::vector<std::vector<ClassInfo*>> seqs;
    for (ClassInfo* p : ps) {
        std::vector<ClassInfo*> l;
        if (!c3Merge(p, l, depth + 1)) return false;
        seqs.push_back(std::move(l));
    }
    seqs.push_back(ps);
    out.push_back(c);
    for (;;) {
        ClassInfo* pick = nullptr;
        bool left = false;
        for (auto& sq : seqs) {
            if (sq.empty()) continue;
            left = true;
            ClassInfo* h = sq.front();
            bool inTail = false;
            for (auto& t : seqs)
                if (t.size() > 1 && std::find(t.begin() + 1, t.end(), h) != t.end()) { inTail = true; break; }
            if (!inTail) { pick = h; break; }
        }
        if (!left) return true;
        if (!pick) return false;    // an inconsistent hierarchy
        out.push_back(pick);
        for (auto& sq : seqs) if (!sq.empty() && sq.front() == pick) sq.erase(sq.begin());
    }
}

// The C3 linearisation Rakudo's `.^mro` reports — `E is C is D` with `C is A
// is B` and `D is A` is E C D A B, where a depth-first walk keeping the last
// occurrence said E C B D A. Only the user classes; the built-in tail is the
// caller's. A hierarchy C3 cannot order falls back to that depth-first walk.
static std::vector<ClassInfo*> c3Compute(ClassInfo* c) {
    std::vector<ClassInfo*> out;
    if (c3Merge(c, out, 0)) return out;
    out.clear();
    std::vector<ClassInfo*> lin;
    std::function<void(ClassInfo*)> visit = [&](ClassInfo* k) {
        lin.push_back(k);
        std::vector<ClassInfo*> ps;
        classParentsInto(k, ps, 0);
        for (ClassInfo* p : ps) visit(p);
    };
    visit(c);
    for (size_t i = 0; i < lin.size(); i++)
        if (std::find(lin.begin() + i + 1, lin.end(), lin[i]) == lin.end()) out.push_back(lin[i]);
    return out;
}

// Whether every link the order was made from is still there. A class or role is
// looked at only after the one that led to it was found to lead there still, so
// none looked at has been freed.
static bool c3Current(const C3Order& o, const ClassInfo* c) {
    if (o.links.empty() || o.links[0] != c) return false;   // (a copied class has its original's)
    for (auto p = o.links.begin(); p != o.links.end();) {
        auto* k = static_cast<const ClassInfo*>(*p++);
        if (*p++ != k->parent.get() || *p++ != reinterpret_cast<const void*>(k->extraParents.size())) return false;
        for (auto& e : k->extraParents) if (*p++ != e.get()) return false;
    }
    return true;
}

// Every method looked up on a class of several parents goes through this order,
// so it is made once and checked from then on: parents are added and taken away
// in many places (`also is`, .^add_parent, a role's parents at composition), and
// none of them has to know.
const std::vector<ClassInfo*>& c3Order(ClassInfo* c) {
    if (const C3Order* o = c->c3Hint.get(); o && c3Current(*o, c)) return o->order;
    static std::mutex mu;
    std::lock_guard<std::mutex> lk(mu);
    if (const C3Order* o = c->c3Hint.get(); o && c3Current(*o, c)) return o->order;
    auto made = std::make_shared<C3Order>();
    std::vector<const ClassInfo*> reached{c};
    for (size_t i = 0; i < reached.size(); i++) {
        const ClassInfo* k = reached[i];
        auto link = [&](const ClassInfo* p) {
            made->links.push_back(p);
            if (p && std::find(reached.begin(), reached.end(), p) == reached.end()) reached.push_back(p);
        };
        made->links.push_back(k);
        link(k->parent.get());
        made->links.push_back(reinterpret_cast<const void*>(k->extraParents.size()));
        for (auto& e : k->extraParents) link(e.get());
    }
    made->order = c3Compute(c);
    c->c3Owned.push_back(made);   // (under mu)
    c->c3Hint = made.get();
    return made->order;
}
std::vector<ClassInfo*> c3ClassMro(ClassInfo* c) { return c ? c3Order(c) : std::vector<ClassInfo*>{}; }

// MethodCallPart2.cpp's attrChainOf, for a class with a CLASS parent past the
// first: its classes in the order `.^mro` reports (C3, so a diamond's base
// comes once, after both sides), each followed by the roles in its parent
// slot, whose attributes it seeds on its behalf.
void attrChainMore(ClassInfo* ci, ClassInfo** buf, std::vector<ClassInfo*>& spill, size_t& n) {
    n = 0; spill.clear();
    auto put = [&](ClassInfo* k) { if (n < 8) buf[n] = k; else spill.push_back(k); n++; };
    for (ClassInfo* k : c3ClassMro(ci)) {
        put(k);
        for (ClassInfo* r = k->parent.get(); r && r->isRole; r = r->parent.get()) put(r);
    }
}

// ---- what a slurpy parameter is handed ---------------------------------
// The binder, scoreCandidate's `where` on a slurpy, the implicit `@_` and the
// `--exe` runtime (rtSlurpyPos) all bind through these, so the four cannot
// disagree about what an argument contributes — the runtime once flattened
// nothing, so a compiled `f(@x)` bound one Array to `*@a`.

static bool isSlipValue(const Value& e) { return e.t == VT::Array && e.arr() && e.s == "Slip"; }

// A Hash or a Map in no container is the Iterable of its Pairs, as Rakudo
// flattens one: `f(%h)` binds two Pairs to `*@a`. A Set, a Bag or a Mix stays
// whole there, and so does every built-in object that rides on a hash body.
static bool spreadsToPairs(const Value& e) {
    return e.t == VT::Hash && !e.itemized && e.hash() && (e.hashKind.empty() || e.hashKind == "Map");
}

// `*@a` — what one argument contributes to a flattening slurpy. Flattening
// walks THROUGH lists and stops at an ARRAY's elements, because each sits in
// its own Scalar container: `f([[1,2],[3,4]])` binds two Arrays, not four
// Ints, while `f((1,(2,3)))` binds three Ints. A SLIP flattens even when
// itemized — that is the whole of what a Slip is for. Every other itemized
// value is left whole, and so is a JUNCTION, whose eigenstates are not elements.
void slurpySpread(const Value& x, ValueList& out) {
    if (isJunction(x) || !(isSlipValue(x) || spreadsToPairs(x) || (!x.itemized && (x.t == VT::Array || x.t == VT::Range)))) {
        out.push_back(x);
        return;
    }
    std::function<void(const Value&)> spread = [&](const Value& v) {
        forceLazy(v);                                // a gather: its elements
        if (spreadsToPairs(v)) {                     // a Hash: its Pairs
            Value ps = hashToPairs(v);
            out.insert(out.end(), ps.arr()->begin(), ps.arr()->end());
            return;
        }
        if (v.t != VT::Array || !v.arr()) {          // a Range: expand it whole
            for (auto& e : v.flatten()) out.push_back(e);
            return;
        }
        // A SHAPED array's elements are its LEAVES, not its rows: `my @m[3;2]`
        // binds six values to `*@a`, the same six `my @flat = @m` stores.
        if (isMultiDimShaped(v)) { shapedLeaves(v, out); return; }
        // An ARRAY's elements each sit in a Scalar container, so they go in
        // whole, a List, a Range or a Hash among them too: `my @m = (1,2),(3,4);
        // f(@m)` binds two Lists, and Cro's WebSocket test hands `*@checks` an
        // `[(…), (…)]` of per-frame check lists. A LIST's elements are bare,
        // so an Iterable among them — an Array or a Hash as well — flattens on:
        // `f((1, [2, 3]))` binds three, and `f((%h, 1))` the Pairs and the 1.
        const bool containers = !v.isList && !isSlipValue(v);
        for (auto& e : *v.arr()) {                   // one level, then decide
            if (!containers && (isSlipValue(e) || spreadsToPairs(e) ||
                                (!e.itemized && (e.t == VT::Range || (e.t == VT::Array && e.arr() && !isJunction(e))))))
                spread(e);
            else out.push_back(e);
        }
    };
    spread(x);
}

// The single-argument rule (`+@a`, a sigilless `+a`): a lone Iterable binds
// its elements, one level — `f((1, (2, 3)))` binds 1 and (2, 3), because
// iterating is not flattening — and a lone Hash its Pairs. Anything else, or
// more than one argument, binds as it came.
bool slurpyLoneIterable(const Value& x) {
    return isSlipValue(x) || spreadsToPairs(x) ||
           (!x.itemized && ((x.t == VT::Array && !isJunction(x)) || x.t == VT::Range));   // (a junction is one value)
}
void slurpyLoneElements(const Value& only, ValueList& out) {
    forceLazy(only);   // a gather: its elements
    if (spreadsToPairs(only)) slurpySpread(only, out);   // a Hash: its Pairs
    else if (only.t == VT::Array && only.arr() && !isMultiDimShaped(only))
        out.insert(out.end(), only.arr()->begin(), only.arr()->end());
    else for (auto& x : only.flatten()) out.push_back(x);
}

// `is cached`, as Rakudo's experimental trait does it: a call whose Capture has
// the GIST of one already made answers that call's value, without running the
// routine (`sub pow2($a) is cached`, recursing twice per level, runs once per
// level). The gist is Rakudo's key too, so what it tells apart is what Rakudo
// tells apart: `f(1)` from `f("1")`, and an Array by its elements at the time.
struct CachedCalls {
    std::mutex mu;
    std::unordered_map<std::string, Value> byGist;
};
thread_local const Callable* t_cachedBypass = nullptr;
// Rakudo applies the trait once, to the routine its declaration compiles to, so
// every closure of that declaration shares one cache: a `sub inner … is cached`
// inside another routine keeps its answers from one call of that routine to the next.
static std::mutex g_cachedMu;
static std::unordered_map<const void*, std::shared_ptr<CachedCalls>> g_cachedByDecl;
void Interpreter::markCached(Value& code, const void* decl) {
    if (code.t != VT::Code || !code.code() || code.code()->ci().isMultiDispatcher) return;
    if (code.code()->ci().isCached && code.code()->cold().cache) return;
    std::shared_ptr<CachedCalls> c;
    {
        std::lock_guard<std::mutex> g(g_cachedMu);
        auto& slot = g_cachedByDecl[decl];
        if (!slot) slot = std::make_shared<CachedCalls>();
        c = slot;
    }
    code.code()->ciM().isCached = true;
    code.code()->coldM().cache = std::move(c);
}
Value Interpreter::callCached(const Value& codeVal, ValueList args, const std::vector<ExprPtr>* rwArgs, bool ownFrame,
                              bool arityCheck, bool whereVerified) {
    std::shared_ptr<CachedCalls> cache = codeVal.code()->cold().cache;
    Value cap = Value::array();
    *cap.arr() = args;
    cap.hashKind = "Capture";
    const std::string key = methodCall(cap, "gist", ValueList{}).toStr();
    if (cache) {
        std::lock_guard<std::mutex> g(cache->mu);
        auto it = cache->byGist.find(key);
        if (it != cache->byGist.end()) return it->second;
    }
    t_cachedBypass = codeVal.code();
    Value r = callCallable(codeVal, std::move(args), rwArgs, ownFrame, arityCheck, whereVerified);
    if (cache) {
        std::lock_guard<std::mutex> g(cache->mu);
        cache->byGist.insert_or_assign(key, r);
    }
    return r;
}

// What a variable of that name reads as, the interpreter's own reading of it
// in the running scope: compiled code asks this of a qualified `&Foo::bar`,
// which no compiled routine is and no builtin either (it forwarded the call to
// a builtin of that name, and `&Foo::bar // 5` was a `sub { ... }`). One node
// per name, kept, as a parse keeps it.
Value Interpreter::varNamed(const std::string& name, unsigned marks, const std::string& pseudoPkg) {
    static std::mutex mu;
    static std::map<std::tuple<std::string, unsigned, std::string>, std::unique_ptr<VarExpr>> nodes;
    VarExpr* ve;
    {
        std::lock_guard<std::mutex> lk(mu);
        auto& slot = nodes[{name, marks, pseudoPkg}];
        if (!slot) {
            slot = std::make_unique<VarExpr>(name);
            slot->pkgSymbol = marks & 1; slot->viaPseudoPkg = marks & 2; slot->processScoped = marks & 4;
            if (!pseudoPkg.empty()) slot->dm().pseudoPkg = pseudoPkg;
        }
        ve = slot.get();
    }
    ve->line = testLine();
    return eval(ve);
}

// `%h = …` compiled, into a Hash another name holds too (`my $r = %h`, a
// routine's `%p`, `my %x := $o.h`): refilled where it is, as the
// interpreter's store does, so the other name sees it. A Hash no one else
// holds takes the new one.
Value rtHashAssignTo(Value& lv, Value h) {
    if (lv.t == VT::Hash && !lv.ofType().empty() && g_cbInterp && h.t == VT::Hash) { g_cbInterp->hashStore(lv, h, true, "%"); return lv; }   // (each value checked against its type)
    if (lv.t != VT::Hash || lv.payloadUnique() || !lv.hash() || h.t != VT::Hash || !h.hash() || lv.hash() == h.hash()) return h;
    auto c = h.payloadUnique() ? std::move(*h.hash()) : *h.hash();   // (a fresh one is moved, not copied)
    *lv.hash() = std::move(c);
    return lv;
}

// A block with a `when` or `default` of its own runs here: a `succeed` that
// reaches it — a matched `when`, or the word, from however deep in the calls —
// ends it, and its value is the block's. In this frame a match sets givenCtl
// rather than throwing (see ExecContext::givenCtl).
Value Interpreter::execWhenHome(Block* b, std::shared_ptr<Env> scope, bool sink, std::unique_ptr<HandedError>* handOff) {
    ExecContext& tcx = tctx();
    struct Home {
        ExecContext& t; uint64_t f;
        explicit Home(ExecContext& tc) : t(tc), f(tc.curGivenFrame) { t.curGivenFrame = t.frameTop; t_hot.poll.succeedNest++; }
        ~Home() { t.curGivenFrame = f; t.givenCtl = 0; t_hot.poll.succeedNest--; }   // (a flag an exception left is this block's)
    } home{tcx};
    Value r;
    try { r = execBlockBare(b, std::move(scope), sink, handOff); }
    catch (BreakGivenEx& e) {
        r = e.hasVal ? std::move(e.v) : Value::any();
        if (sink) sinkDiscarded(r);
        return r;
    }
    if (tcx.givenCtl) { tcx.givenCtl = 0; r = std::move(tcx.givenV); if (sink) sinkDiscarded(r); }
    return r;
}

// …and `succeed`, with no block that has a `when` running (a CONTROL block
// sees it as CX::Succeed, as it does with one)
void Interpreter::throwSucceed(Value v, bool hasVal) {
    if (t_hot.poll.succeedNest || !tctx().controlHandlers.empty()) throw BreakGivenEx{std::move(v), hasVal};
    throwTypedV("X::ControlFlow", {{"illegal", Value::str("succeed")}, {"enclosing", Value::str("when clause")}},
                "succeed without when clause");
}

// Two plain Ints, or two plain Strs: Int.ACCEPTS is `==` and Str.ACCEPTS is
// `eq`, which is where the full path ends for them (applyArith's Int/Int arm,
// valueEq) after some 300 lines of operator tests. A compiled `when 0` paid
// ~1,100 instructions a match for that. Anything with a tag of its own (an
// enum, a mixin, an allomorph, a big Int) goes the full way; a native Int is
// its value (a uint64 past 2**63 is a big one). -1: not such a pair.
static inline int plainLiteralMatch(const Value& l, const Value& r) {
    if (l.t != r.t || l.x_ || r.x_ || !l.hashKind.empty() || !r.hashKind.empty()) return -1;
    if (l.t == VT::Int && !l.big() && !r.big()) return l.i == r.i;
    if (l.t == VT::Str) return l.s == r.s;
    return -1;
}
Value rtSmartmatch(Interpreter& I, const char* op, const Value& l, const Value& r) {
    const bool neg = op[0] == '!';
    if (int m = plainLiteralMatch(l, r); m >= 0) return Value::boolean((m == 1) != neg);
    if (r.t == VT::Code && r.code()) {
        Value rv = r;
        Value m = I.callCallable(rv, smartmatchCallArgs(r, l), nullptr, false, /*arityCheck=*/true);
        // a regex Callable (`my regex pair {…}`) yields its MATCH, as in Rakudo
        if (!neg && m.t == VT::Match) return m;
        return Value::boolean(I.boolify(m) != neg);
    }
    // a junction MATCHER against a plain topic threads as evalBinary threads it:
    // a block eigenstate is CALLED (`'abc' ~~ any({ … }, { … })` never ran them)
    if (isJunction(r) && !isJunction(l)) return I.junctionMatcher(op, l, r);
    return I.smartmatchValue(op, l, r);
}
bool rtWhenMatch(Interpreter& I, const Value& topic, const Value& cond) {
    if (Value held; proxyHeld(topic, held)) return rtWhenMatch(I, held, cond);   // (a topic that is a container: `given $!size { when Callable { … } }`)
    if (int m = plainLiteralMatch(topic, cond); m >= 0) return m;   // (no Bool to make and read back)
    return rtSmartmatch(I, "~~", topic, cond).truthy();
}

} // namespace rakupp
