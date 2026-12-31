// SiteCache.cpp — per-site facts about the classes that reach a node, and the
// lanes that read them
#include "BuiltinsParts.h"
#include "InterpreterParts.h"
#include "SiteCache.h"
#include "AttrLayout.h"

#include <unordered_set>

namespace rakupp {

extern std::atomic<uint64_t> g_symbolGen;   // Interpreter.cpp: moves on every structural symbol change

// ---------------------------------------------------------------------------
// `$!x` and `$.x` read in a method body (eval's VarExpr arm).
//
// evalVarExpr's attribute arm asks, for every read: is `self` an object, is
// its class a C struct, does a method of the name exist (`$.x` is `self.x`),
// has the attribute a sigil twin, does another class of the chain declare the
// name too (attrSlotFor) — and then hashes the name to find the slot. For a
// `$` attribute of a class with no native representation whose chain declares
// the name once, and, for `$.x`, has no method of the name, the answers are
// "no" each time and the read is the slot under the bare name. Those two facts
// are kept per class at the node; the hash of the name with them.
//
// Anything else — no `self`, a self that is not an object, a class that
// fails either test, a slot the object does not have — is evalVarExpr's.
// ---------------------------------------------------------------------------
static signed char attrLaneShape(const VarExpr* ve) {
    const std::string& n = ve->name;
    if (ve->pkgSymbol || ve->viaPseudoPkg || ve->padSlot >= 0 || n.size() < 3 || n[0] != '$' ||
        (n[1] != '!' && n[1] != '.') || !ve->attrTwin.empty() || ve->attrBare.empty() ||
        n.compare(1, std::string::npos, "!anon") == 0)
        return 0;
    return n[1] == '!' ? 1 : 2;
}

bool Interpreter::attrReadLane(const VarExpr* ve, ExecContext& tc, Value& out) {
    signed char lane = ve->attrLane;
    if (lane <= 0) {
        if (lane == 0) return false;
        ve->attrLane = lane = attrLaneShape(ve);
        if (!lane) return false;
    }
    Value* selfp = tc.cur->findSelf();
    if (!selfp || selfp->t != VT::Object) return false;
    ObjectData* od = selfp->obj();
    ClassInfo* ci = od ? od->cls.get() : nullptr;
    if (!ci) return false;
    const uint64_t gen = g_symbolGen.load(std::memory_order_relaxed) + 1;
    SiteEntry* e = ve->attrSite.find(ci, ci->serial);
    uint64_t okFact = 0, hash = 0;
    if (!e || !SiteCache::read(*e, gen, okFact, hash)) {
        if (!e && !(e = ve->attrSite.add(ci, ci->serial))) return false;
        const std::string& an = ve->attrBare;
        bool ok = ci->repr.empty();
        if (ok && lane == 1) ok = attrsShadowed(ci) == 0;   // the bare name is the slot's key, whatever routine asks
        if (ok && lane == 2)     // no method of the name: `$.x` is the attribute's own accessor
            for (ClassInfo* c = ci; c && ok; c = c->parent.get()) ok = !c->methods.count(an);
        SiteCache::publish(*e, gen, okFact = ok ? 1 : 0, hash = ValueHash::keyHash(an));
    }
    if (!okFact) return false;
    Value* slot = attrSlotAt(od->attrs, ci, ve->attrBare, hash, ve->attrSlot);
    if (!slot) return false;
    {
        ParStripe rs(*this, slot);   // torn-copy contract, as evalVarExpr reads it
        raceAttr(od, slot, RaceAcc::Read);
        out = *slot;
    }
    // `$.a` is `$(self.a)`, and `$!a` the Scalar itself: an item
    if (ve->name[0] == '$' && (out.t == VT::Array || out.t == VT::Hash || out.t == VT::Range) && out.hashKind != "Proxy") out.itemized = true;
    return true;
}

extern std::atomic<int> g_attrInitWatchers;                    // InterpreterOperators.cpp
void noteAttrInit(const ObjectData* od, const Value* slot);

// An attribute a site found, as a fact that outlives a class's attribute list
// growing (makeTypedEx and the MOP append to it without a new generation):
// the class that declares it and its index there, plus one (0: none).
static uint64_t attrFact(const ClassInfo* lvl, const ClassAttr* at) {
    return (uint64_t)(at - lvl->attrs.data()) + 1;
}
static const ClassAttr* attrOfFact(uint64_t lvl, uint64_t ix) {
    const ClassInfo* c = (const ClassInfo*)(uintptr_t)lvl;
    return c && ix && ix <= c->attrs.size() ? &c->attrs[ix - 1] : nullptr;
}

// `$!x` as an assignment target (lvalue()'s object arm, InterpreterCore.cpp):
// the first attribute of the name on the class chain, which the assignment
// checks against, is found once per class, and the slot through the layout.
// Only where the bare name is the slot's key (attrReadLane's lane 1), and only
// once the slot exists: the general path makes it.
Value* Interpreter::selfAttrLvalueLane(const VarExpr* ve, Value& self, bool asInvocant) {
    signed char lane = ve->attrLane;
    if (lane < 0) ve->attrLane = lane = attrLaneShape(ve);
    ObjectData* od = self.obj();
    ClassInfo* ci = od ? od->cls.get() : nullptr;
    if (lane != 1 || !ci) return nullptr;
    const uint64_t gen = g_symbolGen.load(std::memory_order_relaxed) + 1;
    SiteEntry* e = ve->attrLvSite.find(ci, ci->serial);
    uint64_t lvl = 0, ix = 0;
    if (!e || !SiteCache::read(*e, gen, lvl, ix)) {
        if (!e && !(e = ve->attrLvSite.add(ci, ci->serial))) return nullptr;
        const ClassAttr* found = nullptr;
        ClassInfo* owner = nullptr;
        for (ClassInfo* c = ci; c && !found; c = c->parent.get())
            for (auto& at : c->attrs)
                if (at.name == ve->attrBare) { found = &at; owner = c; break; }
        const bool ok = found && found->sigil == '$' && ci->repr.empty() && attrsShadowed(ci) == 0;
        lvl = ok ? (uint64_t)(uintptr_t)owner : 0;
        ix = ok ? attrFact(owner, found) : 0;
        SiteCache::publish(*e, gen, lvl, ix);
    }
    const ClassAttr* at = attrOfFact(lvl, ix);
    if (!at) return nullptr;
    Value* slot = attrSlotAt(od->attrs, ci, ve->attrBare, 0, ve->attrSlot);
    if (!slot) return nullptr;
    ExecContext& tcx = tctx();   // (what the general path records: the attribute, its type, its `where`)
    tcx.lastLvalueAttrType.clear();
    if (nominalDeclType(at->type) || isNativeTypeName(at->type)) tcx.lastLvalueAttrType = at->type;
    tcx.lastLvalueAttrWhere = at->where; tcx.lastLvalueAttrDefault = at->defaultTrait; tcx.lastLvalueAttrCls = ci;
    tcx.lastLvalueAttr = at;
    if (!asInvocant && g_attrInitWatchers.load(std::memory_order_relaxed)) noteAttrInit(od, slot);
    return raceNoteAttr(slot, od);
}

// `$obj.name = V`, where `.name` is the accessor of a public `is rw` `$`
// attribute kept under its own name, with no type, `where`, default or trait
// for the value to meet: the facts rk_cnp_attrset asks (Cnp.cpp), per class.
// The caller has ruled out arguments, `.^`, `».`, `!`, a computed or a
// qualified name.
Value* Interpreter::attrLvalueLane(const MethodCall* mc, Value& base) {
    ObjectData* od = base.obj();
    ClassInfo* ci = od ? od->cls.get() : nullptr;
    if (!ci) return nullptr;
    const uint64_t gen = g_symbolGen.load(std::memory_order_relaxed) + 1;
    SiteEntry* e = mc->lvSite.find(ci, ci->serial);
    uint64_t lvl = 0, ix = 0;
    if (!e || !SiteCache::read(*e, gen, lvl, ix)) {
        if (!e && !(e = mc->lvSite.add(ci, ci->serial))) return nullptr;
        const std::string* key = nullptr;
        std::string buf;
        const ClassAttr* plain = plainAccessorAttr(ci, mc->method);
        const ClassAttr* at = plain ? ci->findAccessorAttr(mc->method, key, buf) : nullptr;
        const bool ok = at && at == plain && key && *key == mc->method && at->sigil == '$' && at->pub && at->rw &&
                        at->type.empty() && !at->where && !at->defaultTrait && !at->deprecated && !at->defConstraint &&
                        !at->coerce && at->containerIs.empty() && at->userTraits.empty() && at->doesRoles.empty() &&
                        !ci->findMethod(mc->method) && ci->repr.empty();
        lvl = ix = 0;
        if (ok)
            for (ClassInfo* c = ci; c; c = c->parent.get())
                if (at >= c->attrs.data() && at < c->attrs.data() + c->attrs.size()) { lvl = (uint64_t)(uintptr_t)c; ix = attrFact(c, at); break; }
        SiteCache::publish(*e, gen, lvl, ix);
    }
    const ClassAttr* at = attrOfFact(lvl, ix);
    if (!at) return nullptr;
    Value* slot = attrSlotAt(od->attrs, ci, mc->method, 0, mc->slot);
    if (!slot) return nullptr;
    ExecContext& tcx = tctx();   // (what the general path records for such an attribute)
    tcx.lastLvalueAttrType.clear();
    tcx.lastLvalueAttrWhere = nullptr;
    tcx.lastLvalueAttrDefault = nullptr;
    tcx.lastLvalueAttr = at;
    tcx.lastLvalueAttrCls = ci;
    return raceNoteAttr(slot, od);
}

// ---------------------------------------------------------------------------
// `$obj.name(…)` on an instance of a class (leanMethodCall).
//
// methodCall is one function for every invocant there is: a call on a user
// object passes some sixty tests of the method's name and the invocant's kind
// on its way to methodCallOwn, which looks the name up through the class's
// ancestry, and invokeMethodChain, which asks whether an ancestor or a
// built-in stands behind the method (for `callsame`). None of those answers
// depends on the object, only on its class, the name and the symbol tables:
//
//   1  the name is a public `$` attribute's accessor and nothing else
//      (plainAccessorSlot): the slot, read by a hash made once
//   2  the class's own method, with no ancestor's of the name and no built-in
//      behind it: invokeMethod, as invokeMethodChain's plain arm calls it
//   3  the class's own method otherwise: invokeMethodChain, handed the lookup
//   4  `.defined`, which the general path says is True
//   8  `.isa(T)`, by the class and T (classIsaMemo, ClassLanes.cpp)
//   0  anything methodCall decides some other way
//
// 2 and 3 serve the class's type object too (`self.merge(…)` in a method called
// on the class), where methodCall ends in methodCallOwnType: kSiteOfType says
// that nothing it asks before that takes the name. The other answers are for
// instances, and a type object's call never fills a site with one.
//
// The names methodCall treats after the call (the Seq mark of `.keys` and its
// family) or around it (`new`, `bless`) are 0, as are a native representation,
// a delegated name and a stub. What the tests ask of the CALL is asked at each
// call: a Junction argument autothreads in methodCall, and a language-revision
// switch, a user metaobject or the race detector keep every call there.
// ---------------------------------------------------------------------------
static bool siteLongWayName(const std::string& m) {
    static const std::unordered_set<std::string> names = {
        "new", "bless", "CREATE", "perl", "Stringy", "printf", "sprintf", "kv", "keys", "values", "pairs",
        "antipairs", "invert", "reverse", "rotate", "sort", "unique", "squish", "head", "tail", "skip", "rotor",
        "batch", "toggle", "collate", "repeated"};
    return m.empty() || m[0] == '^' || m[0] == '!' || names.count(m) != 0;
}

// (beside 2 and 3: an owner's address has its low bits clear)
static constexpr uint64_t kSiteOfType = 4;
static bool siteServesType(const ClassInfo* ci, const std::string& m) {
    static constexpr std::string_view kEarlier[] = {"fail", "die", "throw", "rethrow", "resume", "isa", "defined", "parse", "subparse", "parsefile"};
    for (auto n : kEarlier) if (m == n) return false;
    return !ci->isRole && !ci->isGrammar && !isKnownTypeName(ci->name) && !ci->findRule("TOP");
}

// The class a plain type object names: no smiley, parameter, coercion or tag.
ClassInfo* Interpreter::classOfTypeObject(const Value& v) {
    if (v.t != VT::Type || v.i || v.x_.get() || !v.hashKind.empty()) return nullptr;
    auto it = classes_.find(v.s);
    return it == classes_.end() || !it->second || it->second->isRole ? nullptr : it->second.get();
}

void Interpreter::siteMethodFill(const MethodCall* mc, const Value& inv, ClassInfo* ci, SiteEntry& e, uint64_t gen) {
    const std::string& m = mc->method;
    uint64_t a = 0, b = 0;
    if (ci->repr.empty() && !siteLongWayName(m) && ci->name != "PseudoStash" &&
        !(!ci->delegatedNames.empty() && ci->delegatedNames.count(m))) {
        ClassInfo* owner = nullptr;
        if (Value* um = ci->findMethodForCall(m, langRev_ < 2, &owner)) {
            if (um->t == VT::Code && um->code() && !um->code()->ci().isStub) {
                // invokeMethodChain's plain arm: no method of the name above the
                // owner, one line of inheritance, no built-in parent
                bool plain = owner && !hasMultipleInheritance(ci) &&
                             !(owner->parent && owner->parent->findMethod(m));
                for (ClassInfo* c = owner; c && plain; c = c->parent.get()) plain = c->nativeParent.empty();
                a = (plain ? 2 : (3 | (uint64_t)(uintptr_t)owner)) | (siteServesType(ci, m) ? kSiteOfType : 0);
                b = (uint64_t)(uintptr_t)um;
            }
        }
        else if (m == "isa") a = mc->args.size() == 1 && mc->args[0]->kind == NK::NameTerm ? 8 : 0;
        else if (m == "defined" && mc->args.empty() && !inv.obj()->hasBoxed) {
            const Value d = methodCall(inv, m, ValueList{});
            a = d.t == VT::Bool && d.b ? 4 : 0;
        }
        else if (mc->args.empty() && !(m[0] >= 'A' && m[0] <= 'Z')) {
            const ClassAttr* at = ci->findAttr(m);
            if (at && at->sigil == '$' && plainAccessorSlot(inv, m)) { a = 1; b = ValueHash::keyHash(m); }
        }
    }
    SiteCache::publish(e, gen, a, b);
}

// (one body, built twice: `OfType`, for a class's type object, costs a call on
// an object nothing that way)
template <bool OfType>
bool Interpreter::siteMethodCall(MethodCall* mc, const Value& inv, Value& out, ValueList* given) {
    ObjectData* od = OfType ? nullptr : inv.obj();
    ClassInfo* ci = OfType ? classOfTypeObject(inv) : od ? od->cls.get() : nullptr;
    if (!ci || mc->bang) return false;
    const uint64_t gen = g_symbolGen.load(std::memory_order_relaxed) + 1;
    SiteEntry* e = mc->site.find(ci, ci->serial);
    uint64_t a = 0, b = 0;
    if (!e || !SiteCache::read(*e, gen, a, b)) {
        if (OfType && !ci->findMethodForCall(mc->method, langRev_ < 2)) return false;   // (a type object's: its own methods alone)
        if (!e && !(e = mc->site.add(ci, ci->serial))) return false;
        siteMethodFill(mc, inv, ci, *e, gen);
        if (!SiteCache::read(*e, gen, a, b)) return false;
    }
    // (4 and 8 have neither low bit: siteClassAnswer's, below)
    if (!(a & 3) || RAKUPP_UNLIKELY(anyRevSwitch_ || haveCustomHows_.load(std::memory_order_relaxed) || RAKUPP_RACE_ON()))
        return false;
    if (OfType && (!(a & kSiteOfType) || touched(Touch::Ext))) return false;
    if (!OfType && a == 1) {
        if (const Value* slot = attrSlotAt(od->attrs, ci, mc->method, b, mc->slot)) {
            ParStripe rs(*this, slot);   // torn-copy contract
            raceAttr(od, slot, RaceAcc::Read);
            out = *slot;
        }
        else out = Value::any();
        seqMint(out, inv);
        return true;
    }
    ExecContext& t = tctx();
    struct RwInvG { ExecContext& t; Expr* prev; ~RwInvG() { t.rwInvocantExpr = prev; } } rwInvG{t, t.rwInvocantExpr};
    t.rwInvocantExpr = mc->inv.get();
    // (a compiled call's arguments come evaluated, with no expressions behind them: rtSiteMethod)
    ValueList args = given ? std::move(*given) : evalArgs(mc->args);
    const std::vector<ExprPtr>* argx = given ? nullptr : &mc->args;
    bool junction = false;
    for (auto& x : args) if (x.t == VT::Array && isJunction(x)) { junction = true; break; }
    Value* um = (Value*)(uintptr_t)b;
    if (RAKUPP_UNLIKELY(junction)) out = methodCall(inv, mc->method, std::move(args), argx);
    else if ((a & 3) == 2) {
        // (as invokeMethodChain hands it on: the built-in a `callsame` in the body falls back to)
        ExecContext::BuiltinFallback fb{&mc->method, &inv, &args, 0};
        out = invokeMethod(*um, inv, args, argx, /*ownFrame=*/false, /*selfBack=*/nullptr,
                           /*skipWrappers=*/false, /*whereVerified=*/false, &fb);
    }
    else out = invokeMethodChain(mc->method, ci, inv, std::move(args), argx, um,
                                 (ClassInfo*)(uintptr_t)(a & ~uint64_t(7)));
    if (RAKUPP_UNLIKELY(!out.hashKind.empty()) && !junction) {   // (an error tagged to be raised here, as methodCall raises it)
        if (isNoMethod(out)) throwNoMethod(std::move(out));
        if (out.t == VT::Pair && out.hashKind == kThrowTag) throwMarked(std::move(out));
    }
    seqMint(out, inv);
    return true;
}

template bool Interpreter::siteMethodCall<false>(MethodCall*, const Value&, Value&, ValueList*);
template bool Interpreter::siteMethodCall<true>(MethodCall*, const Value&, Value&, ValueList*);

// A method call of natively compiled code (`--exe`) on an object, by the
// interpreter's own site cache (Codegen's codegenSiteCall, codegen/CallSites.cpp).
// Compiled code has no node to keep a site on, so each call site makes one,
// once: the method's name and as many stand-in arguments as it passes, which
// siteMethodFill reads by count and nothing evaluates (the arguments come
// evaluated). Through methodCall's general path an accessor cost compiled code
// three times the interpreter's instructions. Everything but an instance takes
// the general path, as before.
MethodCall* rtSiteNode(const char* name, size_t nargs) {
    auto* mc = new MethodCall;   // (one per call site, for the program's life)
    mc->method = name;
    for (size_t i = 0; i < nargs; i++) mc->args.push_back(std::make_unique<IntLit>(0));
    return mc;
}
Value rtSiteMethod(Interpreter& I, MethodCall* site, const Value& inv, ValueList args) {
    if (inv.t == VT::Object) {
        Value r;
        if (site->args.size() == args.size() && I.siteMethodCall<false>(site, inv, r, &args)) return r;
    }
    return rtCallMethod(I, inv, site->method, std::move(args));
}

// What a class answers for its instances, 4 and 8: asked before siteMethodCall,
// and after it has filled the site and left it. A function of its own, called
// only for a `.defined` or an `.isa` (leanMethodCall): written inside siteMethodCall its
// temporaries cost every method call 48 instructions, because the compiler
// then stopped inlining the Value copies there.
bool Interpreter::siteClassAnswer(MethodCall* mc, const Value& inv, Value& out) {
    ClassInfo* ci = inv.obj() ? inv.obj()->cls.get() : nullptr;
    SiteEntry* e = ci && !mc->bang ? mc->site.find(ci, ci->serial) : nullptr;
    uint64_t a = 0, b = 0;
    if (!e || !SiteCache::read(*e, g_symbolGen.load(std::memory_order_relaxed) + 1, a, b) || (a != 4 && a != 8) ||
        anyRevSwitch_ || haveCustomHows_.load(std::memory_order_relaxed) || RAKUPP_RACE_ON())
        return false;
    if (a == 4) { out = Value::boolean(true); return true; }
    if (const Value* bound = boundTypeTerm(static_cast<const NameTerm*>(mc->args[0].get())); bound && classIsaMemo(inv, *bound, out)) return true;
    const Value type = eval(mc->args[0].get());
    if (!classIsaMemo(inv, type, out)) out = methodCall(inv, mc->method, ValueList{type}, &mc->args);
    return true;
}

// `so X` and `not X` (Call::specialName 2 and 3), while no scope has bound a
// routine of either name: X's truth, as the built-ins answer it. What they
// treat otherwise is handed to them, evaluated: a WhateverCode, which curries,
// and an operand a user `prefix:<so>` may take.
Value Interpreter::soNotLane(Call* c) {
    Value v = eval(c->args[0].get());
    if (v.t == VT::Hash && v.hashKind == "Proxy" && v.hash()) v = deproxy(v);
    if (RAKUPP_UNLIKELY(v.t == VT::Whatever || v.t == VT::Code || userPrefixBound(c->name)))
        if (const Value* b = builtinRef(c->name)) return callCallable(*b, ValueList{std::move(v)});
    return Value::boolean(boolify(v) == (c->specialName == 2));
}

}  // namespace rakupp
