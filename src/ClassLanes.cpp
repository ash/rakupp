// ClassLanes.cpp — questions a user class answers for all its instances
//
// `$obj ~~ P`, `$obj.isa(P)`, `$obj.WHAT`, `.^name`, `.DEFINITE` and
// `.defined` depend on the object's class and on the symbol table, not on the
// object. The general arms (applyArithGeneral's smartmatch, methodCallPart2
// and 3) work from the class's name, through every other kind of value there
// is. Here each answer is asked of them once per class and kept: the first two
// per thread, by class and type name, the rest at the place that asks
// (SiteCache.h).
#include "BuiltinsParts.h"
#include "InterpreterParts.h"
#include "PlainFill.h"
#include "Construct.h"
#include "Pristine.h"
#include "SiteCache.h"

namespace rakupp {

extern std::atomic<uint64_t> g_symbolGen;   // Interpreter.cpp: moves on every structural symbol change

// An instance of a user class with no built-in value inside and no container
// tag of its own: nothing about it but its class can decide these answers
static inline ClassInfo* plainInstance(const Value& v) {
    ObjectData* od = v.t == VT::Object ? v.obj() : nullptr;
    ClassInfo* ci = od && !od->hasBoxed && v.hashKind.empty() ? od->cls.get() : nullptr;
    return ci && ci->repr.empty() ? ci : nullptr;
}

// A type object with no smiley, parameter or coercion
static inline bool plainTypeObject(const Value& r) {
    return r.t == VT::Type && !r.i && !r.x_.get() && r.hashKind.empty();
}

// ---------------------------------------------------------------------------
// `~~` and `.isa` against a type, kept per (class, type name)
// ---------------------------------------------------------------------------
namespace {
struct ClassAsk {
    const ClassInfo* cls;
    uint64_t serial, gen;   // (as a SiteCache knows a class, and the generation + 1)
    signed char ans[2];     // `~~` and `.isa`: -1 not asked, else the answer
    unsigned char n;
    char name[37];
};
}
static thread_local ClassAsk g_classAsks[64] = {};

// The entry for this pair, emptied for it when it held another. Null when the
// answer may depend on more: a subset (its `where` asks the value), a class
// with an ACCEPTS of its own, a name past the entry's room.
static ClassAsk* classAsk(Interpreter& I, const ClassInfo* ci, const Value& type) {
    const std::string_view n = type.s;
    if (n.empty() || n.size() > sizeof(ClassAsk::name)) return nullptr;
    const uint64_t gen = g_symbolGen.load(std::memory_order_relaxed) + 1;
    const size_t h = ((uintptr_t)ci >> 5) ^ (n.size() * 7 + (unsigned char)n.front() * 5 + (unsigned char)n.back() * 3);
    ClassAsk& a = g_classAsks[(h ^ h >> 6) & 63];
    if (a.cls == ci && a.gen == gen && a.serial == ci->serial && a.n == n.size() && std::memcmp(a.name, n.data(), n.size()) == 0)
        return &a;
    const std::string name(n);
    if (I.subsets_.count(name)) return nullptr;
    if (auto it = I.classes_.find(name); it != I.classes_.end() && it->second && it->second->findMethod("ACCEPTS")) return nullptr;
    a.cls = ci;
    a.serial = ci->serial;
    a.gen = gen;
    a.ans[0] = a.ans[1] = -1;
    a.n = (unsigned char)n.size();
    std::memcpy(a.name, n.data(), n.size());
    return &a;
}

bool Interpreter::classMatchMemo(const std::string& op, const Value& l, const Value& r, Value& out) {
    const ClassInfo* ci = plainInstance(l);
    if (!ci || !plainTypeObject(r) || valueSmartmatch_ || !pristineBut(Touch::Reports) || boundInfixPossible(op)) return false;
    ClassAsk* a = classAsk(*this, ci, r);
    if (!a) return false;
    if (a->ans[0] < 0) {
        const uint64_t gen = a->gen;
        out = applyArith(op, l, r);
        // (asking may have run something that reused the entry)
        if (out.t == VT::Bool && (a = classAsk(*this, ci, r)) && a->gen == gen) a->ans[0] = out.b;
        return true;
    }
    out = Value::boolean(a->ans[0] != 0);
    return true;
}

// `$obj.isa(T)`, the class having no `isa` of its own (siteMethodCall's to know)
bool Interpreter::classIsaMemo(const Value& inv, const Value& type, Value& out) {
    const ClassInfo* ci = plainInstance(inv);
    if (!ci || !plainTypeObject(type) || !pristineBut(Touch::Reports)) return false;
    ClassAsk* a = classAsk(*this, ci, type);
    if (!a) return false;
    if (a->ans[1] < 0) {
        const uint64_t gen = a->gen;
        out = methodCall(inv, "isa", ValueList{type});
        if (out.t == VT::Bool && (a = classAsk(*this, ci, type)) && a->gen == gen) a->ans[1] = out.b;
        return true;
    }
    out = Value::boolean(a->ans[1] != 0);
    return true;
}

// ---------------------------------------------------------------------------
// A bare name on the right of `~~` that can only be a type: it is read without
// making the left side the topic first, which nothing in a name can see
// ---------------------------------------------------------------------------
bool Interpreter::termNamesType(const NameTerm* nt) {
    const uint64_t gen = (g_symbolGen.load(std::memory_order_relaxed) + 1) << 1;
    uint64_t k = nt->typeTerm;
    if ((k & ~uint64_t(1)) != gen) {
        const std::string& n = nt->name;
        const bool is = !n.empty() && n[0] >= 'A' && n[0] <= 'Z' && !nt->pkgSelf && nt->ofType.empty() &&
                        n.find_first_of("<[(") == std::string::npos && n != "Empty" &&
                        (classes_.count(n) || isKnownTypeName(n)) && !subsets_.count(n);
        nt->typeTerm = k = gen | (is ? 1 : 0);
    }
    return k & 1;
}

// evalRareExpr's lexical arm for such a name, without the copy. Null for a
// core type's or an enum member's name (which it answers before that arm, and
// marks the node as one), and for anything but a plain type object.
const Value* Interpreter::boundTypeTerm(const NameTerm* nt) {
    if (nt->coreEnum != 0 || nt->coreType != 0 || nt->defConstraint || !termNamesType(nt) || requireHidden(nt->name)) return nullptr;
    const Value* p = nt->sealedName ? sealedLookup(nt->sealedSlot, nt->name) : tctx().cur->find(nt->name);
    return p && plainTypeObject(*p) ? p : nullptr;
}

// A sealed type name as an expression (NameTerm::sealedName). Until its slot is
// kept, evalRareExpr answers, and the answer is kept only when it is the type the
// program's root scope holds under that name; after that, the slot's type is the
// answer, with none of evalRareExpr's tests and no walk through the scopes.
Value Interpreter::sealedTypeTerm(NameTerm* nt) {
    if (Value* s = nt->sealedSlot.get()) {
        if (const Value* d = s->deref(); d && plainTypeObject(*d)) return *d;
        return evalRareExpr(nt);
    }
    Value v = evalRareExpr(nt);
    if (plainTypeObject(v) && !requireHidden(nt->name)) {
        Env* owner = nullptr;
        if (Value* raw = tctx().cur->findRaw(nt->name, &owner); raw && owner == global_.get())
            if (const Value* d = raw->deref(); d && plainTypeObject(*d) && std::string_view(d->s) == std::string_view(v.s))
                nt->sealedSlot.publish(raw);
    }
    return v;
}

// ---------------------------------------------------------------------------
// `$obj.WHAT`, `$obj.DEFINITE` and `$obj.^name`: what the metaclass says, which
// no method of the class changes. An invocant that is no plain instance goes to
// evalMethodCallExpr, already evaluated.
// ---------------------------------------------------------------------------
signed char Interpreter::metaAskShape(const MethodCall* mc) {
    if (!mc->inv || mc->inv->kind != NK::VarExpr || static_cast<const VarExpr*>(mc->inv.get())->declare || !mc->args.empty() ||
        mc->methodExpr || !mc->methodQual.empty() || mc->bang || mc->hyper || mc->allMode || mc->maybe || mc->mutate)
        return 0;
    const std::string& m = mc->method;
    return mc->meta ? (m == "name" ? 2 : 0) : m == "WHAT" || m == "DEFINITE" ? 2 : 0;
}

Value Interpreter::metaAskCall(MethodCall* mc) {
    Value inv = eval(mc->inv.get());
    if (ClassInfo* ci = plainInstance(inv); ci && pristine() && !anyRevSwitch_) {
        if (!mc->meta && mc->method[0] == 'D') return Value::boolean(true);
        const uint64_t gen = g_symbolGen.load(std::memory_order_relaxed) + 1;
        SiteEntry* e = mc->site.find(ci, ci->serial);
        uint64_t a = 0, b = 0;
        if (!e || !SiteCache::read(*e, gen, a, b)) {
            // the answer is the class's name as it stands, for all but a pun, a
            // mixin and a class with a `^name` of its own: the general arm says
            const Value v = methodCall(inv, mc->meta ? "^name" : "WHAT", ValueList{}, nullptr, /*skipOwn=*/!mc->meta);
            a = mc->meta ? v.t == VT::Str && v.hashKind.empty() && !ci->findMethod("^name") && v.s == ci->name
                         : plainTypeObject(v) && v.s == ci->name;
            if (e || (e = mc->site.add(ci, ci->serial))) SiteCache::publish(*e, gen, a, b);
        }
        if (a) return mc->meta ? Value::str(ci->name) : Value::typeObj(ci->name);
    }
    return evalMethodCallExpr(mc, &inv);
}

// `$obj.WHAT === P`: two type objects of one name are one type
Value Interpreter::whatIsType(Binary* b) {
    const Value l = eval(b->lhs.get());
    if (const Value* p = boundTypeTerm(static_cast<const NameTerm*>(b->rhs.get())); p && plainTypeObject(l) && l.s == p->s)
        return Value::boolean(true);
    const Value r = eval(b->rhs.get());
    if (plainTypeObject(l) && plainTypeObject(r) && l.s == r.s) return Value::boolean(true);
    return applyBinOp(b->op, l, r);
}
bool Interpreter::whatIsTypeShape(const Binary* b) {
    if (!b->lhs || !b->rhs || b->rhs->kind != NK::NameTerm || b->lhs->kind != NK::MethodCall) return false;
    auto* mc = static_cast<const MethodCall*>(b->lhs.get());
    return !mc->meta && mc->method == "WHAT" && metaAskShape(mc) == 2 && !lexShadowPossible(b->written()) &&
           !boundInfixPossible(b->op) && termNamesType(static_cast<const NameTerm*>(b->rhs.get()));
}

// ---------------------------------------------------------------------------
// `.value` and `.key` of an enum's member or a Pair, as the arms in
// methodCallPart2 and MethodCallTail answer them
// ---------------------------------------------------------------------------
bool Interpreter::valueOrKey(const MethodCall* mc, const Value& inv, Value& out) {
    const std::string& m = mc->method;
    const bool value = m.size() == 5 && opEq(m, "value");
    if ((!value && !(m.size() == 3 && opEq(m, "key"))) || !mc->args.empty() || mc->bang || !pristineBut(Touch::Reports)) return false;
    if (inv.t == VT::Pair) {
        if (!rtQueryPlain(inv)) return false;
        out = value ? rtMValue(*this, inv) : rtMKey(*this, inv);
        return true;
    }
    // (an enum whose type is in the class table has roles or methods of its own)
    if (inv.t != VT::Int || inv.enumName().empty() || inv.enumType().empty() || !inv.hashKind.empty() || inv.big() ||
        inv.isAllomorph() || classes_.count(inv.enumType().str()))
        return false;
    out = !value ? Value::str(inv.enumName()) : inv.pairVal() ? *inv.pairVal() : Value::integer(inv.i);
    return true;
}

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------
// plainNewClass's walk over the ancestry: false for an ancestor that rules the
// plain path out (a built-in parent, a Rational), and `checked` set for one
// whose attributes want the checking constructor. EVERY parent counts, not
// only the first: `class Y is A is Q`, with Q's `has $.q is required`, took
// the unchecked path and built without it.
static bool plainNewAncestry(ClassInfo* c, bool& checked, int depth) {
    for (; c && depth < 64; c = c->parent.get()) {
        if (!c->nativeParent.empty()) return false;
        for (auto& at : c->attrs)
            if (at.required || at.defConstraint || at.where || at.shape) checked = true;
        for (auto& r : c->doneRoles)
            if (r == "Rational" || r.rfind("Rational[", 0) == 0) return false;
        for (auto& p : c->extraParents) if (!plainNewAncestry(p.get(), checked, depth + 1)) return false;
    }
    return true;
}

// A class whose `.new` with named arguments is the default construction and
// nothing else: no `new` that could take them (newNeedsPositional), no `bless`
// or `^new` of its own, no built-in parent or Rational role to back it, no
// native representation, no attribute the construction has to judge afterwards
// (`is required`, a smiley, a `where`, a shape), and no name the general path
// treats specially (an exception's or another of the setting's packages', a
// pun's). For such a class the general path's special cases cannot apply, and
// its `.new` is runAttrDefaults and the build chain. The callers pass named
// arguments only. A class the program declared under a core type's bare name
// (`class Order`) is such a class too, with 4 added to the answer: its type
// object means the class only where the declaration is in scope (coreNamedHere).
static int plainNewClass(Interpreter& I, ClassInfo& ci, bool bless = false) {
    const int kind = [&]() -> int {
    if (!ci.decl || ci.isRole || !ci.repr.empty() || ci.awaitingCompose || !ci.roleVariants.empty())
        return 0;
    const std::string& n = ci.name;
    if (n.find_first_of("\x01[") != std::string::npos || (n.find(':') != std::string::npos && isKnownTypeName(n))) return 0;
    if (ci.findMethod("bless") || ci.findMethod("^new") || ci.methodHandles.count("new")) return 0;
    // (`has $.bless`, `has $.new`: the accessor is the class's own method of that name)
    const std::string* slot = nullptr;
    std::string slotBuf;
    if (ci.findAccessorAttr("bless", slot, slotBuf) || ci.findAccessorAttr("new", slot, slotBuf)) return 0;
    const Value* own = bless ? nullptr : ci.findMethod("new");
    if (own && newNeedsPositional(ci)) own = nullptr;
    // `is required`, a type smiley, `where` or a shape: still the default
    // construction, but with the checks that come with it (constructDefault)
    bool checked = false;
    if (!plainNewAncestry(&ci, checked, 0)) return 0;
    if (I.typeOrSubsetMatches(Value::typeObj(n), "Rational")) return 0;
    // a `new` of its own that is one method takes every call there is
    if (own) return own->t == VT::Code && own->code() && own->code()->ci().isMethod && !own->code()->ci().isMultiDispatcher &&
                    !own->code()->ci().isStub && !own->code()->ci().isSubmethod && own->code()->cold().wrappers.empty() ? 3 : 0;
    return checked ? 2 : 1;
    }();
    return kind && isKnownTypeName(ci.name) ? kind | 4 : kind;
}

// `Order.new` where a class took that core name: the class's, where its
// declaration is in scope (methodCall's own test for a `.new` of such a name).
// Outside it the name is the core type's again, and the general path's.
static bool coreNamedHere(const Value& type) {
    Env* cur = Interpreter::tctx().cur.get();
    const Value* lex = cur ? cur->find(type.s.copyText()) : nullptr;
    return lex && lex->t == VT::Type;
}

// The class a type object names, when its `.new` is the plain default construction (plainNewClass's 1)
ClassInfo* Interpreter::plainNewClassOf(const Value& t) {
    auto cit = t.t == VT::Type && !t.ext() && t.ofType().empty() ? classes_.find(t.s) : classes_.end();
    if (cit == classes_.end() || !cit->second) return nullptr;
    const uint64_t key = (g_symbolGen.load(std::memory_order_relaxed) + 1) << 3;   // (methodCall's memo)
    uint64_t k = cit->second->plainNewKey;
    if ((k & ~uint64_t(7)) != key) cit->second->plainNewKey = k = key | (uint64_t)plainNewClass(*this, *cit->second);
    return (k & 7) == 1 ? cit->second.get() : nullptr;   // (not a core type's name: a kernel asks with no scope)
}

// `.new` and `.bless` of a plain class, for methodCall: straight to the build,
// past the general path's special cases, which such a class cannot meet. The
// build's own Failure (BuildFailureEx) is caught here as the general path
// catches it. `.bless` is that build too, for a class with a `new` of its own
// as well, and asked of an instance it makes another of the same class. Such a
// `new` that is one method (kind 3) is called straight. `taken` stays false,
// with the arguments untouched, for everything else. The object is the return
// value: handed back through a parameter it cost a construction 72 instructions.
Value Interpreter::constructLane(const Value& inv, const std::string& m, ValueList& args, const std::vector<ExprPtr>* rwArgs, bool& taken) {
    const bool bless = m.size() == 5 && opEq(m, "bless");
    if (!(inv.t == VT::Type ? !inv.ext() && inv.ofType().empty() : bless && inv.t == VT::Object && inv.obj() && inv.hashKind.empty()))
        return Value();
    const std::shared_ptr<ClassInfo>* cls = nullptr;
    if (inv.t == VT::Object) cls = &inv.obj()->cls;
    else if (auto cit = classes_.find(inv.s); cit != classes_.end()) cls = &cit->second;
    if (!cls || !*cls) return Value();
    ClassInfo& ci = **cls;
    const uint64_t key = (g_symbolGen.load(std::memory_order_relaxed) + 1) << 3;
    DecidedOnce<uint64_t>& memo = bless ? ci.plainBlessKey : ci.plainNewKey;
    uint64_t k = memo;
    if ((k & ~uint64_t(7)) != key) {
        k = key | (uint64_t)plainNewClass(*this, ci, bless);
        memo = k;
    }
    const unsigned kind = k & 3;   // 0 the general path, 1 plain, 2 plain with checks, 3 its own `new`
    if (RAKUPP_UNLIKELY(k & 4) && inv.t == VT::Type && !coreNamedHere(inv)) return Value();
    if (kind == 3 && pristine() && !anyRevSwitch_) {
        bool junction = false;
        for (auto& a : args) if (a.t == VT::Array && isJunction(a)) { junction = true; break; }
        if (!junction) {
            ExecContext& t = tctx();
            t.ctorCatchSkip = false;
            t.ctorCatchDepth++;
            struct G { ExecContext& t; ~G() { t.ctorCatchDepth--; } } g{t};
            taken = true;
            try { return invokeMethodChain(m, &ci, inv, std::move(args), rwArgs); }
            catch (BuildFailureEx& bf) { return bf.failure; }
        }
    }
    bool named = kind == 1 || kind == 2;
    // (a Pair passed POSITIONALLY is not a named argument: the general path refuses it, as Rakudo's default constructor does)
    for (auto& a : args) if (!(a.t == VT::Pair && a.namedArg)) { named = false; break; }
    if (named) {
        ExecContext& t = tctx();
        const bool armed = t.ctorCatchSkip;   // an outer `.new` of this same call armed it
        t.ctorCatchSkip = false;
        auto build = [&]() -> Value {
            if (kind == 2) return constructDefault(*cls, args, std::string());
            auto od = makePayload<ObjectData>();
            od->cls = *cls;
            const PlainFill* pf = plainFillPlan(ci);   // (PlainFill.h: the class's attributes, planned once)
            if (RAKUPP_UNLIKELY(pf->turns)) {
                AttrBuild attrs(*this, od, *cls, args, /*hooksFollow=*/true);
                attrs.begin();
                Value self = Value::object(od);
                runBuildChain(&ci, self, args, attrs.step());
                maybeRegisterDestroy(self);
                return self;
            }
            if (!plainFillRun(*this, *pf, *od, ci, args)) runAttrDefaults(od, *cls, args);
            Value self = Value::object(od);
            if (pf->noHooks) return self;
            runBuildChain(&ci, self, args);
            maybeRegisterDestroy(self);
            return self;
        };
        taken = true;
        if (armed) return build();
        t.ctorCatchDepth++;
        struct G { ExecContext& t; ~G() { t.ctorCatchDepth--; } } g{t};
        try { return build(); }
        catch (BuildFailureEx& bf) { return bf.failure; }
    }
    return Value();
}

}  // namespace rakupp
