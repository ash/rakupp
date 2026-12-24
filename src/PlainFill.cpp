// PlainFill.cpp — the default construction of a plain class, planned once
//
// `Point.new(x => 1, y => 2)` on a class of plain `has $.x` attributes is, in
// the end, two values stored under two names. runAttrDefaults (Construct.cpp)
// reaches that through the ancestor walk, the named-argument table, the BUILD
// question per level, the store key per attribute and the checks a typed,
// defaulted, `@`/`%` or trait-carrying attribute needs: about 2,000
// instructions an attribute. Everything in that list but the argument values
// is a property of the class, so it is worked out once (buildPlan) and a
// construction walks the plan's slots (plainFillRun). A class or an argument
// the plan does not cover takes runAttrDefaults as before, and
// RAKUPP_ATTR_LAYOUT_CHECK keeps every construction there.
#include "AttrLayout.h"
#include "BuiltinsParts.h"
#include "Construct.h"
#include "PlainFill.h"
#include "PlainValue.h"

#include <atomic>
#include <mutex>

namespace rakupp {

extern std::atomic<uint64_t> g_symbolGen;   // Interpreter.cpp: moves on every structural symbol change

bool PlainFill::same(const PlainFill& o) const {
    if (ok != o.ok || fills != o.fills || noHooks != o.noHooks || turns != o.turns || lid != o.lid || slots.size() != o.slots.size()) return false;
    for (size_t i = 0; i < slots.size(); i++) {
        const Slot& a = slots[i];
        const Slot& b = o.slots[i];
        if (a.key != b.key || a.name != b.name || a.buildable != b.buildable || a.takesArg != b.takesArg || a.kind != b.kind || a.elem != b.elem || a.hasDefault != b.hasDefault || a.turn != b.turn ||
            a.dflt.t != b.dflt.t || !a.dflt.sameRep(b.dflt) || (a.dflt.t == VT::Num && a.dflt.n != b.dflt.n))
            return false;
    }
    return true;
}

// A default the fill stores without evaluating anything: none (the attribute
// starts as Any), or an Int or Num literal. Any other default is evaluated in
// the class's scope with `self` bound, which is runAttrDefaults' to do.
// …and for a typed attribute (`kind`): its type object, or a literal of that type.
Value unsetCallable(const ClassAttr& a);   // (Construct.cpp)
static Value noDefault(const ClassAttr& at, char kind) {
    if (at.sigil == '&') return unsetCallable(at);
    return kind == 's' ? Value::str("") : kind == 'n' ? Value::number(0) : kind ? Value::typeObj(at.type) : Value::any();
}
static bool literalDefault(const ClassAttr& at, char kind, Value& out) {
    if (at.hasDefVal) {
        if (!plainStoredValue(at.defVal) || at.defVal.t == VT::Object) return false;
        out = at.defVal;
    }
    else if (!at.def) out = noDefault(at, kind);
    else if (at.def->kind == NK::IntLit) out = Value::integer(static_cast<const IntLit*>(at.def)->v);
    else if (at.def->kind == NK::NumLit && !static_cast<const NumLit*>(at.def)->isRat && !static_cast<const NumLit*>(at.def)->imaginary)
        out = Value::number(static_cast<const NumLit*>(at.def)->v);
    else if (at.def->kind == NK::BoolLit) out = Value::boolean(static_cast<const BoolLit*>(at.def)->v);
    else if (at.def->kind == NK::StrLit && !static_cast<const StrLit*>(at.def)->wordQuote) out = Value::str(static_cast<const StrLit*>(at.def)->v);
    else if (at.def->kind == NK::InterpStr) {   // "…" with nothing in it to interpolate
        std::string text;
        for (auto& part : static_cast<const InterpStr*>(at.def)->parts) {
            if (!part || part->kind != NK::StrLit) return false;
            text += static_cast<const StrLit*>(part.get())->v;
        }
        out = Value::str(std::move(text));
    }
    else return false;
    if (kind && (at.hasDefVal || at.def) && !plainFillKindIs(kind, out)) return false;
    out.readonly = out.immutableBind = false;
    return true;
}

// An element type that is a name and nothing more, and no parameter of a role
// the class composes (roleTypeIn)
static bool plainElemType(const ClassInfo* ci, const std::string& t) {
    if (!nominalDeclType(t) || t.find_first_of("[(,") != std::string::npos) return false;
    for (const ClassInfo* c = ci; c; c = c->parent.get())
        for (auto& b : c->roleParamBindings) if (b.first == t) return false;
    return true;
}

static PlainFill buildPlan(ClassInfo* ci) {
    PlainFill pf;
    // the chain runAttrDefaults walks (attrChainOf), when it is the parent
    // chain alone: a second CLASS parent brings a linearization the plan leaves alone
    ClassInfo* buf[8];
    size_t n = 0;
    for (ClassInfo* c = ci; c; c = c->parent.get()) {
        if (n == 8) return pf;
        buf[n++] = c;
        for (auto& p : c->extraParents) if (p && !p->isRole) return pf;
    }
    bool hooks = ci->hasPopulate || ci->roleCtorHooks || ci->findMethod("BUILD") || ci->findMethod("TWEAK");
    for (ClassInfo* c = ci; c && !hooks; c = c->parent.get()) {   // (maybeRegisterDestroy's walk)
        hooks = c->methods.count("DESTROY") != 0;
        for (auto& p : c->extraParents) if (p && p->methods.count("DESTROY")) hooks = true;
    }
    pf.noHooks = !hooks;
    bool kernels = true;
    const std::vector<ClassInfo*> spill;
    const AttrChainView chain{buf, &spill, n};
    std::vector<std::pair<size_t, size_t>> order;   // as the walk stores
    eachAttrLevel(chain, [&](size_t i, size_t at) { order.push_back({i, at}); });
    for (auto& [lvlIx, turnIx] : order) {
        ClassInfo* lvl = buf[lvlIx];
        const bool ownBuild = attrLevelOwnsBuild(chain, lvlIx);
        for (auto& at : lvl->attrs) {
            PlainFill::Slot s;
            s.kind = at.type == "Int" ? 'I' : at.type == "Num" ? 'N' : at.type == "Str" ? 'S' : at.type == "Bool" ? 'B'
                   : at.type == "str" ? 's' : at.type == "num" ? 'n' : 0;
            // an `@` or `%` with no default starts as a container of its own (a
            // native element type has widths, a parameterized one or a role's
            // parameter is resolved per object: the walk's)
            const bool list = (at.sigil == '@' || at.sigil == '%') && !at.def && !at.hasDefVal &&
                              (at.type.empty() || plainElemType(ci, at.type));
            if (list) { s.kind = at.sigil; s.elem = at.type; s.at = std::make_shared<const ClassAttr>(at); }
            if (s.kind == 's' || s.kind == 'n' || (list && !at.type.empty())) kernels = false;
            if ((at.sigil != '$' && !list) || (!at.type.empty() && !s.kind) || !at.containerIs.empty() || at.defaultTrait || at.shape ||
                at.where || !at.doesRoles.empty() || at.buildFn.t == VT::Code || at.containerProto.t == VT::Object ||
                at.required || at.defConstraint || at.coerce || at.objKeyed || at.inlined ||
                (!list && !literalDefault(at, s.kind, s.dflt)))
                return pf;
            // one attribute of a name on the chain: a name declared twice is
            // two slots a named argument may both fill
            for (auto& have : pf.slots) if (have.name == at.name) return pf;
            std::string keyBuf;
            s.key = attrStoreKey(chain, lvlIx, at, keyBuf);
            s.hash = ValueHash::keyHash(s.key);
            s.name = at.name;
            s.turn = buf[turnIx];
            s.hasDefault = at.hasDefVal || at.def;
            if (!list) s.seed = noDefault(at, s.kind);
            if (s.hasDefault) s.at = std::make_shared<const ClassAttr>(at);
            s.buildable = (at.pub || at.built) && !at.notBuilt;
            s.takesArg = s.buildable && !ownBuild;
            pf.slots.push_back(std::move(s));
        }
    }
    pf.fills = pf.slots.size() <= 16;
    pf.ok = pf.fills && kernels;
    // the objects it fills take the layout without a check of their own
    if (pf.fills && !pf.slots.empty()) {
        const AttrLayout* l = attrLayoutNow(ci, chain);
        bool same = l->keys.size() == pf.slots.size();
        for (size_t i = 0; same && i < pf.slots.size(); i++) same = l->keys[i] == pf.slots[i].key;
        if (same) pf.lid = l->id;
    }
    return pf;
}

bool readableAttrNames(ClassInfo* ci, std::vector<std::string>& names) {
    ClassInfo* buf[8];
    size_t n = 0;
    if (!ci || !ci->decl || ci->isRole || ci->awaitingCompose) return false;
    for (ClassInfo* c = ci; c; c = c->parent.get()) {
        if (n == 8 || !c->repr.empty() || !c->nativeParent.empty()) return false;
        buf[n++] = c;
        for (auto& p : c->extraParents) if (p && !p->isRole) return false;
    }
    const std::vector<ClassInfo*> spill;
    const AttrChainView chain{buf, &spill, n};
    for (size_t i = 0; i < n; i++)
        for (auto& at : buf[i]->attrs) {
            std::string keyBuf;
            if (attrStoreKey(chain, i, at, keyBuf) != at.name) return false;
            for (auto& have : names) if (have == at.name) return false;
            names.push_back(at.name);
        }
    return true;
}

const PlainFill* plainFillPlan(ClassInfo& ci) {
    const uint64_t key = g_symbolGen.load(std::memory_order_relaxed) + 1;
    const PlainFill* have = ci.plainFill.get();
    if (have && ci.plainFillKey.get() == key) return have;
    // A plan is kept for as long as the class has not changed: a generation
    // moves for every class, role or subset declared anywhere. One it replaces
    // stays the class's until the class goes (another thread may be walking it).
    static std::mutex mu;
    PlainFill now = buildPlan(&ci);
    now.turns = attrsTakeTurns(&ci);
    std::lock_guard<std::mutex> lk(mu);
    have = ci.plainFill.get();
    if (!have || !have->same(now)) {
        auto made = std::make_shared<const PlainFill>(std::move(now));
        have = made.get();
        ci.plainFillOwned.push_back(std::move(made));
        ci.plainFill = have;
    }
    ci.plainFillKey = key;   // (after the plan: a reader of this key finds that plan or a later one)
    return have;
}

bool plainFillGiven(const PlainFill& pf, ClassInfo& ci, const ValueList& args, const Value* (&given)[16]) {
    if (!pf.fills || RAKUPP_UNLIKELY(g_attrLayoutCheck != nullptr)) return false;
    const size_t ns = pf.slots.size();
    for (size_t i = 0; i < ns; i++) given[i] = nullptr;
    for (auto& a : args) {   // each a named Pair (the caller's test); a name given twice keeps the last
        const Value* pv = a.pairVal();
        if (!pv) return false;
        const std::string_view name = a.s;
        size_t i = 0;
        while (i < ns && pf.slots[i].name != name) i++;
        // a container is filled by the assignment it is, below, from a plain
        // Array or Hash (anything else, a lazy list say, is the walk's)
        if (i < ns && pf.slots[i].takesArg && (pf.slots[i].kind == '%' || pf.slots[i].kind == '@')) {
            if (pv->t != (pf.slots[i].kind == '%' ? VT::Hash : VT::Array) || !pv->hashKind.empty() || pv->x_ ||
                !pv->enumName().empty() || pv->isList)
                return false;
            given[i] = pv;
            continue;
        }
        if (!plainStoredValue(*pv)) return false;
        if (i < ns && pf.slots[i].takesArg) {
            if (pf.slots[i].kind && !plainFillKindIs(pf.slots[i].kind, *pv)) return false;   // (the check, and what it says, are the walk's)
            given[i] = pv;
            continue;
        }
        if (i < ns && pf.slots[i].buildable) continue;   // its class has a BUILD: the default stands
        // no attribute of the chain takes the name: one reached another way
        // (through a role, a second parent) is runAttrDefaults' last pass
        const ClassAttr* other = ci.findAttr(name);
        if (other && (other->pub || other->built) && !other->notBuilt) return false;
    }
    return true;
}

void plainFillSeed(const PlainFill& pf, ObjectData& od) {
    const size_t ns = pf.slots.size();
    od.attrs.reserve(ns);
    for (const PlainFill::Slot& s : pf.slots)
        od.attrs.addFresh(s.key, s.hash, s.kind == '@' || s.kind == '%' ? rtTypedDefault(s.elem.c_str(), s.kind) : s.seed);
    od.attrs.adoptLayoutFilled(pf.lid, ns);
}

void plainFillTurn(Interpreter& I, const PlainFill& pf, ObjectData& od, ClassInfo& ci, const ClassInfo* turn, const Value* const (&given)[16]) {
    // (every default here is a literal, so the order within the class is not seen)
    for (size_t i = 0; i < pf.slots.size(); i++) {
        const PlainFill::Slot& s = pf.slots[i];
        if (s.turn != turn || !(given[i] || s.hasDefault)) continue;
        Value& slot = od.attrs.slotAt(i);   // (stored in the plan's order: plainFillSeed)
        if (given[i]) slot = s.kind == '@' || s.kind == '%' ? fillContainer(I, *given[i], *s.at, &ci) : *given[i];
        else if (!attrWritten(od, slot, *s.at)) slot = s.dflt;
        else continue;
        slot.readonly = slot.immutableBind = false;
    }
}

bool plainFillRun(Interpreter& I, const PlainFill& pf, ObjectData& od, ClassInfo& ci, const ValueList& args) {
    const Value* given[16];
    if (!plainFillGiven(pf, ci, args, given)) return false;
    const size_t ns = pf.slots.size();
    od.attrs.reserve(ns);
    for (size_t i = 0; i < ns; i++) {
        const PlainFill::Slot& s = pf.slots[i];
        const bool list = s.kind == '@' || s.kind == '%';
        Value v = given[i] ? (list ? fillContainer(I, *given[i], *s.at, &ci) : *given[i]) : list ? rtTypedDefault(s.elem.c_str(), s.kind) : s.dflt;
        v.readonly = v.immutableBind = false;
        od.attrs.addFresh(s.key, s.hash, std::move(v));
    }
    od.attrs.adoptLayoutFilled(pf.lid, ns);
    return true;
}

std::vector<ClassInfo*> c3Linearize(ClassInfo* c, bool& ok);   // InterpreterCalls.cpp

static bool isMultiGroup(const Value* v) {
    return v && v->t == VT::Code && v->code() && v->code()->ci().isMultiDispatcher;
}

// The `new` a class has itself or through a role it does
static Value* ownNew(ClassInfo* c) {
    auto it = c->methods.find("new");
    if (it != c->methods.end()) return &it->second;
    if (c->parent && c->parent->isRole) if (Value* r = c->parent->findMethod("new")) return r;
    for (auto& p : c->extraParents) if (p && p->isRole) if (Value* r = p->findMethod("new")) return r;
    return nullptr;
}

ClassInfo* nextNewGroup(ClassInfo* from, Value*& group) {
    bool ok = true;
    std::vector<ClassInfo*> lin = c3Linearize(from, ok);
    size_t at = 0;
    while (at < lin.size() && ownNew(lin[at]) != group) at++;
    group = nullptr;
    if (at == lin.size()) return nullptr;
    // the ancestors of the class that has the group, not of `from`: a group
    // carries what its own class inherits, and a second parent's is not asked
    if (at > 0) lin = c3Linearize(lin[at], ok);
    for (size_t i = 1; i < lin.size(); i++) {
        Value* g = ownNew(lin[i]);
        if (!isMultiGroup(g)) continue;
        bool inherited = false;   // (a group of submethods is not)
        for (auto& c : g->code()->cold().candidates)
            if (c.code() && !c.code()->ci().isSubmethod) { inherited = true; break; }
        if (inherited) { group = g; return lin[i]; }
    }
    return nullptr;
}

// Whether a candidate requires a positional argument. What scoreCandidate
// counts as required is: not named, not a slurpy, not the invocant, with no
// default and no `?`.
static bool requiresPositional(const Value& cand) {
    if (cand.t != VT::Code || !cand.code() || !cand.code()->ci().params) return false;
    const auto& ci = cand.code()->ci();
    if (ci.isProto || ci.isProtoBody || ci.subAsMethod) return false;   // (a sub's first positional is the invocant)
    for (auto& p : *ci.params)
        if (!p.named && !p.slurpy && !p.invocant && !p.optional && !p.defaultVal) return true;
    return false;
}

bool newNeedsPositional(ClassInfo& ci) {
    Value* group = ci.findMethod("new");
    if (!isMultiGroup(group)) return false;
    for (ClassInfo* at = &ci; group; at = nextNewGroup(at, group)) {
        if (!group->code()->cold().wrappers.empty()) return false;
        for (auto& c : group->code()->cold().candidates) if (!requiresPositional(c)) return false;
    }
    return true;
}

Value* Interpreter::newTakenBy(ClassInfo*& at, const ValueList& args, bool& refused) {
    Value* group = at->findMethod("new");
    if (!isMultiGroup(group)) return group;
    while (group) {
        bool hasProto = false;
        for (auto& cand : group->code()->cold().candidates) {
            if (cand.code() && cand.code()->ci().isProto) { hasProto = true; continue; }
            if (scoreCandidate(cand, args) >= 0) return group;
        }
        // A class that writes its own `proto method new(|)` REPLACES the
        // default constructor: with no candidate matching, the call is an
        // error, not a default construction. (Without a proto the multis
        // only ADD to Mu.new, which still takes named attributes.)
        if (hasProto) { refused = true; return group; }
        at = nextNewGroup(at, group);
    }
    return nullptr;
}

std::optional<Value> Interpreter::newPastWrappers(const Value& group, const Value& inv, const ValueList& args, const std::vector<ExprPtr>* rwArgs) {
    ClassInfo* at = inv.t == VT::Object && inv.obj() ? inv.obj()->cls.get() : nullptr;
    if (!at && inv.t == VT::Type)
        if (auto it = classes_.find(inv.s); it != classes_.end()) at = it->second.get();
    Value* own = at ? at->findMethod("new") : nullptr;
    if (!own || own->code() != group.code()) return std::nullopt;   // (the group called by hand, on something else)
    bool refused = false;
    Value* by = newTakenBy(at, args, refused);
    if (by == own || refused) return std::nullopt;
    if (by) return invokeMethodChain("new", at, inv, args, rwArgs, nullptr, nullptr, /*skipWrappers=*/true);
    return methodCall(inv, "new", args, rwArgs, /*skipOwn=*/true);
}

bool constructsAsMu(const std::string& n) {
    return n == "Any" || n == "Mu" || n == "Cool" || n == "Str" || n == "Exception" ||
           n.compare(0, 3, "X::") == 0 || n.compare(0, 4, "CX::") == 0;
}

bool Interpreter::muNewBlesses(ClassInfo& ci, const ValueList& args) {
    const std::string* slot = nullptr;
    std::string slotBuf;   // (an accessor named `bless` is one too, and refuses the type object)
    if (!ci.findMethodForCall("bless", langRev_ < 2) && !ci.findAccessorAttr("bless", slot, slotBuf)) return false;
    if (typeOrSubsetMatches(Value::typeObj(ci.name), "Rational")) return false;   // (its `new` makes the ratio)
    for (auto& a : args) if (!(a.t == VT::Pair && a.namedArg)) return false;
    for (ClassInfo* c = &ci; c; c = c->parent.get())
        if (!c->nativeParent.empty()) return constructsAsMu(c->nativeParent);
    return true;
}

Value Interpreter::buildAll(const Value& obj, const Value& named) {
    ValueList args;
    for (auto& kv : *named.hash()) {
        Value p = Value::pair(kv.first, kv.second);
        p.namedArg = true;
        args.push_back(std::move(p));
    }
    const std::shared_ptr<ClassInfo> ci = obj.obj()->cls;
    std::string nb;
    for (ClassInfo* c = ci.get(); c && nb.empty(); c = c->parent.get()) nb = c->nativeParent;
    // a BUILD or TWEAK that fails makes the Failure the answer, as it does `.new`'s
    ExecContext& t = tctx();
    t.ctorCatchDepth++;
    struct G { ExecContext& t; ~G() { t.ctorCatchDepth--; } } g{t};
    try { return constructDefault(ci, args, nb, obj.objS()); }
    catch (BuildFailureEx& bf) { return bf.failure; }
}

}  // namespace rakupp
