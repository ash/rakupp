// Construct.cpp — the default construction of an object
//
// `K.new(…)` and `K.bless(…)`, once a class is known to take the default
// constructor (or stands on a built-in one): every attribute's value from the
// named arguments and the defaults (runAttrDefaults), what is asked of the
// values (constructDefault), and each class's BUILD and TWEAK (runBuildChain).
// PlainFill.cpp has the same construction planned once, for the plain classes.
#include "Construct.h"
#include "AttrLayout.h"
#include "BuiltinsParts.h"
#include "BuiltinsShared.h"
#include "PlainFill.h"

#include <algorithm>
#include <atomic>
#include <functional>
#include <optional>

namespace rakupp {

// InterpreterOperators.cpp: the attribute slots an object's construction
// writes, for its `is required` check (see attrInitWatchOpen there)
bool attrInitNoted(const ObjectData* od, const Value* slot);
bool attrInitWatchOpen(const ObjectData* od, ClassInfo* ci, bool always);
void attrInitWatchClose(const ObjectData* od);

// An unhandled FAILURE returned from BUILD/TWEAK ends the construction, and
// `.new` answers that Failure (Rakudo: `submethod BUILD { fail "noway" }` makes
// `Foo.new` a Failure whose .defined is False). Sunk, or used, it detonates —
// which is how `submethod TWEAK { $!Etype = self.etype($!Etype) }` still
// surfaces EType(300)'s X::Enum::NoValue. methodCall catches this.
static void sinkBuildResult(const Value& r, bool catchArmed) {
    if (!(r.t == VT::Hash && r.hashKind == "Failure")) return;
    if (catchArmed) throw BuildFailureEx{r};
    // no `.new` up the stack to answer it (a construction reached some other
    // way): detonate, as the sunk Failure it then is
    Value ex = Value::typeObj("X::AdHoc");
    std::string msg = "Failed";
    if (r.hash()) {
        auto eit = r.hash()->find("exception");
        if (eit != r.hash()->end()) ex = eit->second;
        auto mit = r.hash()->find("message");
        if (mit != r.hash()->end()) msg = mit->second.toStr();
    }
    throw RakuError{ex, msg};
}

// The per-class step alone, least-derived first over those classes — what the
// construction protocol reduces to when no class in the ancestry declares a
// BUILD or a TWEAK.
static void stepDownChain(ClassInfo* c, Interpreter::BuildStep step) {
    ClassInfo* buf[8]; std::vector<ClassInfo*> spill; size_t n = 0;
    attrChainOf(c, buf, spill, n);
    for (size_t i = n; i-- > 0;) step.fn(step.ctx, i < 8 ? buf[i] : spill[i - 8]);   // least-derived first
}

// Depth-first over the primary and the additional (multiple-inheritance)
// parents, most-derived first, into a stack buffer that spills past eight.
// A plain recursive function and not a recursive std::function: this runs on
// every construction, and the std::function it replaced allocated on each one.
static void collectMroChain(ClassInfo* c, ClassInfo** buf,
                            std::vector<ClassInfo*>& spill, size_t& n) {
    if (!c) return;
    if (n < 8) buf[n] = c; else spill.push_back(c);
    n++;
    collectMroChain(c->parent.get(), buf, spill, n);
    for (auto& p : c->extraParents) collectMroChain(p.get(), buf, spill, n);
}

// A class's OWN hook, or the one it COMPOSED. Role composition FLATTENS a
// role's methods into the composing class: the class's own declaration wins
// and the role's copy is discarded, exactly as it does for any other method.
// So a role's BUILD/TWEAK belongs to the COMPOSER's turn in the walk below,
// never to a turn of the role's own. The first `does` arrives as the parent
// and the rest as extra parents, so both have to be looked through — and only
// through ROLES: a real ancestor class runs its own hook on its own turn.
// (`skipE6Roles`: a 6.e role's hook is its own constructor, run on its own
// turn, and never a composed one — see runHook)
static Value* composedHook(ClassInfo* c, const char* which, bool skipE6Roles = false) {
    auto it = c->methods.find(which);
    if (it != c->methods.end()) return it->second.t == VT::Code ? &it->second : nullptr;
    auto into = [&](ClassInfo* r) { return r && r->isRole && !(skipE6Roles && r->langRev >= 2); };
    if (into(c->parent.get()))
        if (Value* r = composedHook(c->parent.get(), which, skipE6Roles)) return r;
    for (auto& p : c->extraParents)
        if (into(p.get()))
            if (Value* r = composedHook(p.get(), which, skipE6Roles)) return r;
    return nullptr;
}

// Rakudo's BUILDALL walks the MRO least-derived first and, for EACH class in
// turn, runs that class's BUILD and then that class's TWEAK. `findMethod`
// answers only the MOST-derived one, so a parent that initialises its own
// attributes never ran at all. fez's Fez::Types is the shape that exposes it:
// `class auth-response is api-response` sets $!key in its own BUILD and leaves
// $!success to api-response's, so with the parent BUILD skipped every API
// response read back as unsuccessful and `fez login` reported "unknown error"
// on a login that had in fact succeeded (issue #72).
//
// The two hooks INTERLEAVE per class — an ancestor's TWEAK runs before a
// descendant's BUILD, not after every BUILD in the chain — which is why this
// is one walk and not two. `afterBuild`, when set, runs between a class's own
// BUILD and its own TWEAK: that is where the `is required` check belongs, so
// an attribute a class's own BUILD filled counts as supplied while one only
// its TWEAK would fill still does not.
void Interpreter::runBuildChain(ClassInfo* ci, const Value& self, const ValueList& args,
                                BuildStep afterBuild) {
    if (!ci) return;
    // A metaclass-supplied POPULATE runs AROUND the build plan, as Rakudo's
    // does: it sets up whatever the metaclass needs on the fresh instance and
    // then `callsame`s, and the rest of construction is that next candidate.
    // OO::Monitors makes the instance's Lock here, so without this its monitor
    // methods would lock a Lock type object — the half of issue #86 that the
    // declaration hooks alone do not fix. Gated on the flag: an ordinary class
    // has no POPULATE and pays one bool for the question.
    if (ci->hasPopulate) {
        if (Value* pop = ci->findMethod("POPULATE")) {
            // Re-entry guard: POPULATE's own `callsame` lands back here, and the
            // class still says it has one. The flag is per construction, not per
            // class, so a nested `.new` inside POPULATE still gets its own.
            static thread_local const void* inPopulate = nullptr;
            const void* key = (const void*)self.obj();
            if (key && inPopulate != key) {
                const void* saved = inPopulate;
                struct Leave { const void*& in; const void* was; ~Leave() { in = was; } } leave{inPopulate, saved};
                inPopulate = key;
                RedispatchFn rc(args, [&](ValueList) { runBuildChain(ci, self, args, afterBuild); return Value::nil(); });
                RedispatchPush pushed(rc);
                invokeMethod(*pop, self, args, nullptr, /*ownFrame=*/true);
                return;
            }
        }
    }
    // Neither hook anywhere in the ancestry: `class K { has $.a; has $.b }`, and
    // nearly every other construction there is. Nothing has to interleave, so
    // the per-class step (the `is required` check) runs straight down the parent
    // chain the way it did before this walk existed, and the MRO collection
    // below — which every single constructed object would otherwise pay for —
    // never happens. Skipping it here is worth ~4% of `K.new`.
    if (!ci->roleCtorHooks && !ci->findMethod("BUILD") && !ci->findMethod("TWEAK")) {
        if (afterBuild.fn) stepDownChain(ci, afterBuild);
        return;
    }
    // MRO, most-derived first: depth-first over the primary and the additional
    // (multiple-inheritance) parents, keeping the LAST occurrence of a class
    // reached twice. That is the linearisation `.^mro` itself reports, so the
    // order a diamond builds in cannot drift from the order it reports.
    ClassInfo* linBuf[8];
    std::vector<ClassInfo*> linSpill;
    size_t nLin = 0;
    auto at = [&](size_t i) -> ClassInfo* { return i < 8 ? linBuf[i] : linSpill[i - 8]; };
    collectMroChain(ci, linBuf, linSpill, nLin);
    // multiple inheritance: the walk builds in the order `.^mro` reports (C3)
    for (size_t i = 0; i < nLin; i++) {
        bool mi = false;
        for (auto& p : at(i)->extraParents) if (p && !p->isRole) { mi = true; break; }
        if (!mi) continue;
        std::vector<ClassInfo*> c3 = c3ClassMro(ci);
        nLin = 0; linSpill.clear();
        for (ClassInfo* k : c3) { if (nLin < 8) linBuf[nLin] = k; else linSpill.push_back(k); nLin++; }
        break;
    }
    // One activation of one hook, under a dispatcher frame that has no next
    // candidate — so a `nextsame` inside a BUILD is the benign no-op it is in
    // Rakudo (Fez::Types ends both of its BUILDs with one) instead of
    // "nextsame is not in the dynamic scope of a dispatcher", and so it cannot
    // re-run an ancestor this walk is already running exactly once.
    auto invokeHook = [&](Value* hook) {
        RedispatchFn rc(args, [](ValueList) { return Value::nil(); });
        RedispatchPush pushed(rc);
        sinkBuildResult(invokeMethod(*hook, self, args, nullptr, /*ownFrame=*/true), tctx().ctorCatchDepth > 0);
    };
    // 6.e: a role's BUILD/TWEAK SUBMETHOD is not composed; it runs on its own,
    // before the composing class's — a role's own roles first, then the role,
    // in the order they were composed (`class C1 does R1 does R2` with
    // `R1 does R0`: R0 R1 R2 C1). Only the role's OWN declaration counts: a
    // copy it flattened in from a role of its own belongs to that role.
    auto roleParents = [](ClassInfo* r) {
        std::vector<ClassInfo*> out;
        if (r->parent && r->parent->isRole) out.push_back(r->parent.get());
        for (auto& p : r->extraParents) if (p && p->isRole) out.push_back(p.get());
        return out;
    };
    // a class's roles: a `does` that took the parent slot, then the rest
    auto classRoles = [&](ClassInfo* c) {
        std::vector<ClassInfo*> out = roleParents(c);
        for (auto& r : c->composedRoles)
            if (std::find(out.begin(), out.end(), r.get()) == out.end()) out.push_back(r.get());
        return out;
    };
    std::function<void(ClassInfo*, const char*, int)> runRoleHooks = [&](ClassInfo* r, const char* which, int depth) {
        if (!r || depth > 32) return;
        auto parents = roleParents(r);
        for (ClassInfo* p : parents) runRoleHooks(p, which, depth + 1);
        auto it = r->methods.find(which);
        if (it == r->methods.end() || it->second.t != VT::Code || !it->second.code() ||
            !it->second.code()->ci().isSubmethod) return;
        for (ClassInfo* p : parents) {
            auto pt = p->methods.find(which);
            if (pt != p->methods.end() && pt->second.code() == it->second.code()) return;
        }
        invokeHook(&it->second);
    };
    auto runHook = [&](ClassInfo* c, const char* which) {
        std::vector<ClassInfo*> croles;
        if (!c->isRole && (c->langRev >= 2 || c->roleCtorHooks) && !(croles = classRoles(c)).empty()) {
            // (a class before 6.e runs only its 6.e roles' hooks this way; its
            // other roles' hooks were composed, and are its own)
            for (ClassInfo* r : croles)
                if (c->langRev >= 2 || r->langRev >= 2) runRoleHooks(r, which, 0);
            if (c->langRev < 2) {
                if (Value* hook = composedHook(c, which, /*skipE6Roles=*/true)) invokeHook(hook);
                return;
            }
            // the class's own, unless what it holds is a role's (not composed)
            if (c->roleSubmethods.count(which) && c->roleSubmethodsHidden.count(which)) return;
            auto it = c->methods.find(which);
            if (it != c->methods.end() && it->second.t == VT::Code) invokeHook(&it->second);
            return;
        }
        // A composed ROLE is not an ancestor, so it gets no hook of its own: it
        // is in this chain only for the per-class step, and `composedHook` picks
        // its declaration up on the composer's turn instead. Giving it a turn
        // ran BOTH a class's TWEAK and the one it had overridden — Sparrow6's
        // Range context declares a TWEAK that splits stdout into streams and
        // composes a role whose TWEAK builds the flat unsplit one, so every
        // check saw one extra stream holding the whole document (issue #75).
        // A role PUNNED into a class by constructing it is still its own class.
        if (c->isRole && c != ci) return;
        // Only what this class declares or composed: an INHERITED hook belongs
        // to the ancestor that declared it, and runs on that ancestor's turn.
        Value* hook = composedHook(c, which);
        if (!hook) return;
        RedispatchFn rc(args, [](ValueList) { return Value::nil(); });
        RedispatchPush pushed(rc);
        sinkBuildResult(invokeMethod(*hook, self, args, nullptr, /*ownFrame=*/true), tctx().ctorCatchDepth > 0);
    };
    for (size_t i = nLin; i-- > 0;) {
        ClassInfo* c = at(i);
        bool later = false;              // dedup keeping the LAST occurrence
        for (size_t j = i + 1; j < nLin; j++) if (at(j) == c) { later = true; break; }
        if (later) continue;
        runHook(c, "BUILD");
        if (afterBuild.fn) afterBuild.fn(afterBuild.ctx, c);
        runHook(c, "TWEAK");
    }
}

// Assigning Nil RESETS a container to its default — that is what Nil is for,
// and it holds for an attribute initialised by name as much as for `$x = Nil`
// (which rakupp already did). `class C { has $.t }; C.new(t => Nil).t` is Any,
// and a typed attribute takes its own type object. Storing the Nil itself made
// a module's `.new(type => Nil)` sentinel render as `Nil` instead of `(Any)`.
// Any other value is ASSIGNED too, into a container of the attribute's own: the
// readonly mark of the name it was read through (a sigilless parameter, a
// constant) stays with that name. Copying the mark left `C.new(x => v)` and
// `.clone(x => v)` with an attribute that `$!x = …` could not write.
extern const std::set<std::string> kQuantHashKinds = {"Set", "SetHash", "Bag", "BagHash", "Mix", "MixHash"};
// What an `&` attribute holds until something is assigned: the Callable type
// object, of its return type when it declares one (`has Int &.f`: Callable[Int])
Value unsetCallable(const ClassAttr& a) {
    return Value::typeObj(a.type.empty() ? std::string("Callable") : "Callable[" + a.type + "]");
}
Value nilResetForAttr(const Value& v, const ClassAttr& a) {
    if (v.t != VT::Nil) { Value r = v; r.readonly = r.immutableBind = false; return r; }
    if (a.sigil == '%') return v;   // `%!h = Nil` is refused, as any lone value is (coerceToSigil)
    Value d = a.sigil == '&' ? unsetCallable(a) : nominalDeclType(a.type) ? Value::typeObj(a.type) : Value::any();
    if (a.sigil == '@') { Value r = Value::array(); r.arr()->push_back(d); return r; }   // `@!a = Nil` is ONE element, the default
    return d;
}

// A role's TYPE-CAPTURE parameter is a NAME until the composition binds it:
// `role R[::TYPE] { has TYPE @!items }` leaves the attribute's declared type
// reading "TYPE", and the role's ClassInfo is SHARED by every class that
// composes it, so the name cannot be rewritten there — R[Int] and R[Str]
// would fight over it. Resolve it per OBJECT instead, against the class's
// own bindings, which is where the composition recorded what TYPE is.
// Without this the typed container refused EVERY value put into it, in
// R[Int] and R[Str] alike, and `.of` answered the literal "TYPE"
// (Concurrent::PriorityQueue is built on exactly that shape).
// A resolved name is copied into `held`, which the caller keeps alive while it
// uses the result: a CowStr lends no std::string.
const std::string& roleTypeIn(ClassInfo* ci, const std::string& t, std::string& held) {
    if (t.empty()) return t;
    for (ClassInfo* c = ci; c; c = c->parent.get())
        for (auto& b : c->roleParamBindings)
            if (b.first == t && b.second.t == VT::Type && !b.second.s.empty())
                return held = b.second.s.copyText();
    return t;
}

// An attribute's `where {…}` asked of a value: a Code is called with it (and `$_`
// bound), anything else smartmatches. For an attribute of `cls` the clause is
// read where it was written, in the class or in the role it came from, with the
// role's parameters bound: `role R[$min] { has $.n where * > $min }`.
bool Interpreter::attrWhereOk(const void* whereExpr, const Value& v, ClassInfo* cls) {
    if (!whereExpr) return true;
    auto env = makeSlabShared<Env>(); env->parent = tctx().cur;
    auto has = [&](ClassInfo* c) {
        for (auto& at : c->attrs) if (at.where == whereExpr) return true;
        return false;
    };
    for (ClassInfo* c = cls; c; c = c->parent.get()) {
        for (auto& b : c->roleParamBindings)
            if (!b.first.empty() && !env->local(b.first)) env->define(b.first, b.second);
        if (env->parent != tctx().cur || !has(c)) continue;
        if (c->declEnv) env->parent = c->declEnv;
        c->eachRole([&](ClassInfo* r) { if (!has(r) || !r->declEnv) return false; env->parent = r->declEnv; return true; });
    }
    env->define("$_", v);
    auto saved = tctx().cur; tctx().cur = env;
    bool ok = true;
    try {
        Value cv = eval(const_cast<Expr*>(static_cast<const Expr*>(whereExpr)));
        if (cv.t == VT::Code && cv.code()) ok = boolify(callCallable(cv, ValueList{v}));
        else ok = boolify(smartmatchValue("~~", v, cv));
    } catch (...) { tctx().cur = saved; throw; }
    tctx().cur = saved;
    return ok;
}

// A value given BY NAME — to the default constructor, `bless` or `.clone` — is
// ASSIGNED to its `$` attribute, so it has to pass what `$!name = value` would.
// This asked only seven core types and the subsets, and only of a DEFINED
// value: `has Str $.s` took `Any`, `has A $.a` any object at all, `has int $.i`
// a Str, and a program tested here built objects Rakudo refuses on the first
// `.new` (issue #110). `ty` is the declared type with a role's capture resolved.
// A NIL argument is a reset to the attribute's default, not a store, so the
// declared type is not asked about it — URI's `has Port $.port` (a subset of
// UInt) takes `port => Nil` — but a `:D` is, since what it resets to is
// undefined unless an `is default` says otherwise.
// A PARAMETERIZED type is not asked: the nominal predicate does not know a
// `Hash[Array, Key]` from the object hash Cro's router hands its RouteHandler,
// and refusing a value Rakudo takes is worse than taking one it refuses.
// `scope` is where the class was declared, for reading the type NAME there.
int paramTypeObjFits(const Value& v, const std::string& type);   // InterpreterCore.cpp
void checkAttrStore(Interpreter& I, Value& v, const ClassAttr& at,
                    const std::string& ty, bool wasNil, Env* scope) {
    if (at.sigil == '&') {   // holds a Callable, whatever its return type
        if (!wasNil && !I.typeOrSubsetMatches(v, "Callable"))
            I.throwTypedV("X::TypeCheck::Assignment",
                          {{"got", v}, {"expected", Value::typeObj("Callable")}, {"symbol", Value::str("&!" + at.name)}},
                          "Type check failed in assignment to &!" + at.name + "; expected Callable but got " +
                          v.typeName() + " (" + typeCheckRepr(v) + ")");
        return;
    }
    if (at.sigil != '$' || ty.empty() || ty == "Mu") return;
    if (ty.find('[') != std::string::npos && paramTypeObjFits(v, ty) != 0) return;   // (but a type object is: `Array[Str]` is no Array[Int])
    if (v.t == VT::Hash && v.hashKind == "Proxy") return;
    // a NATIVE attribute takes only what unboxes to it. NativeCall's long/size_t
    // aliases are not asked here; a lowercase name that is no native at all
    // (`class foo_t`, buf8) is checked as any type is, below.
    if (!nominalDeclType(ty)) {
        const char* kind = nullptr;
        const char* boxT = nullptr;
        if (ty == "num" || ty == "num32" || ty == "num64") { kind = "number"; boxT = "Num"; }
        else if (ty == "str") { kind = "string"; boxT = "Str"; }
        else if (ty == "byte" || ty == "uint" || ty == "uint8" || ty == "uint16" ||
                 ty == "uint32" || ty == "uint64") { kind = "unsigned integer"; boxT = "Int"; }
        else if (ty == "int" || ty == "int8" || ty == "int16" || ty == "int32" ||
                 ty == "int64" || ty == "atomicint") { kind = "integer"; boxT = "Int"; }
        if (!kind) return;
        if (wasNil || !defined(v))   // (worded as a native variable's: see nativeUndefCheck)
            throw RakuError{Value::typeObj("X::AdHoc"),
                "Cannot unbox a type object (" + std::string(wasNil ? "Nil" : v.typeName()) + ") to " +
                (boxT[0] == 'I' ? std::string("int.") : boxT[0] == 'N' ? "a num." : "a str.")};
        if (!I.typeOrSubsetMatches(v, boxT))
            I.throwTypedV("X::TypeCheck::Assignment",
                          {{"got", v}, {"expected", Value::typeObj(boxT)}, {"symbol", Value::str("$!" + at.name)}},
                          std::string("This type cannot unbox to a native ") + kind + ": P6opaque, " +
                          v.typeName());
        nativeAttrWidth(v, ty);
        return;
    }
    const char* smiley = at.defConstraint == 1 ? ":D" : at.defConstraint == 2 ? ":U" : "";
    bool ok;
    if (wasNil) ok = at.defConstraint != 1 || defined(v);
    else if (at.coerce) { // `has Int() $.x`: convert what it was given
        if (!I.typeOrSubsetMatches(v, ty)) v = I.coerceToType(v, ty);
        return;
    }
    // a Junction is stored whole, never threaded, so only a Junction slot takes one
    else if (isJunction(v)) ok = ty == "Junction";
    // …and the Mu type object is no Any (`has Any $.a` refuses `a => Mu`)
    else if (ty == "Any" && v.t == VT::Type && v.s == "Mu" && v.ofType().empty()) ok = false;
    // a Seq binds a Positional PARAMETER (the binder caches it) but is no
    // Positional to assign: `has Positional $.p` refuses a `.map` result
    else if (ty == "Positional" && v.t == VT::Array && v.isList &&
             (v.s == "Seq" || v.s == "HyperSeq" || v.s == "RaceSeq")) ok = false;
    else {
        // The nominal predicate does not know every built-in's place in the type
        // graph — a utf8 is Stringy — so a refusal of a BUILT-IN value is put to
        // a smartmatch before it stands. That errs only toward taking a value,
        // which is what the constructor always did. A user object or type is
        // left to the predicate, which walks its class exactly.
        auto conforms = [&](const std::string& t) {
            if (I.typeOrSubsetMatches(v, t)) return true;
            if (v.t == VT::Object || (v.t == VT::Type && I.classes_.count(v.s.str())) ||
                (v.t == VT::Hash && v.hashKind == "Failure") || I.subsets_.count(t))
                return false;
            return I.boolify(I.smartmatchValue("~~", v, Value::typeObj(t)));
        };
        ok = conforms(ty);
        // …and a type name means what it meant WHERE THE CLASS WAS DECLARED. A
        // lexical import can make `Bar` an alias of another class (`sub EXPORT
        // { 'Bar' => Foo }`) while an unrelated `class Bar` elsewhere in the
        // program answers to the name globally (S11-modules/export.t).
        if (!ok && scope)
            if (Value* tv = scope->find(ty); tv && tv->t == VT::Type && tv->s.str() != ty)
                ok = conforms(tv->s.copyText());
        if (ok && at.defConstraint) ok = (at.defConstraint == 1) == defined(v);
    }
    if (!ok)
        I.throwTypedV("X::TypeCheck::Assignment",
                      {{"got", v}, {"expected", Value::typeObj(ty)}, {"symbol", Value::str("$!" + at.name)}},
                      "Type check failed in assignment to $!" + at.name + "; expected " + ty + smiley +
                      " but got " + v.typeName() + " (" + typeCheckRepr(v) + ")" +
                      (at.defConstraint == 1 && v.t == VT::Type && v.s == ty ? " (perhaps Nil was assigned to a :D which had no default?)" : ""));
}

// A value the CALLER passed for a typed container attribute keeps the
// attribute's element type — coercing it to the sigil builds a fresh
// Array/Hash that knows nothing of the declaration — and every element it
// brings has to satisfy it, the same check the attribute's own later writes
// get. Used by the default constructor and by a `:@!a` parameter.
Value typedAttrContainer(Interpreter& I, Value v, const ClassAttr& at, ClassInfo* ci) {
    if ((at.sigil != '@' && at.sigil != '%') || at.type.empty()) return v;
    if (v.t != VT::Array && v.t != VT::Hash) return v;
    if (v.t == VT::Hash && !v.hashKind.empty()) return v; // a Set/Bag keys on ofType
    std::string held;
    if (v.ofType().empty()) v.ofTypeM() = roleTypeIn(ci, at.type, held);
    std::string want = I.elemTypeOf(v);
    // `has P() %.props` COERCES each element it is given (P's COERCE, or
    // the built-in conversion) rather than refusing what is not one yet
    if (at.coerce && !want.empty()) {
        if (v.t == VT::Array && v.arr()) {
            Value nv = Value::array(); nv.ofTypeM() = v.ofType();
            for (auto& el : *v.arr())
                nv.arr()->push_back(I.typeOrSubsetMatches(el, want) ? el : I.coerceToType(el, want));
            return nv;
        }
        if (v.hash()) {
            Value nv = Value::makeHash(); nv.ofTypeM() = v.ofType();
            for (auto& kv : *v.hash())
                (*nv.hash())[kv.first] = I.typeOrSubsetMatches(kv.second, want) ? kv.second
                                                                               : I.coerceToType(kv.second, want);
            return nv;
        }
    }
    if (!want.empty()) {
        std::string sym = std::string(1, at.sigil) + "!" + at.name;
        const ClassInfo* const cls = I.classOfTypeName(want);   // (an instance of it needs no more)
        if (v.t == VT::Array && v.arr()) { for (auto& el : *v.arr()) if (!objectIsA(el, cls)) I.checkElemType(want, el, sym); }
        else if (v.hash()) { for (auto& kv : *v.hash()) if (!objectIsA(kv.second, cls)) I.checkElemType(want, kv.second, sym); }
    }
    return nativeArrayAtWidth(I, std::move(v));   // (a native array's elements, at its width)
}

// Fill od->attrs for ci's whole inheritance chain, exactly as the default
// constructor does: named args bind DURING the walk (Rakudo's BUILDALL order,
// so a later default reading an earlier attribute sees the constructed value),
// each level's defaults evaluate in the DECLARING class's scope with `self`
// bound to the object under construction, same-named attrs of different
// sigils keep separate slots, native types seed their zeros, `is Set`-style
// containers instantiate, and the trailing pass binds public/`is built`
// nameds. The boxed-builtin constructors (`class D is DateTime`, SubDate.now)
// used stripped copies of this walk with NONE of that — `has $.b = $!a * 2`
// died "no self available" and providedArgs-order was never honoured
// (REVIEW-3.7 finding 6). Box od->boxed() BEFORE calling: parents construct
// first, so a default may read the boxed parent through self.
// The walk. `hooksFollow` says the caller runs the build chain after it: then,
// where it can be told apart, each class's attributes wait for its turn there.
Interpreter::AttrBuild::AttrBuild(Interpreter& interp, const PRef<ObjectData>& object, const std::shared_ptr<ClassInfo>& cls,
                                  ValueList& arguments, bool hooksFollow)
    : I(interp), od(object), ci(cls), args(arguments),
      turns(hooksFollow && plainFillPlan(*cls)->turns), chain{chainBuf, &chainSpill, 0} {
    // the planned fill, in two steps (PlainFill.h)
    if (turns && od->attrs.empty()) {
        const PlainFill* pf = plainFillPlan(*ci);
        if (plainFillGiven(*pf, *ci, args, planGiven)) plan = pf;
    }
    // The ancestor chain is rebuilt on EVERY construction, and allocated a
    // vector to hold what is almost always one or two pointers. A stack buffer
    // covers any hierarchy short of eight deep; deeper ones spill to the heap.
    attrChainOf(ci.get(), chainBuf, chainSpill, chain.n);
    watching = hooksFollow && attrInitWatchOpen(&*od, ci.get(), turns);
}

Interpreter::AttrBuild::~AttrBuild() { if (watching) attrInitWatchClose(&*od); }

// Does the class whose turn level `i` is filled on declare its own
// `submethod BUILD`? (a role's attributes are its composer's) Asked per named
// argument, so remembered per level for the construction.
bool Interpreter::AttrBuild::ownsBuild(size_t i) {
    if (i < 8 && ownBuild[i] >= 0) return ownBuild[i] != 0;
    const bool own = attrLevelOwnsBuild(chain, i);
    if (i < 8) ownBuild[i] = own ? 1 : 0;
    return own;
}

// A named argument sets each attribute of its name that is public (or
// `is built`), at every level of the chain: `class B is A { has %.data }`
// over A's `has @.data` fills both from `data => …`, and a subclass's private
// `$!x` neither takes the value nor keeps it from its parent's `$.x`.
static bool buildable(const ClassAttr& a) { return (a.pub || a.built) && !a.notBuilt; }

void Interpreter::AttrBuild::readArgs() {
    for (auto& arg : args)
        if (arg.t == VT::Pair) {
            // a class with its OWN BUILD initialises its attributes itself: the
            // default constructor does not bind them from named args (Rakudo's
            // BUILDPLAN), though their defaults still apply
            const ClassAttr* pat = nullptr;
            bool onChain = false;
            for (size_t i = 0; i < chain.n && !pat; i++)
                for (auto& a2 : chain.at(i)->attrs)
                    if (a2.name == arg.s && buildable(a2)) {
                        onChain = true;
                        if (!ownsBuild(i)) pat = &a2;
                        break;
                    }
            if (!onChain) {   // one no level has (begin()'s last pass)
                pat = ci->findAttr(arg.s);
                if (pat && !buildable(*pat)) pat = nullptr;
            }
            if (pat) {
                const std::string_view k = arg.s;
                bool seen = false;
                for (auto& pv : given)
                    if (pv.name == k) { pv.val = arg.pairVal(); pv.at = pat; pv.onChain = onChain; seen = true; break; }
                if (!seen) given.push_back(GivenArg{k, arg.pairVal(), pat, onChain});
            }
        }
}

// Does an argument fill an attribute of this turn after one whose default is
// evaluated? The arguments of a class are all stored before any of its
// defaults runs: `has $.r = $!n` reads the `n` its role declares, when given.
bool Interpreter::AttrBuild::givenAfterDefault(size_t at) {
    bool evaluated = false;
    for (size_t l = at; l < chain.n && (l == at || chain.at(l)->isRole); l++)
        for (auto& a : chain.at(l)->attrs) {
            if (!evaluated) { evaluated = (a.def && !a.hasDefVal) || a.buildFn.t == VT::Code; continue; }
            for (auto& pv : given) if (pv.name[0] == a.name[0] && pv.name == a.name) return true;
        }
    return false;
}

// a role's type-capture parameter, resolved per object (see roleTypeIn)
const std::string& Interpreter::AttrBuild::typeOf(const ClassAttr& at) { return roleTypeIn(ci.get(), at.type, roleHeld); }

// What a NAMED argument puts in its attribute: a Nil resets it to the
// attribute's `is default` when it has one, and anything else is checked
// as the assignment it is (see checkAttrStore)
Value Interpreter::AttrBuild::namedStore(const Value* pv, const ClassAttr& at, Env* scope) {
    const bool wasNil = pv && pv->t == VT::Nil;
    Value v = nilResetForAttr(pv ? *pv : Value::any(), at);
    if (wasNil && at.defaultTrait && at.sigil == '$') v = I.eval(const_cast<Expr*>(at.defaultTrait));
    checkAttrStore(I, v, at, typeOf(at), wasNil, scope);
    // a boxed attribute takes a native's VALUE: its width tags stayed on,
    // so `C.new(v => $an-int8)` then `.v = 300` wrapped to 44
    if (v.natBits() && !isNativeTypeName(at.type)) { v.setNatBits(0); v.natSigned = v.natFloat = false; }
    return v;
}

// What an `@` or `%` attribute holds once it is GIVEN v: the assignment its container makes
// (coerceToSigil), a `has %.b is Bag` its own; then the declared element type (typedAttrContainer).
Value Interpreter::AttrBuild::typedContainer(Value v, const ClassAttr& at) {
    if (at.sigil == '%' && kQuantHashKinds.count(at.containerIs)) return makeBaggy(v.flatten(), at.containerIs);
    return typedAttrContainer(I, coerceToSigil(std::move(v), at.sigil, at.objKeyed), at, ci.get());
}

// Did a hook write the attribute before its class's turn came to it? Then its
// default does not run (Rakudo's nqp::attrinited). The write sites note a slot
// they store into; what an `@!a.push` or a `%!h<k> =` put in, the container
// shows, and a bound slot is one that was written.
bool attrWritten(const ObjectData& od, const Value& slot, const ClassAttr& at) {
    // (a native number is asked for its value, by Rakudo too: a 0 stored there is nothing yet)
    if (at.sigil == '$' && (slot.t == VT::Int || slot.t == VT::Num) && isNativeTypeName(at.type) && !programDeclaresType(at.type))
        return slot.t == VT::Int ? slot.i != 0 : slot.n != 0;
    if (attrInitNoted(&od, &slot) || slot.isCell() || (slot.t == VT::Hash && slot.hashKind == "Proxy")) return true;
    if (at.sigil == '@') return slot.t == VT::Array && slot.arr() && !slot.arr()->empty();
    if (at.sigil == '%') return slot.t == VT::Hash && slot.hash() && !slot.hash()->empty();
    return at.sigil == '$' && (at.type.empty() || nominalDeclType(at.type)) && rtIsDefined(slot);
}

// The scope the defaults of one pass are evaluated in, and what it restores
struct Interpreter::AttrBuild::Scope {
    Interpreter& I;
    std::shared_ptr<Env> saved;
    std::optional<CallerOnDynChain> callerDyn;   // a default reads the caller's `$*x` (#312): see ensureEnv
    explicit Scope(Interpreter& i) : I(i), saved(i.tctx().cur) {}
    ~Scope() { I.tctx().cur = saved; }
};

// One class's attributes, or one role's. `All` is the whole of it in one pass.
// Else `Seed` gives each slot what it starts from, `Given` stores the named
// arguments, and `Default` runs the default of each attribute that has nothing.
static bool namesItsValue(const Expr& e) {
    return e.kind == NK::IntLit || e.kind == NK::NumLit || e.kind == NK::StrLit || e.kind == NK::InterpStr ||
           e.kind == NK::BoolLit || e.kind == NK::NameTerm;
}

// A value whose own type is the declared one: nothing for checkAttrStore to do.
static bool isOfPlainType(const Value& v, const ClassAttr& at) {
    if (at.sigil != '$' || at.defConstraint == 2) return false;
    const char* own = v.t == VT::Int ? "Int" : v.t == VT::Str ? "Str" : v.t == VT::Num ? "Num" : v.t == VT::Bool ? "Bool" : nullptr;
    return own && at.type == own && !programDeclaresType(at.type);
}

void Interpreter::AttrBuild::level(size_t lvlIx, Pass pass, Scope& sc) {
    ClassInfo* lvl = chain.at(lvlIx);
    if (lvl->attrs.empty()) return;   // nothing to seed at this level
    // each level's defaults close over ITS declaration scope
    // (class-body constants/lexicals — `constant %Glyphs` in
    // Font::AFM must resolve from another module's `.new`),
    // not over whatever scope the CALLER happens to be in
    // The scope is built only when a default actually has to be EVALUATED.
    // It costs an Env — a hash and a pad vector — plus a `self` definition,
    // and a class whose attributes all take a seed or a passed value
    // evaluates nothing at all. Reset to the caller's scope first, so a
    // level that builds none does not inherit the previous level's.
    I.tctx().cur = sc.saved;
    std::shared_ptr<Env> denv;
    auto ensureEnv = [&] {
        if (denv) return;
        if (!sc.callerDyn) sc.callerDyn.emplace(I.tctx(), sc.saved ? sc.saved.get() : I.global_.get());
        denv = makeSlabShared<Env>();
        denv->parent = lvl->declEnv ? lvl->declEnv : sc.saved;
        if (!selfEarlyMade) { selfEarly = Value::object(od); selfEarlyMade = true; }
        denv->define("self", selfEarly);
        noteSelfOwner(*denv, selfEarly, lvl->name);
        // A role's parameters are in scope for its attribute DEFAULTS, not
        // only for its method bodies: `role Instruction[$ins] { has $.instruction = $ins }`
        // is how Docker::File gives each of its dozen instruction classes
        // its own name, and the default evaluates HERE, at construction.
        // The bindings sit on the COMPOSING class (the role's own ClassInfo
        // is shared by every composer), so they are read off the object's
        // class chain rather than off `lvl`.
        for (ClassInfo* c = ci.get(); c; c = c->parent.get())
            for (auto& b : c->roleParamBindings)
                if (!b.first.empty() && !denv->local(b.first))
                    denv->define(b.first, b.second);
        I.tctx().cur = denv;
    };
    for (auto& at : lvl->attrs) {
        // its storage key, the rule the class's AttrLayout is built by
        // (attrStoreKey: the bare name, a sigil twin's "@name", or
        // "Owner\x01name" where a more derived class declares the name
        // too), pointing at the attribute's own name where it can
        std::string slotBuf;
        const std::string& slot = attrStoreKey(chain, lvlIx, at, slotBuf);
        GivenArg* provided = nullptr;
        for (auto& pv : given)
            if (pv.name == at.name) { provided = &pv; break; }
        if (provided && (!buildable(at) || ownsBuild(lvlIx))) provided = nullptr;
        const bool hasDefault = at.hasDefVal || at.def || at.buildFn.t == VT::Code;
        if (pass == Given && !provided) continue;
        if (pass == Default && (provided || !hasDefault || attrWritten(*od, od->attrs[slot], at))) continue;
        if (provided && pass != Seed) {
            // (an `is default` is evaluated in this level's scope, as a default is)
            if (at.defaultTrait && provided->val && provided->val->t == VT::Nil) ensureEnv();
            Value stored = typedContainer(namedStore(provided->val, at, lvl->declEnv.get()), at);
            // …and a passed container keeps the attribute's ELEMENT default:
            // `DA.new(subtags => <a b>).subtags[5]` is the `is default("")`,
            // not the bare element type
            // (one lookup: a hash entry never moves while the hash lives)
            {
                Value& sv = od->attrs[slot];
                sv = std::move(stored);
                if (at.defaultTrait && (at.sigil == '@' || at.sigil == '%') &&
                    (sv.t == VT::Array || sv.t == VT::Hash)) {
                    ensureEnv();
                    sv.elemDefaultM() = std::make_shared<Value>(I.eval(const_cast<Expr*>(at.defaultTrait)));
                }
            }
            continue;
        }
        const bool waits = pass == Seed && (provided || hasDefault);   // (its value comes on the class's turn)
        const bool userContainer = !at.containerIs.empty() && (at.sigil == '@' || (at.sigil == '%' && !kQuantHashKinds.count(at.containerIs))) &&
                                   I.classes_.count(at.containerIs) != 0;
        Value seed;
        if (pass == Default) seed = od->attrs[slot];
        else {
            // The value the slot holds when it has no explicit default.
            // A native-typed scalar takes its zero (`has atomicint $.n`
            // starts at 0); a named type takes its TYPE OBJECT (not Any),
            // so a `.= new` default reads that type object as its invocant
            // (`has T $.x .= new` == `$!x = T.new`) — Rakudo semantics.
            // …and a TYPED container attribute (`has Str @.data`, `has Int %.h`)
            // is an Array[Str]/Hash[Int]: the element type has to be ON the
            // slot, or `.of` answers (Mu) and nothing checks what enters it —
            // `has Str @.data` silently took Ints (issue #63).
            seed = at.sigil == '@' || at.sigil == '%'
                       ? rtTypedDefault(typeOf(at).c_str(), at.sigil)
                       : at.sigil == '&' ? unsetCallable(at) : Value::any();
            if (at.objKeyed && seed.t == VT::Hash) seed.objKeyed = true;
            if (at.sigil == '$' && !at.type.empty()) {
                if (at.type == "atomicint" || at.type == "byte" ||
                    at.type.rfind("int", 0) == 0 || at.type.rfind("uint", 0) == 0)
                    seed = Value::integer(0);
                else if (at.type.rfind("num", 0) == 0) seed = Value::number(0);
                else if (at.type == "str") seed = Value::str("");
                else if (nominalDeclType(at.type)) seed = Value::typeObj(at.type);
                nativeAttrWidth(seed, at.type);
            }
            if (!at.containerIs.empty() && at.sigil == '%') {
                if (kQuantHashKinds.count(at.containerIs))
                    seed = makeBaggy({}, at.containerIs); // has %.a is Set — empty Setty
                else if (userContainer) {
                    // a USER type: the attribute IS an instance of it, so
                    // its methods are reachable. DBIish declares
                    // `has %.Converter is DBDish::TypeConverter` and then
                    // calls `.convert` on it; as a plain Hash there was no
                    // such method and nothing said which line was at fault.
                    ValueList none;
                    ensureEnv();
                    seed = I.methodCall(Value::typeObj(at.containerIs), "new", none);
                }
            }
            // `has @.a is Buf` — an array attribute whose container is a byte buffer
            // (or a user Positional type)
            else if (!at.containerIs.empty() && at.sigil == '@') {
                static const std::set<std::string> blobTypes = {
                    "Blob", "Buf", "blob8", "blob16", "blob32", "blob64", "buf8", "buf16", "buf32", "buf64"};
                if (blobTypes.count(at.containerIs) || userContainer) {
                    ValueList none;
                    ensureEnv();
                    seed = I.methodCall(Value::typeObj(at.containerIs), "new", none);
                }
            }
        }
        // Pre-seed the slot so a self-referential default (`.= new`,
        // or one reading $!this-attr) sees the seed, not an unset Any.
        // …but only when there IS such a default. With none, the seed is
        // exactly what the final assignment below writes, so the pre-seed
        // was a second hash of the same name storing the same value.
        if ((at.def || userContainer) && pass == All) od->attrs[slot] = seed;
        if (at.def && !at.hasDefVal && !waits) ensureEnv();
        Value dv = waits ? seed
                 : at.hasDefVal ? at.defVal
                 : at.def ? I.eval(const_cast<Expr*>(at.def))
                 : at.buildFn.t == VT::Code
                          ? (ensureEnv(), I.callCallable(at.buildFn, ValueList{selfEarly}))
                          : seed;   // `.set_build(&closure)`, added at runtime
        dv.readonly = dv.immutableBind = false;   // `has $.x = CONST` (see nilResetForAttr)
        // A default is ASSIGNED to the attribute, as an argument is: a Nil
        // resets it (`has T $.x = Nil`), and what an expression or a
        // `.set_build` closure gave goes through the same check and coercion.
        // (One the compiler can read off the declaration, `has Int:U $.x = 42`,
        // Rakudo refuses there, by an exception of its own.)
        if (!waits && hasDefault && (at.sigil == '$' || at.sigil == '&')) {
            if (at.defConstraint && at.def && namesItsValue(*at.def) && (at.defConstraint == 1) != defined(dv))
                I.throwTypedV("X::TypeCheck::Attribute::Default", {{"name", Value::str("$!" + at.name)}},
                              "Type check failed on attribute '$!" + at.name + "'; expected " + at.type +
                              (at.defConstraint == 1 ? ":D but got " : ":U but got ") + dv.typeName());
            const bool wasNil = dv.t == VT::Nil;
            if (wasNil) dv = I.nilAttrDefault(at, at.type.empty() ? at.type : typeOf(at));
            if (wasNil || !isOfPlainType(dv, at)) checkAttrStore(I, dv, at, typeOf(at), wasNil, lvl->declEnv.get());
        }
        // the SIGIL is a container type: `has @.a = (1,2)` holds an
        // Array and `has %.h = (a=>1)` a Hash, so `.WHAT` answers
        // (Array)/(Hash) and the default renderer shows [1, 2] /
        // {:a(1)} rather than the List and Pair the initialiser
        // happened to produce.
        // …but a USER container type is the value: coercing it to
        // the sigil would turn the object straight back into the
        // plain Hash it was declared not to be.
        if (!waits && !userContainer && (at.def || at.hasDefVal || at.buildFn.t == VT::Code)) dv = typedContainer(dv, at);   // (a seed is the container already)
        // `has @.a is default(42)` — on a positional or associative the
        // trait is the ELEMENT default, as `my @a is default(42)` is
        if (at.defaultTrait && (at.sigil == '@' || at.sigil == '%') &&
            (dv.t == VT::Array || dv.t == VT::Hash)) {
            ensureEnv();
            dv.elemDefaultM() = std::make_shared<Value>(I.eval(const_cast<Expr*>(at.defaultTrait)));
        }
        // `has $.x does Foo` — the role goes into the initial value
        if (!waits) for (auto& rn : at.doesRoles) dv = I.mixinValue(std::move(dv), Value::typeObj(rn), /*copy=*/true);
        // …and the container a trait mixed a role into. A mixed-in Scalar
        // is no container any more, so a `$` attribute holds that one
        // object, shared, as in Rakudo; an `@`/`%` one gets a fresh
        // container of the mixed type
        if (at.containerProto.t == VT::Object && at.containerProto.obj()) {
            if (at.sigil == '$') {
                if (!at.def && !at.hasDefVal && at.buildFn.t != VT::Code) dv = at.containerProto;
            }
            else if (dv.t == VT::Array || dv.t == VT::Hash) {
                auto mixed = makePayload<ObjectData>();
                mixed->cls = at.containerProto.obj()->cls;
                mixed->attrs = at.containerProto.obj()->attrs;
                mixed->boxed() = dv;
                mixed->hasBoxed = true;
                dv = Value(); dv.t = VT::Object; dv.setObj(mixed);
            }
        }
        if (at.sigil == '$' && !at.type.empty()) nativeAttrWidth(dv, at.type);
        od->attrs[slot] = dv;
    }
}

void Interpreter::AttrBuild::begin() {
    if (plan) return plainFillSeed(*plan, *od);
    const bool attrsWereEmpty = od->attrs.empty();   // (for the layout check)
    // the attribute table gets one chunk the size the class declares
    // (VALUEHASH-SMALL-PLAN.md), before anything is stored in it
    {
        size_t nAttr = 0;
        for (size_t i = 0; i < chain.n; i++) nAttr += chain.at(i)->attrs.size();
        od->attrs.reserve(nAttr);
    }
    readArgs();
    {
        Scope sc(I);
        bool apart = false;
        eachAttrLevel(chain, [&](size_t i, size_t at) {
            if (i == at) {
                apart = !turns && given.n && givenAfterDefault(at);
                if (apart) for (Pass p : {Seed, Given, Default}) eachOfTurn(at, [&](size_t l) { level(l, p, sc); });
            }
            if (!apart) level(i, turns ? Seed : All, sc);
        });
    }
    // the default constructor binds nameds to declared PUBLIC attributes
    // only; anything else is silently ignored (Rakudo semantics — an
    // unknown name must NOT enter the attr store, or `$.name` inside a
    // method would see it instead of dying with X::Method::NotFound)
    // (`is built` opts a PRIVATE attr into construction-by-name — that is the
    // trait's whole purpose, and JSON::Class binds its $!declarant this way.)
    //
    // What the walk stored is not stored again. This pass is for what it cannot
    // reach: an attribute no level of the chain declares.
    for (auto& pv : given)
        if (!pv.onChain)
            od->attrs[pv.name] = typedContainer(namedStore(pv.val, *pv.at, ci->declEnv.get()), *pv.at);
    if (RAKUPP_UNLIKELY(g_attrLayoutCheck != nullptr)) attrLayoutCheck(*od, ci.get(), chain, attrsWereEmpty);
    if (attrsWereEmpty) {   // SPEED-PLAN S2: the table takes the layout its keys turned out to follow
        const AttrLayout* l = attrLayoutNow(ci.get(), chain);
        od->attrs.adoptLayout(l->id, l->keys, l->hashes);
    }
}

void Interpreter::AttrBuild::turn(ClassInfo* c, Pass p) {
    if (!turns || (c->isRole && c != ci.get())) return;
    if (plan) { if (p == Default) plainFillTurn(I, *plan, *od, *ci, c, planGiven); return; }
    size_t at = 0;
    while (at < chain.n && chain.at(at) != c) at++;
    if (at == chain.n) return;
    Scope sc(I);
    eachOfTurn(at, [&](size_t l) { level(l, p, sc); });
}

// X::Attribute::Required for `at`, named with its own sigil ('@!a' for `has @.a`)
void Interpreter::throwAttrRequired(const ClassAttr& at) {
    const std::string nm = std::string(1, at.sigil == '@' || at.sigil == '%' || at.sigil == '&' ? at.sigil : '$') + "!" + at.name;
    throwTypedV("X::Attribute::Required",
                {{"name", Value::str(nm)}, {"why", Value::str(at.requiredWhy)}},
                "The attribute '" + nm + "' is required" +
                (at.requiredWhy.empty() ? std::string(", ") : " because " + at.requiredWhy + ",\n") +
                "but you did not provide a value for it.");
}

void Interpreter::runAttrDefaults(const PRef<ObjectData>& od, const std::shared_ptr<ClassInfo>& ci, ValueList& args) {
    AttrBuild(*this, od, ci, args, /*hooksFollow=*/false).begin();
}

bool attrLevelOwnsBuild(const AttrChainView& chain, size_t i) {
    auto owns = [&](ClassInfo* c) {
        auto bm = c->methods.find("BUILD");
        return bm != c->methods.end() && bm->second.t == VT::Code && bm->second.code() &&
               bm->second.code()->ci().isSubmethod && !c->roleSubmethods.count("BUILD");
    };
    if (owns(chain.at(i))) return true;
    if (!chain.at(i)->isRole || !i) return false;
    while (i && chain.at(i)->isRole) i--;
    return owns(chain.at(i));
}

// Can a program tell filling `ci`'s attributes before any hook runs from
// filling each class's on its turn? It can where a hook runs before some
// attribute gets its value: a BUILD, and a default in its own class, or any
// hook, and an attribute with a value to come in a more derived one. And a
// missing `is required` argument is told before a default of its class is computed.
bool attrsTakeTurns(ClassInfo* ci) {
    ClassInfo* buf[8]; std::vector<ClassInfo*> spill; size_t n = 0;
    attrChainOf(ci, buf, spill, n);
    const AttrChainView chain{buf, &spill, n};
    bool required = false, computed = false;
    for (size_t i = 0; i < n; i++)
        for (auto& a : chain.at(i)->attrs) {
            required |= a.required;
            computed |= a.buildFn.t == VT::Code || (a.def && !a.hasDefVal && (a.defConstraint || !namesItsValue(*a.def)));
        }
    if (required && computed) return true;
    if (!ci->roleCtorHooks && !ci->findMethod("BUILD") && !ci->findMethod("TWEAK")) return false;
    bool before = false, build = false, tweak = false, r = false;
    eachAttrLevel(chain, [&](size_t i, size_t at) {
        if (i == at) {   // the next class's turn
            before |= build || tweak;
            build = ci->roleCtorHooks || composedHook(chain.at(at), "BUILD");
            tweak = composedHook(chain.at(at), "TWEAK");
        }
        for (auto& a : chain.at(i)->attrs) {
            const bool hasDefault = a.hasDefVal || a.def || a.buildFn.t == VT::Code;
            r |= (build && hasDefault) || (before && (hasDefault || buildable(a)));
        }
    });
    return r;
}

// The default constructor's build, once the class is known to take it: the
// attribute walk, the argument checks (positionals, `is required`, the type
// smileys, `where`, shapes) and the BUILD/TWEAK chain. Reached from the
// `.new`/`.bless` arm below and, for a class that needs nothing else of that
// arm, straight from methodCall (plainNewClass). `nb` is the nearest built-in
// ancestor (empty for none).
Value Interpreter::constructDefault(const std::shared_ptr<ClassInfo>& ci, ValueList& args, const std::string& nb, PRef<ObjectData> into) {
    // a role constructed as its own pun: its body's statements on the class
    // run for it, once, as a class composing it has them run at declaration
    if (ci->isRole && rolePunsRun_.insert(ci.get()).second) runRoleClassStatements(ci.get(), ci->name);
    auto od = into ? std::move(into) : makePayload<ObjectData>();
    od->cls = ci;
    AttrBuild attrs(*this, od, ci, args, /*hooksFollow=*/true);
    attrs.begin();
    // A class deriving a built-in SCALAR inherits that type's storage:
    // Rakudo's Str carries a `value` attribute, so `class S is Str`
    // constructed with `value => …` answers it from `~$s` and from a
    // qualified `self.Str::Str()`. The branch above boxes such a class
    // only when it adds NOTHING of its own; one that also declares
    // attributes or methods is an ordinary object here, and the
    // `value` argument — naming no attribute it declares — was
    // silently dropped, leaving it to stringify as its own gist.
    // Terminal::Table's `String is Str` is exactly that shape.
    //
    // A class declaring its OWN `value` keeps it (roast's
    // `class DifferentReal is Real { has $.value }`), and with no
    // `value` argument nothing changes.
    //
    // …with one exception, measured against Rakudo: deriving `Str`,
    // the argument fills BOTH — the subclass's attribute and the
    // string the instance IS. (`Real` is a role with no storage, so
    // the roast case above still keeps the box empty.) PDF's
    // TextString is `class … is Str { has $.value }` and passes
    // itself to a `Str $str` routine to encode; without the string
    // behind it every author, title and date in a document was
    // written out as the object's own gist.
    if (!nb.empty() && (!ci->findAttr("value") || nb == "Str") &&
        (nb == "Int" || nb == "Num" || nb == "Rat" || nb == "FatRat" ||
         nb == "Str" || nb == "Cool" || nb == "Real" || nb == "Numeric" ||
         nb == "Complex" || nb == "Bool"))
        for (auto& a : args)
            if (a.t == VT::Pair && a.s == "value" && a.pairVal()) {
                od->hasBoxed = true;
                od->boxed() = *a.pairVal();
                break;
            }
    // the checks below walk the chain too
    const size_t nChain = attrs.chain.n;
    auto chainAt = [&](size_t i) -> ClassInfo* { return attrs.chain.at(i); };
    // enforce an attribute type smiley (`has Int:D $.a` / `has Int:U $.a`)
    // on the FINAL slot value, matching Rakudo's X::TypeCheck::Attribute::Default.
    // Only when the attr actually received a value (an explicit default or a
    // construction arg); a bare `has T:D $.x` with neither is a compile-time
    // concern (X::Syntax::Variable::MissingInitializer) we don't model here.
    // the DEFAULT constructor takes named arguments only — a class
    // that wants positionals writes its own .new or a BUILD
    // …but a class deriving a BUILT-IN (`is Num`, `is Str`) inherits
    // that type's constructor, which does take a positional
    // `nb` empty means NO ancestor carries a nativeParent at all, so the
    // walk below cannot find one either — skip it rather than re-walking
    // the whole chain to prove what the search above already established.
    bool nativeBased = false;
    if (!nb.empty())
        for (ClassInfo* c2 = ci.get(); c2; c2 = c2->parent.get())
            // the implicit Grammar ancestor brings no positional
            // constructor — Rakudo's G.new(42) refuses like any class
            if (!c2->nativeParent.empty() && c2->nativeParent != "Grammar") { nativeBased = true; break; }
    // The two lookups are ordered LAST on purpose: they hash a name and
    // walk the inheritance chain, while the thing they guard only
    // matters when a positional argument is actually present — which,
    // for the default constructor, is the error case and not the
    // common one.
    // (a Pair passed POSITIONALLY — `Plain.new($pair)` — is a
    // positional too: only a named argument is one)
    bool anyPositional = false;
    for (auto& arg : args)
        if (!(arg.t == VT::Pair && arg.namedArg)) { anyPositional = true; break; }
    // (a BUILD does not change that: Mu.new passes it NAMED arguments only)
    // …and neither does a user `multi method new` none of whose
    // candidates took these arguments: the call falls through to
    // Mu.new, which refuses the positionals (workout.t's Vector)
    if (anyPositional && !nativeBased)
        for (auto& arg : args)
            if (!(arg.t == VT::Pair && arg.namedArg))
                throwTypedV("X::Constructor::Positional",
                            {{"type", Value::typeObj(ci->name)}},
                            "Default constructor for '" + ci->name +
                            "' only takes named arguments");
    // `is required` is checked DURING the construction walk below, after
    // a class's own BUILD and before its own TWEAK — Rakudo raises it
    // from BUILDALL, so a custom `submethod BUILD` that fills the
    // attribute itself satisfies it (DBDish::Pg's DBError::Pg reads
    // every one of its `is required` fields off the PGresult) while a
    // TWEAK that would fill it comes too late and still throws.
    // A class's own BUILD, or the one it composed from a role: the role's
    // BUILD runs on the COMPOSER's turn (composedHook), so it is the
    // composer's BUILD that decides what reached the slot
    auto ownBuild = [](ClassInfo* rc) { return composedHook(rc, "BUILD") != nullptr; };
    auto checkAttrsOf = [&](ClassInfo* rc, bool hasBuild) {
        for (auto& at : rc->attrs) {
            if (!at.required) continue;
            // `is required` means SUPPLIED AT CONSTRUCTION — a default
            // of its own does not excuse it
            const Value* argV = nullptr;
            for (auto& arg : args)
                if (arg.t == VT::Pair && arg.s == at.name) { argV = &arg; break; }
            // …but a `T:D` attribute of a class with its own BUILD was
            // not judged before that BUILD ran (see the smiley check
            // below): judge it now, on what BUILD left in the slot
            if (at.defConstraint == 1 && !at.def && !at.hasDefVal && hasBuild) {
                auto ait = od->attrs.find(at.name);
                if (ait != od->attrs.end() && defined(ait->second)) continue;
                if (argV && argV->pairVal() && !defined(*argV->pairVal())) {
                    const Value& got = *argV->pairVal();
                    throwTypedV("X::TypeCheck::Assignment",
                                {{"symbol", Value::str("$!" + at.name)}, {"got", got},
                                 {"expected", Value::typeObj(at.type)}},
                                "Type check failed in assignment to $!" + at.name +
                                "; expected " + at.type + ":D but got " + got.typeName() +
                                " (" + got.typeName() + ")");
                }
                argV = nullptr;   // the argument never reached the slot
            }
            // (a class's own BUILD decides what reaches the slot: an argument
            // its signature ignores initializes nothing — `submethod BUILD() {}`
            // with `.new(:x(5))` is still X::Attribute::Required)
            if (argV && hasBuild && !at.def && !at.hasDefVal) argV = nullptr;
            if (argV) continue;
            // …or filled by a custom BUILD. A default of the
            // attribute's OWN does not excuse it (Rakudo: `has $.d
            // is required = 7` still demands the argument), so only
            // an attribute with no default can be satisfied this way.
            if (!at.def && !at.hasDefVal) {
                auto ait = od->attrs.find(at.name);
                // (an Array/Hash attribute is always "defined": it
                // counts as filled once it holds something)
                if (ait != od->attrs.end() && defined(ait->second)) {
                    const Value& av = ait->second;
                    if (!((at.sigil == '@' && av.t == VT::Array && av.arr() && av.arr()->empty()) ||
                          (at.sigil == '%' && av.t == VT::Hash && av.hash() && av.hash()->empty())))
                        continue;
                }
            }
            // …or WRITTEN during construction, defined or not (Rakudo's
            // attrinited); a `T:D` one still wants a defined value
            if (attrs.watching && at.defConstraint != 1) {
                auto ait = od->attrs.find(at.name);
                if (ait != od->attrs.end() && attrInitNoted(&*od, &ait->second)) continue;
            }
            throwAttrRequired(at);
        }
    };
    // A composed role is in the chain only for this step, and its turn comes
    // BEFORE its composer's — before the role's BUILD, which runs on the
    // composer's turn, has bound anything (Cro's `role Cro::Policy::Timeout
    // { has Real() $.total is required; submethod BUILD(:$!total) }` failed
    // every request). So a role's attributes are checked on its COMPOSER's
    // turn, under the composer's BUILD: the roles in its parent slots, and
    // the roles those do in turn.
    auto checkRolesOf = [&](auto& self, ClassInfo* c, bool hasBuild, int depth) -> void {
        if (depth > 32) return;
        auto one = [&](ClassInfo* r) {
            if (!r || !r->isRole) return;
            checkAttrsOf(r, hasBuild);
            self(self, r, hasBuild, depth + 1);
        };
        one(c->parent.get());
        for (auto& p : c->extraParents) one(p.get());
    };
    auto checkRequiredFor = [&](ClassInfo* rc) {
        if (rc->isRole && rc != ci.get()) return;
        const bool hasBuild = ownBuild(rc);
        checkAttrsOf(rc, hasBuild);
        checkRolesOf(checkRolesOf, rc, hasBuild, 0);
    };
    // What one level's attributes were given, once they hold it
    auto judge = [&](size_t ci2) {
        std::string slotBuf;
    // `where {…}` attribute constraints hold at construction too:
    // a DEFINED slot value (arg-provided or defaulted) must satisfy
    // its attr's constraint (Date::Event's lat/lon bounds)
        for (auto& at : chainAt(ci2)->attrs) {
            if (!at.where) continue;
            auto wit = od->attrs.find(attrStoreKey(attrs.chain, ci2, at, slotBuf));
            if (wit == od->attrs.end() || !defined(wit->second)) continue;
            if (!attrWhereOk(at.where, wit->second, ci.get()))
                throwTypedV("X::TypeCheck::Assignment", {{"got", wit->second}},
                    "Type check failed on attribute '$!" + at.name +
                    "'; the value does not satisfy its where constraint");
        }
    // a SHAPED array attribute (`has @.a[3;3]`) is that shape,
    // filled from whatever it was given
        for (auto& at : chainAt(ci2)->attrs) {
            if (!at.shape || at.sigil != '@') continue;
            std::vector<long long> dims = evalShapeDims(const_cast<Expr*>(at.shape));
            if (dims.empty()) continue;
            ValueList flat;
            const std::string& slot = attrStoreKey(attrs.chain, ci2, at, slotBuf);
            auto ait = od->attrs.find(slot);
            if (ait != od->attrs.end()) {
                std::function<void(const Value&)> fl = [&](const Value& v) {
                    if (v.t == VT::Array && v.arr()) { for (auto& e : *v.arr()) fl(e); }
                    else flat.push_back(v);
                };
                if (ait->second.t == VT::Array && ait->second.arr())
                    for (auto& e : *ait->second.arr()) fl(e);
            }
            long long cap = 1;
            for (auto d : dims) cap *= d;
            if ((long long)flat.size() > cap)
                throwTypedV("X::OutOfRange", {},
                            "Index " + std::to_string(cap) + " for dimension 1 out of range (must be 0.." +
                            std::to_string(cap - 1) + ")");
            od->attrs[slot] = makeShapedContainer(dims, at.type, &flat);
        }
    };
    if (!attrs.turns) for (size_t ci2 = nChain; ci2-- > 0;) judge(ci2);
    Value self = Value::object(od);
    // bless does not re-run BUILD-from-new args the same way, but running
    // BUILD here matches the common `self.bless(:attr(...))` usage.
    // the lambda is passed as a pointer pair, not wrapped in a
    // std::function — see BuildStep
    auto afterBuild = [&](ClassInfo* rc) {
        // `is required` is asked between the arguments and the defaults:
        // `has Int:D $.y = self.x` must not complain about y when the real
        // fault is the missing x
        attrs.turn(rc, AttrBuild::Given);
        checkRequiredFor(rc);
        if (!attrs.turns || (rc->isRole && rc != ci.get())) return;
        attrs.turn(rc, AttrBuild::Default);
        for (size_t at = 0; at < nChain; at++) if (chainAt(at) == rc) { attrs.eachOfTurn(at, judge); break; }
    };
    BuildStep reqStep{[](void* p, ClassInfo* rc) { (*static_cast<decltype(afterBuild)*>(p))(rc); }, &afterBuild};
    runBuildChain(ci.get(), self, args, reqStep);
    maybeRegisterDestroy(self);
    return self;
}

}
