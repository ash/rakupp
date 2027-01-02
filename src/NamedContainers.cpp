// NamedContainers.cpp — the container an expression names
//
// `$_ = 9 for @g[0]` writes @g[0]: what a reader binds is the container each
// item of its source lives in, however the item is reached. A `for` used to
// recognise the containers of a few shapes of source (`@a`, `$x, $y`, a slice
// of a variable) and walk a copy of any other, so the write was lost without
// a word.
//
// The question is asked in one place, namedContainer: an element, a nested
// one, an attribute, what an `is rw` routine answers, the operand a condition
// picks. It evaluates the expression as eval() would, once, and says which
// container holds the value: a cell, or a Proxy of the engine's own over the
// place. Nothing is made by asking: a place that is not there yet comes to be
// when something is stored into it.
//
// Three answers: the container (Found), a value that has none (None: a store
// through `$_` dies, as in Rakudo), or not known here (Unknown: a method whose
// answer this cannot tell from a copy; the reader takes the value as before).
#include "InterpreterParts.h"
#include "BuiltinsShared.h"
#include "HeldPlaces.h"
#include "BindPlan.h"
#include <algorithm>
#include <atomic>
#include <mutex>

namespace rakupp {

static const std::string kWhole = "\x01whole";
bool wholeProxy(const Value& v) { return v.t == VT::Hash && v.hashKind == proxyKind() && v.hash() && v.hash()->count(kWhole); }

namespace {
bool isProxy(const Value& v) { return v.t == VT::Hash && v.hashKind == proxyKind() && v.hash(); }
bool realArray(const Value& v) { return v.t == VT::Array && v.arr() && !v.isList; }
bool unset(const Value& v) { return v.t == VT::Any || v.t == VT::Nil || (v.t == VT::Type && (v.s == "Any" || v.s == "Mu")); }
Value fixedValue(Value v) { v.readonly = v.immutableBind = true; return v; }

// The assignment `TARGET = $v`, run in a scope that holds what TARGET reads:
// a store through one of the Proxies below is the interpreter's own
// assignment, so it checks, converts and refuses as that does.
struct HeldAssign {
    Assign a;
    std::shared_ptr<Env> scope;
    Value in(Interpreter& I, Expr* e, const Value* v) {
        auto env = std::make_shared<Env>();
        env->parent = scope ? scope : I.tctx().cur;
        for (auto& [n, held] : vars) env->define(n, held);
        if (v) env->define("$\x01v", *v);
        struct CurG { ExecContext& t; std::shared_ptr<Env> was; ~CurG() { t.cur = std::move(was); } } g{I.tctx(), I.tctx().cur};
        I.tctx().cur = std::move(env);
        return I.eval(e);
    }
    void run(Interpreter& I, const Value& v) { in(I, &a, &v); }
    Value read(Interpreter& I) { return in(I, a.target.get(), nullptr); }
    std::vector<std::pair<std::string, Value>> vars;
    explicit HeldAssign(ExprPtr target) {
        a.op = "=";
        a.target = std::move(target);
        a.value = std::make_unique<VarExpr>("$\x01v");
    }
};
template <class Get, class Put> Value placeProxy(Get get, Put put) {
    Value proxy = Value::makeHash(); proxy.hashKind = proxyKind();
    slotProxyPair(proxy,
        [get](Interpreter& I, ValueList&) -> Value { return I.deproxy(get(I)); },
        [put](Interpreter& I, ValueList& sa) -> Value {
            Value v = sa.empty() ? Value::any() : sa[0];
            put(I, v);
            return v;
        });
    return proxy;
}

// An Array or a Hash, which is its own container: a store fills it
template <class Get> Value filledProxy(Get read, char sigil, const std::string& name) {
    Value p = placeProxy(read, [read, sigil, name](Interpreter& I, const Value& v) {
        Value held = read(I), from = v;
        if (sigil == '@') I.arrayStore(held, from, true, from.itemized, name);
        else I.hashStore(held, from, true, name);
    });
    (*p.hash())[kWhole] = Value::boolean(true);
    return p;
}
// …and what a `$_` bound to it is: the Array, which `$_ = 5` cannot replace
Value wholeTopic(Value held, Env* scope) {
    held.readonly = held.immutableBind = true;
    scope->x().topicBindsArray = true;
    return held;
}
// An attribute's container that is read by the attribute's name, for as long
// as something holds it. `$!y := …` gives the attribute another container,
// and this one has to stay what it was: shareNamedAttr looks it up here.
struct NamedAttrUse {
    const void* obj;
    std::string name;
    ValueHash* proxy = nullptr;
    static std::mutex& lock() { static std::mutex m; return m; }
    static std::vector<NamedAttrUse*>& live() { static auto* const v = new std::vector<NamedAttrUse*>; return *v; }
    static std::atomic<size_t>& count() { static std::atomic<size_t> n{0}; return n; }
    NamedAttrUse(const void* o, std::string n) : obj(o), name(std::move(n)) {
        std::lock_guard<std::mutex> g(lock());
        live().push_back(this);
        count()++;
    }
    ~NamedAttrUse() {
        std::lock_guard<std::mutex> g(lock());
        auto& v = live();
        v.erase(std::remove(v.begin(), v.end(), this), v.end());
        count()--;
    }
    NamedAttrUse(const NamedAttrUse&) = delete;
    NamedAttrUse& operator=(const NamedAttrUse&) = delete;
};

// A variable by its name, where it has no cell to share (`$!y`, `$*d`, an
// `@a` or a `%h` whole, a parameter linked to its argument)
Value nameProxy(Interpreter& I, const std::string& name) {
    const std::shared_ptr<Env> scope = I.tctx().cur;
    Interpreter::escapeName(scope.get(), name);
    std::shared_ptr<NamedAttrUse> use;
    if (name.size() > 2 && name[0] == '$' && name[1] == '!')
        if (const Value* self = scope->findSelf(); self && self->t == VT::Object && self->obj())
            use = std::make_shared<NamedAttrUse>(self->obj(), name);
    auto read = [scope, use, ve = std::make_shared<VarExpr>(name)](Interpreter& I) -> Value {
        struct CurG { ExecContext& t; std::shared_ptr<Env> was; ~CurG() { t.cur = std::move(was); } } g{I.tctx(), I.tctx().cur};
        I.tctx().cur = scope;
        return I.eval(ve.get());
    };
    if (name[0] != '$')
        return filledProxy(read, name[0], name);
    auto st = std::make_shared<HeldAssign>(std::make_unique<VarExpr>(name));
    st->scope = scope;
    Value p = placeProxy(read, [st](Interpreter& I, const Value& v) { st->run(I, v); });
    if (use) use->proxy = p.hash();
    return p;
}
// `$o.y`, `$.y` of an attribute that is written through its accessor
Value accessorProxy(const Value& obj, const std::string& name) {
    auto mc = std::make_unique<MethodCall>();
    mc->inv = std::make_unique<VarExpr>("$\x01o");
    mc->method = name;
    auto st = std::make_shared<HeldAssign>(std::move(mc));
    st->vars.emplace_back("$\x01o", obj);
    return placeProxy(
        [obj, name](Interpreter& I) -> Value { return I.methodCall(obj, name, ValueList{}); },
        [st](Interpreter& I, const Value& v) { st->run(I, v); });
}
// An element that has no slot of its own to name: of a SetHash, of an object
// with an AT-KEY, past a typed array's end, or of a container that is not
// there yet (`%h<b><c>`: `home` is then the place it would be made in).
Value elementProxy(Value base, Value home, Value key, bool isHash, std::string name) {
    auto baseOf = [base, home](Interpreter& I) { return isProxy(home) || home.isCell() ? I.deproxy(home.isCell() ? *home.cellS() : home) : base; };
    return placeProxy(
        [baseOf, key, isHash](Interpreter& I) -> Value {
            const Value b = baseOf(I);
            return unset(b) ? Value::any() : rtIndexGet(b, key, isHash);
        },
        [baseOf, home, key, isHash, name](Interpreter& I, const Value& v) {
            Value b = baseOf(I);
            const bool fresh = unset(b);
            if (fresh) { b = isHash ? Value::makeHash() : Value::array(); b.itemized = true; }
            I.rtElemStore(b, key, isHash, v, name.c_str());
            if (!fresh) return;
            if (home.isCell()) *home.cellS() = b;
            else if (isProxy(home)) I.proxyStore(home, b);
        });
}
// A slice, whose items are many: `@a[0, 1]`, `%h<a b>`, `@a[*]`, `@a[^2]`
bool sliceKey(const Expr* k) {
    return !k || k->kind == NK::ListExpr || k->kind == NK::ArrayLit || k->kind == NK::Range || k->kind == NK::Whatever ||
           (k->kind == NK::VarExpr && static_cast<const VarExpr*>(k)->name[0] == '@') ||
           (k->kind == NK::Unary && static_cast<const Unary*>(k)->op == "^");
}
bool namesContainer(const Param& p) { return (p.isRw || p.isRaw || p.sigil == '\\') && !p.isCopy; }
bool singleDims(const Index* ix) {   // `@a[0;1]`, `%h{"a";"b"}`: one element
    if (!ix->multiDim || !ix->base || !ix->index || ix->index->kind != NK::ListExpr || !ix->adverb.empty()) return false;
    for (auto& k : static_cast<const ListExpr*>(ix->index.get())->items) if (sliceKey(k.get())) return false;
    return true;
}
bool plainIndex(const Index* ix) {
    return ix->base && ix->index && !ix->multiDim && !ix->zen && ix->adverb.empty();
}
// No adornment: `.name`, `.name(args)` and nothing else
bool plainCall(const MethodCall* mc) {
    return mc->inv && !mc->meta && !mc->hyper && !mc->maybe && !mc->methodExpr && !mc->mutate && !mc->bang &&
           !mc->allMode && mc->methodQual.empty();
}
}  // namespace

// `$x`, `$_`, `\x`, `$!y`, `@a` (the Array itself, which a store fills)
Named Interpreter::namedVariable(const VarExpr* ve, Value& val, Value& cont) {
    const std::string& n = ve->name;
    val = eval(const_cast<VarExpr*>(ve));
    if (n.size() < 2 && !(n.size() == 1 && ascii::isalpha((unsigned char)n[0]))) return Named::Unknown;
    if (n[0] == '@' || n[0] == '%') {
        if (n[1] == '*' || ve->declare || !ve->d().pseudoPkg.empty()) return Named::Unknown;
        cont = nameProxy(*this, n);
        return Named::Found;
    }
    if (n[0] != '$') return Named::Unknown;
    if (n[1] == '.') {
        const Value* self = tctx().cur->findSelf();
        return self ? accessorContainer(*self, n.substr(2), cont) : Named::Unknown;
    }
    Env* own = nullptr;
    Value* raw = tctx().cur->findRaw(n, &own);
    if (raw && (isProxy(*raw) || raw->isCell())) {   // (an alias's own container, typed or a user's)
        if (raw->isCell() && (raw->deref()->readonly || raw->deref()->immutableBind)) return Named::None;
        cont = raw->isCell() && n != "$_" ? scalarAliasOf(own, n, raw->cellS()) : *raw;
        return Named::Found;
    }
    if (n == "$_") {
        if (!raw || !own) return Named::Unknown;
        if (raw->readonly || raw->immutableBind) return Named::None;
        if (!promotionSafe(own, raw)) return Named::Unknown;
        cont = Value::cellHolder(raw->promoteToCell());
        return Named::Found;
    }
    bool valueBound = false;
    if (PRef<Value> c = exprVarCell(ve, &valueBound)) { cont = scalarAliasOf(own, n, c); return Named::Found; }
    if (valueBound) return Named::None;
    const bool dynamic = n[1] == '*' && n.size() > 2;
    if (!(nameLetterAt(n, 1) || n[1] == '_' || n[1] == '!' || dynamic) || (n[1] == '!' && n.size() == 2) || ve->declare ||
        !ve->d().pseudoPkg.empty() || ve->processScoped || (n[1] != '!' && !raw && !(dynamic && findDynamicSlot(n))))
        return Named::Unknown;
    cont = nameProxy(*this, n);
    return Named::Found;
}

// `$!y := …` is about to give the attribute another container. A topic that
// reads the present one by name (`given $!y { $!y := $_ }`) becomes that
// container first; it would follow the name to the new one, and to itself.
void Interpreter::shareNamedAttr(VarExpr* ve) {
    if (!NamedAttrUse::count().load(std::memory_order_relaxed)) return;
    const Value* self = tctx().cur->findSelf();
    if (!self || self->t != VT::Object || !self->obj()) return;
    std::vector<ValueHash*> held;
    {
        std::lock_guard<std::mutex> g(NamedAttrUse::lock());
        for (auto* u : NamedAttrUse::live())
            if (u->obj == self->obj() && u->name == ve->name && u->proxy) held.push_back(u->proxy);
    }
    if (held.empty()) return;
    PRef<Value> cell;
    const Value* slot = attrContainer(ve, cell);
    if (!slot || !isProxy(*slot)) return;
    const Value now = *slot;
    for (auto* h : held) if (h != now.hash()) *h = *now.hash();
}

// The attribute a generated accessor answers: written through it when it is
// `is rw`, and no container at all when it is not
Named Interpreter::accessorContainer(const Value& obj, const std::string& name, Value& cont) {
    if (obj.t != VT::Object || !obj.obj() || !obj.obj()->cls) return Named::Unknown;
    const std::string* slot = nullptr;
    std::string buf;
    const ClassAttr* at = obj.obj()->cls->findAccessorAttr(name, slot, buf);
    if (!at) return Named::Unknown;
    if (at->sigil == '@' || at->sigil == '%') {
        cont = filledProxy([obj, name](Interpreter& I) -> Value { return I.methodCall(obj, name, ValueList{}); }, at->sigil, name);
        return Named::Found;
    }
    if (at->sigil == '$' && !at->rw) return Named::None;
    cont = accessorProxy(obj, name);
    return Named::Found;
}

// What an `is rw` routine answers. Its place is found by the one call; a plain
// slot becomes a container the slot and the reader share, as `:=` leaves one.
Named Interpreter::answeredContainer(Expr* call, Value& val, Value& cont) {
    auto& tcx = tctx();
    tcx.lastLvalueAttr = nullptr; tcx.lastLvalueAttrCls = nullptr;
    Value* p = lvalue(call);
    const ClassAttr* const at = tcx.lastLvalueAttr;   // (`method a is rw { $!a }`: the container keeps its type)
    tcx.lastLvalueAttr = nullptr; tcx.lastLvalueAttrDefault = nullptr;
    if (!p) return Named::Unknown;
    if (isProxy(*p)) { cont = *p; val = deproxy(*p); return Named::Found; }
    val = *p;
    if ((val.t == VT::Array || val.t == VT::Hash) && !val.itemized) return Named::Unknown;   // (its elements are)
    if (p->readonly || p->immutableBind) return Named::None;
    cont = makeSharedCellProxy(makePayload<Value>(*p));
    if (at) keptAttrTags(*at, tcx.lastLvalueAttrCls, cont);
    *p = cont;
    return Named::Found;
}

// `for $s.substr-rw(0, 1) { $_ = "!" }`: the place is the part of the string
// the call answers, as a Proxy
bool Interpreter::namedSubstr(Expr* e, Value& val, Value& cont) {
    if (!substrRwProxyOf(e, cont)) return false;
    val = deproxy(cont);
    return true;
}

Named Interpreter::namedByMethod(MethodCall* mc, Value& val, Value& cont) {
    if (opEq(mc->method, "substr-rw") && namedSubstr(mc, val, cont)) return Named::Found;
    if (!plainCall(mc)) {
        val = eval(mc);
        const Expr* t = mc->mutate ? mc->inv.get() : nullptr;   // `$s .= succ`: $s
        return t && scalarSlotExpr(t) && quietExpr(t) ? namedContainer(mc->inv.get(), val, cont) : Named::Unknown;
    }
    if (mc->args.empty())
        if (auto v = endsArrayView(mc); v && v->second.size() == 1 && mc->method != "skip") {   // `@a.head`: the element's own
            Value home = Value::array(); home.setArr(v->first);
            val = (*v->first)[v->second[0]];
            if (isContainerElem(val)) { cont = val; val = deproxy(cont.isCell() ? *cont.cellS() : cont); }
            else {
                const Value guard = elemLoopGuard(mc);
                cont = makeArraySlotProxy(v->first, v->second[0], nativeLoopElemType(home, mc), &guard);
            }
            return Named::Found;
        }
    // the invocant, once: read here to see what the call is, and by the call
    ParkedSubscriptsScope parked{*this};
    Expr* ie = mc->inv.get();
    Value inv = eval(ie);
    const bool object = inv.t == VT::Object && inv.obj() && inv.obj()->cls;
    const bool pair = inv.t == VT::Pair && mc->method == "value" && mc->args.empty();
    if (ie->kind != NK::VarExpr && ie->kind != NK::SelfTerm) parkSubscript(ie, object || pair ? inv : std::move(inv));
    if (pair) {
        val = eval(mc);
        if (inv.pairValRO || !inv.pairValS()) return Named::None;
        cont = makePairCellProxy(inv.pairValS());
        return Named::Found;
    }
    if (object && answersPlace(*inv.obj()->cls, mc->method)) return answeredContainer(mc, val, cont);
    val = eval(mc);
    if (!object && opEq(mc->method, "substr-rw")) return Named::None;   // (`"abc".substr-rw(0, 1)`: of no string that is kept)
    if (!object || !mc->args.empty()) return Named::Unknown;
    const Value* own = inv.obj()->cls->findMethodForCall(mc->method);
    if (own && own->t == VT::Code && own->code() && own->code()->ci().body) return Named::Unknown;   // (a method of the class, not its accessor)
    return accessorContainer(inv, mc->method, cont);
}

// `@g[0; 1]`: the same subscript over what its parts were, found again at each use
Named Interpreter::namedByDims(Index* ix, Value& val, Value& cont) {
    auto* dims = static_cast<ListExpr*>(ix->index.get());
    const Value b = deproxy(eval(ix->base.get()));
    if (b.t != VT::Array && b.t != VT::Hash) { val = eval(ix); return Named::Unknown; }
    auto target = std::make_unique<Index>();
    auto keys = std::make_unique<ListExpr>();
    target->isHash = ix->isHash; target->multiDim = true; target->semicolonSub = ix->semicolonSub;
    const std::string bn = ix->isHash ? "%\x01b" : "@\x01b";
    target->base = std::make_unique<VarExpr>(bn);
    std::vector<std::pair<std::string, Value>> vars{{bn, b}};
    for (size_t i = 0; i < dims->items.size(); i++) {
        vars.emplace_back("$\x01k" + std::to_string(i), subscriptKey(dims->items[i].get()));
        keys->items.push_back(std::make_unique<VarExpr>(vars.back().first));
    }
    target->index = std::move(keys);
    auto st = std::make_shared<HeldAssign>(std::move(target));
    st->vars = std::move(vars);
    auto read = [st, one = ix->isHash](Interpreter& I) {
        Value r = st->read(I);
        return one && r.t == VT::Array && r.isList && r.arr() ? (r.arr()->empty() ? Value::any() : r.arr()->front()) : r;
    };
    val = read(*this);
    cont = placeProxy(read, [st](Interpreter& I, const Value& v) { st->run(I, v); });
    return Named::Found;
}

// `B[k]`, `B{k}`. Every subscript on the way is run once (HeldPlace).
Named Interpreter::namedElement(Index* ix, Value& val, Value& cont) {
    if (!ix->isHash && singleDims(ix)) return namedByDims(ix, val, cont);   // (`%h{1;2}` answers a List of one)
    if (!plainIndex(ix) || sliceKey(ix->index.get())) {
        val = eval(ix);
        return ix->adverb.empty() ? Named::Unknown : Named::None;
    }
    HeldPlace held(*this);
    held.place(ix, true, true);
    val = eval(ix);
    Value b = deproxy(eval(ix->base.get()));
    Value k = subscriptKey(ix->index.get());
    if (!ix->isHash && k.t == VT::Code && b.t == VT::Array && b.arr()) k = callCallable(k, ValueList{Value::integer((long long)b.arr()->size())});
    if (k.t == VT::Code || k.t == VT::Whatever || isStarKey(k) || (!k.itemized && (k.t == VT::Array || k.t == VT::Range))) return Named::Unknown;
    const std::string name = containerNameOf(ix->base.get(), ix->isHash ? '%' : '@');
    auto element = [&](Value home) {
        cont = elementProxy(b, std::move(home), k, ix->isHash, name.empty() ? (ix->isHash ? "%h" : "@a") : name);
        return Named::Found;
    };
    if (unset(b)) {
        Value none, home;
        return namedContainer(ix->base.get(), none, home) == Named::Found ? element(std::move(home)) : Named::Unknown;
    }
    if (b.t == VT::Object) return b.obj() && b.obj()->cls && (b.obj()->hasBoxed || b.obj()->cls->findMethod(ix->isHash ? "AT-KEY" : "AT-POS"))
                                      ? element(Value()) : Named::Unknown;
    if (!ix->isHash) {
        if (b.t != VT::Array || !b.arr()) return Named::Unknown;
        const long long i = k.toInt();
        if (i < 0) return Named::Unknown;
        const bool there = !b.ext() && (size_t)i < b.arr()->size();
        if (there && isContainerElem((*b.arr())[(size_t)i])) { cont = (*b.arr())[(size_t)i]; return Named::Found; }
        if (b.isList)   // (a List's element is a value; what a method answered may be a Seq of containers)
            return ix->base->kind == NK::MethodCall || ix->base->kind == NK::Call ? Named::Unknown : Named::None;
        const std::string natT = nativeElemTypeOf(b);
        if (b.shape() || b.ext() || (!there && natT.empty() && (!b.ofType().empty() || b.elemDefault()))) return element(Value());
        const Value guard = natT.empty() && (!b.ofType().empty() || b.elemDefault()) ? elemAliasGuard(b, false, name) : Value::any();
        cont = makeArraySlotProxy(b.arrS(), (size_t)i, natT, &guard);
        return Named::Found;
    }
    if (b.t != VT::Hash || !b.hash()) return Named::Unknown;
    const std::string& kind = b.hashKind.str();
    if (kind == "SetHash" || kind == "BagHash" || kind == "MixHash") return element(Value());
    if (kind == "Set" || kind == "Bag" || kind == "Mix" || kind == "Map") return Named::None;
    if (!kind.empty()) return Named::Unknown;
    const std::string key = hashSubKey(k, &b);
    auto it = b.hash()->find(key);
    const bool there = it != b.hash()->end();
    if (there && isContainerElem(it->second)) { cont = it->second; return Named::Found; }
    const bool typed = !b.ofType().empty() || b.elemDefault();
    if (!there && (typed || b.objKeyed)) return element(Value());
    const Value guard = typed ? elemAliasGuard(b, true, name) : Value::any();
    cont = makeHashSlotProxy(b.hashS(), key, &guard);
    return Named::Found;
}

Named Interpreter::namedContainer(Expr* e, Value& val, Value& cont) {
    switch (e->kind) {
        case NK::VarExpr: return namedVariable(static_cast<VarExpr*>(e), val, cont);
        case NK::NameTerm: {   // (`\x`: what it was bound to)
            val = eval(e);
            const Value* raw = tctx().cur->findRaw(static_cast<NameTerm*>(e)->name);
            if (!raw || !(raw->isCell() || isProxy(*raw))) return Named::Unknown;
            cont = *raw;
            return Named::Found;
        }
        case NK::Index: return namedElement(static_cast<Index*>(e), val, cont);
        case NK::MethodCall: return namedByMethod(static_cast<MethodCall*>(e), val, cont);
        case NK::Call: {
            auto* c = static_cast<Call*>(e);
            const Value* f = c->callee || c->name.empty() ? nullptr : tctx().cur->find(callAmpName(c));
            bool rw = f && f->t == VT::Code && f->code() && f->code()->ci().retRw;
            if (f && f->t == VT::Code && f->code() && f->code()->ci().isMultiDispatcher)
                for (auto& m : f->code()->cold().candidates) rw = rw || (m.t == VT::Code && m.code() && m.code()->ci().retRw);
            if (rw) return answeredContainer(e, val, cont);
            if (!f && opEq(c->name, "substr-rw") && namedSubstr(e, val, cont)) return Named::Found;
            val = eval(e);
            return Named::Unknown;
        }
        case NK::Assign: {   // `my $z = 1`, `$x = 1`, `$x += 1`: the variable, now that it holds its value
            auto* a = static_cast<Assign*>(e);
            val = eval(e);
            if (opEq(a->op, ":=") || !a->target) return Named::Unknown;
            if (a->target->kind == NK::Index && quietExpr(a->target.get())) return namedElement(static_cast<Index*>(a->target.get()), val, cont);
            if (a->target->kind == NK::MethodCall) {   // (`$o.n = 7`: the attribute)
                auto* mc = static_cast<MethodCall*>(a->target.get());
                return plainCall(mc) && mc->args.empty() && quietExpr(mc->inv.get()) ? accessorContainer(eval(mc->inv.get()), mc->method, cont) : Named::Unknown;
            }
            if (a->target->kind != NK::VarExpr) return Named::Unknown;
            auto* tv = static_cast<VarExpr*>(a->target.get());
            if (tv->name.size() < 2 || tv->name[0] != '$') return Named::Unknown;
            if (tv->name[1] == '!' || tv->name[1] == '.') return namedVariable(tv, val, cont);
            PRef<Value> c = exprVarCell(tv);
            Env* own = nullptr;
            if (!c || !tctx().cur->findRaw(tv->name, &own)) return Named::Unknown;
            cont = scalarAliasOf(own, tv->name, c);
            return Named::Found;
        }
        case NK::Ternary: {
            auto* t = static_cast<Ternary*>(e);
            return namedContainer(boolify(eval(t->cond.get())) ? t->then.get() : t->els.get(), val, cont);
        }
        case NK::Binary: {   // the operand it answers (`@g[0] // @g[1]`)
            auto* b = static_cast<Binary*>(e);
            const bool orOp = opEq(b->op, "||") || opEq(b->op, "or"), andOp = opEq(b->op, "&&") || opEq(b->op, "and"), dor = opEq(b->op, "//");
            if (!(orOp || andOp || dor)) break;
            const Named left = namedContainer(b->lhs.get(), val, cont);
            if (dor ? topicDefined(val) : boolify(val) != andOp) return left;
            return namedContainer(b->rhs.get(), val, cont);
        }
        case NK::Unary: {
            auto* u = static_cast<Unary*>(e);
            if (opEq(u->op, "ctx$") && u->operand->kind != NK::ListExpr && u->operand->kind != NK::VarExpr) {
                const Named inner = namedContainer(u->operand.get(), val, cont);
                if (val.t == VT::Array || val.t == VT::Hash || val.t == VT::Range) val.itemized = true;
                return inner;
            }
            if (!opEq(u->op, "do") || !u->operand || u->operand->kind != NK::BlockExpr) break;
            auto* be = static_cast<BlockExpr*>(u->operand.get());   // `do { @g[1] }`
            if (!be->params.empty() || !be->phaser.empty() || be->body.size() != 1 || be->body[0]->kind != NK::ExprStmt) break;
            Expr* x = static_cast<ExprStmt*>(be->body[0].get())->e.get();
            if (!x || x->kind != NK::Index || !quietExpr(x)) break;
            return namedElement(static_cast<Index*>(x), val, cont);
        }
        default: break;
    }
    val = eval(e);
    return argIsNeverContainer(e) ? Named::None : Named::Unknown;
}

// ---- what a view is a view of ------------------------------------------
// `@g[0].list`, `|$o.l`, `@(f())`, `%h<b>.values`, `@g[0].grep(…)`: the source
// of a loop, or the operand of a `»++`, is the storage of an Array or a Hash
// that some expression names. One that runs code is evaluated once, by the
// loop (LoopView), and found here.
static Expr* viewedBy(const Expr* e, bool& same) {   // one step in; `same`: the very same elements, in order
    same = true;
    if (!e) return nullptr;
    if (e->kind == NK::Unary) {
        auto* u = static_cast<const Unary*>(e);
        return u->op == "ctx@" || u->op == "ctx%" || u->op == "decont" || u->op == "|" ? u->operand.get() : nullptr;
    }
    if (e->kind == NK::Index) {
        auto* ix = static_cast<const Index*>(e);
        if (!plainIndex(ix) || !sliceKey(ix->index.get())) return nullptr;
        same = ix->index->kind == NK::Whatever && !ix->isHash;
        return ix->base.get();
    }
    if (e->kind == NK::Call) {
        auto* c = static_cast<const Call*>(e);
        return !c->callee && c->args.size() == 1 && (c->name == "values" || c->name == "list") ? c->args[0].get() : nullptr;
    }
    if (e->kind != NK::MethodCall) return nullptr;
    auto* mc = static_cast<const MethodCall*>(e);
    if (!plainCall(mc)) return nullptr;
    const std::string& m = mc->method;
    same = mc->args.empty() && (m == "list" || m == "values");
    return same || m == "reverse" || m == "grep" || m == "head" || m == "tail" || m == "skip" || m == "first" || m == "kv" || m == "pairs"
               ? mc->inv.get() : nullptr;
}
bool viewsElements(const Expr* e) { bool same; return viewedBy(e, same) != nullptr; }
static bool namesPlaces(const std::vector<ExprPtr>& items);   // (below)
void LoopView::take(Expr* list) {
    bool same;
    Expr* root = viewedBy(list, same);
    if (!root) return;
    while (Expr* in = viewedBy(root, same)) root = in;
    if (root->kind == NK::ListExpr && namesPlaces(static_cast<ListExpr*>(root)->items)) {   // `(@g[0], $x).grep(…)`
        ValueList items;
        holds = I.listContainers(static_cast<ListExpr*>(root)->items, items, v);
        if (holds) v = I.containerArray(std::move(items));
        e = root;
        return;
    }
    if (root->kind == NK::MethodCall ? !plainCall(static_cast<MethodCall*>(root)) || !static_cast<MethodCall*>(root)->args.empty()
                                     : root->kind != NK::Index && root->kind != NK::Call) return;
    Interpreter::ParkedSubscriptsScope inner{I};
    if (root->kind == NK::MethodCall) {   // (only an object's own: `$fh.lines.grep(…)` is read as it always was)
        Expr* ie = static_cast<MethodCall*>(root)->inv.get();
        Value inv = I.eval(ie);
        const bool object = inv.t == VT::Object || inv.t == VT::Pair;
        if (ie->kind != NK::VarExpr && ie->kind != NK::SelfTerm) {
            if (!object) { e = ie; v = std::move(inv); return; }
            I.parkSubscript(ie, std::move(inv));
        }
        if (!object) return;
    }
    v = I.eval(root);
    e = root;
    if (isProxy(v)) v = I.deproxy(v);
    holds = realArray(v) || (v.t == VT::Hash && v.hash());
}
Value LoopView::source(Expr* list) {
    if (!e) return I.eval(list);
    Interpreter::ParkedSubscriptsScope done{I};
    I.parkSubscript(e, holds ? v : std::move(v));
    return I.eval(list);
}

bool Interpreter::viewed(Expr* e, Value& out) {
    if (!e) return false;
    if (e->kind == NK::VarExpr) {
        auto* ve = static_cast<VarExpr*>(e);
        if (ve->name.size() < 2 || !std::strchr("$@%", ve->name[0]) || ve->declare) return false;
        if (ve->name[1] == '!' || ve->name[1] == '.') out = eval(e);   // (an attribute is in no Env)
        else if (const Value* p = tctx().cur->find(ve->name)) out = *p;
        else return false;
        if (isProxy(out)) out = deproxy(out);
        return out.t == VT::Array || out.t == VT::Hash;
    }
    const LoopView* l = tctx().loopView;
    if (l && l->e == e) { out = l->v; return l->holds; }
    bool same;
    if (Expr* in = viewedBy(e, same)) return same && viewed(in, out) && out.t == VT::Array;
    if (!l || !l->asks || e->kind != NK::Index || !plainIndex(static_cast<Index*>(e)) || !quietExpr(e)) return false;
    out = deproxy(eval(e));
    return (out.t == VT::Array && out.arr()) || (out.t == VT::Hash && out.hash());
}
bool Interpreter::viewBase(const Expr* e, Value& out, std::string* name) {
    bool same;
    while (Expr* in = viewedBy(e, same)) e = in;
    if (!viewed(const_cast<Expr*>(e), out)) return false;
    if (name) *name = containerNameOf(e, out.t == VT::Hash ? '%' : '@');
    return true;
}
PRef<ValueList> Interpreter::viewedArray(Expr* e) {
    Value v;
    return e && viewed(e, v) && realArray(v) && !v.ext() && !v.shape() ? v.arrS() : nullptr;
}

// ---- a `for` over containers ---------------------------------------------
// Does a loop of this body take the containers of its source? Its variable
// is `$_`, a `<->`, an `is rw`, an `is raw` or a `\x`. 2: …and something in the
// body may store through it (`$_`, judged once: BindPlan.cpp).
int Interpreter::loopTakes(ForStmt* fs) {
    if (fs->takes >= 0) return fs->takes;
    int t = 0;
    if (!fs->destructure && !fs->emptyPointy && fs->params.empty()) {
        if (fs->vars.empty())
            t = !fs->modifier && fs->body && !computePlaceholders(fs->body->stmts).empty() ? 0
              : bodyReadsTopic(this, fs->body.get(), fs->list.get(), tctx().cur.get()) ? 1 : 2;
        else {
            if (fs->rwVars) t = 2;
            for (auto tr : fs->varTraits) if (tr) t = 2;
            for (auto& n : fs->vars) if (!n.empty() && (ascii::isalpha((unsigned char)n[0]) || n[0] == '_')) t = 2;
        }
    }
    else if (!fs->destructure && !fs->emptyPointy) {   // `-> Int $x is rw`: the signature binds, then the variable is the container
        for (auto& p : fs->params) {
            if (p.named || p.slurpy || p.subSig || p.optional || p.defaultVal || p.coerce || p.name.size() < (p.sigil == '\\' ? 1u : 2u) ||
                (!p.type.empty() && ascii::islower((unsigned char)p.type[0]))) { t = 0; break; }
            if (namesContainer(p) || fs->rwVars) t = 2;
        }
    }
    fs->takes = (signed char)t;
    return t;
}
int Interpreter::givenTakes(GivenStmt* g) {
    if (g->takes >= 0) return g->takes;
    Env* from = tctx().cur.get();
    const bool reads = bodyReadsTopic(this, g->body.get(), g->topic.get(), from) && bodyReadsTopic(this, g->elseBody.get(), g->topic.get(), from);
    const NK k = g->topic ? g->topic->kind : NK::IntLit;
    const bool names = k == NK::MethodCall || k == NK::Call || k == NK::Ternary || k == NK::Binary || k == NK::Index || k == NK::NameTerm || k == NK::Assign;
    g->takes = reads ? 3 : !g->var.empty() || !g->params.empty() ? 0 : names ? 1 : k == NK::VarExpr ? 2 : 0;
    return g->takes;
}
// …a variable does where it stands for a Proxy (an alias, a user's own); the
// other ways of execGivenStmt share or write back a plain one's container
bool Interpreter::givenPlace(GivenStmt* g) {
    const int t = givenTakes(g);
    if (t != 2) return t == 1;
    const auto& n = static_cast<VarExpr*>(g->topic.get())->name;
    if (n[0] == '$' && n[1] == '!' && n.size() > 2) return true;   // (an attribute's type is its container's)
    const Value* raw = n[0] == '$' ? tctx().cur->findRaw(n) : nullptr;
    return raw && isProxy(*raw) && (n == "$_" || !keptTyped(*raw));
}

ValueList Interpreter::heldValues(const ValueList& items) {
    ValueList out;
    for (auto& o : items) { out.push_back(o.isCell() ? *o.cellS() : deproxy(o)); out.back().readonly = out.back().immutableBind = false; }
    return out;
}
// The items of a list, each the container it names or a value that takes no
// store; `|X` gives X's elements. False: the list is endless from some item
// on, and `rest` is that list, of values.
bool Interpreter::listContainers(const std::vector<ExprPtr>& items, ValueList& out, Value& rest, size_t from) {
    auto spread = [&](const Value& v) {
        if (v.t == VT::Array && v.arr()) {
            const std::string natT = realArray(v) ? nativeElemTypeOf(v) : std::string();
            const Value guard = realArray(v) && natT.empty() ? elemAliasGuard(v, false, "") : Value::any();
            for (size_t i = 0; i < v.arr()->size(); i++) {
                const Value& el = (*v.arr())[i];
                out.push_back(isContainerElem(el) ? el : realArray(v) ? makeArraySlotProxy(v.arrS(), i, natT, &guard) : fixedValue(el));
            }
            return true;
        }
        if (v.t == VT::Range) { for (auto& x : v.flatten()) out.push_back(fixedValue(x)); return true; }
        if (v.t == VT::Str && (v.hashKind == "Blob" || v.hashKind == "Buf")) { for (auto& x : v.blobList()) out.push_back(fixedValue(x)); return true; }
        if (v.t == VT::Hash && v.hash() && (v.hashKind.empty() || v.hashKind == "Map")) { for (auto& p : *hashToPairs(v).arr()) out.push_back(p); return true; }
        return false;
    };
    for (size_t i = from; i < items.size(); i++) {
        Expr* it = items[i].get();
        if (it->kind == NK::Unary && static_cast<Unary*>(it)->op == "|" && !static_cast<Unary*>(it)->postfix) {
            Value v = deproxy(eval(static_cast<Unary*>(it)->operand.get()));
            if (v.t == VT::Object) v = methodCall(v, "Slip", ValueList{});
            if (i + 1 == items.size() && isEndlessTailSource(v)) {
                rest = lazyTailOver(heldValues(out), v);
                return false;
            }
            forceLazy(v);
            if (!spread(v)) out.push_back(fixedValue(v));
            continue;
        }
        Value v, c;
        const Named how = it->kind == NK::RegexLit ? Named::Unknown : namedContainer(it, v, c);
        if (it->kind == NK::RegexLit) v = evalValueOf(it);
        if (how == Named::Found) { out.push_back(std::move(c)); continue; }
        if (v.t == VT::Array && v.arr() && v.s == "Slip" && !v.itemized) { forceLazy(v); spread(v); continue; }
        if (v.t == VT::Hash && it->kind == NK::VarExpr && static_cast<VarExpr*>(it)->name[0] == '$') v.itemized = true;
        out.push_back(how == Named::None ? fixedValue(std::move(v)) : std::move(v));
    }
    return true;
}
// Does any item of the list name a place? (`1, 2`, `$a + 1, "x"` do not.)
static bool namesPlaces(const std::vector<ExprPtr>& items) {
    for (auto& it : items) {
        const NK k = it->kind;
        if (k == NK::VarExpr || k == NK::Index || k == NK::MethodCall || k == NK::Call || k == NK::NameTerm || k == NK::Assign ||
            k == NK::Ternary || (k == NK::Unary && static_cast<Unary*>(it.get())->op == "|")) return true;
    }
    return false;
}
// `%h<a b>`, `%h{@k}`: each entry's container, made when it is stored into
bool Interpreter::sliceContainers(Index* ix, ValueList& out) {
    if (!ix->isHash || !plainIndex(ix) || ix->index->kind == NK::Whatever || ix->index->kind == NK::Range || !quietExpr(ix->index.get())) return false;
    Value h;
    if (!viewed(ix->base.get(), h) || h.t != VT::Hash || !h.hash() || !h.hashKind.empty() || h.objKeyed) return false;
    const Value guard = elemAliasGuard(h, true, containerNameOf(ix->base.get(), '%'));
    for (auto& k : eval(ix->index.get()).flatten()) {
        const std::string key = hashSubKey(k, &h);
        auto it = h.hash()->find(key);
        if (it != h.hash()->end() && isContainerElem(it->second)) out.push_back(it->second);
        else if (it == h.hash()->end() && guard.t == VT::Array) out.push_back(elementProxy(h, Value(), k, true, "%h"));
        else out.push_back(makeHashSlotProxy(h.hashS(), key, &guard));
    }
    return true;
}

// An Array whose elements are those containers: the readers that take an Array's
// own elements (`map`, a loop's views) then take them
Value Interpreter::containerArray(ValueList&& items) {
    Value a = Value::array();
    for (auto& it : items) if (it.isCell()) it = makeSharedCellProxy(it.cellS());
    *a.arr() = std::move(items);
    return a;
}
// The elements a view hands out (`@a.grep(…)`, `@g[0].list`, `%h.values`)
bool Interpreter::viewContainers(Expr* e, ValueList& out) {
    if (e->kind == NK::MethodCall && static_cast<MethodCall*>(e)->method == "kv" && plainCall(static_cast<MethodCall*>(e)) &&
        static_cast<MethodCall*>(e)->args.empty()) {   // (a key is a value)
        Expr* in = static_cast<MethodCall*>(e)->inv.get();
        Value h;
        if (viewed(in, h) && h.t == VT::Hash && h.hash() && h.hashKind.empty() && !h.objKeyed) {
            const Value guard = elemAliasGuard(h, true, containerNameOf(in, '%'));
            for (auto& kv : *h.hash()) {
                out.push_back(fixedValue(Value::str(kv.first)));
                out.push_back(isContainerElem(kv.second) ? kv.second : makeHashSlotProxy(h.hashS(), kv.first, &guard));
            }
            return true;
        }
        ValueList els;
        if (!viewContainers(in, els)) return false;
        for (size_t i = 0; i < els.size(); i++) { out.push_back(fixedValue(Value::integer((long long)i))); out.push_back(std::move(els[i])); }
        return true;
    }
    if (PRef<ValueMap> m = valuesAliasSource(e)) {
        const Value guard = elemLoopGuard(e);
        for (auto& kv : *m) out.push_back(isContainerElem(kv.second) ? kv.second : makeHashSlotProxy(m, kv.first, &guard));
        return true;
    }
    bool rev = false;
    PRef<ValueList> arr = e->kind == NK::VarExpr ? viewedArray(e) : derefArrayAlias(e);
    if (!arr) arr = valuesArrayAlias(e);
    if (!arr && (arr = reverseArrayAlias(e))) rev = true;
    std::shared_ptr<ArrayView> pick;
    if (!arr && ((pick = grepArrayView(e)) || (pick = sliceArrayView(e)) || (pick = endsArrayView(e)))) arr = pick->first;
    if (!arr) return false;
    Value home = Value::array(); home.setArr(arr);
    const std::string natT = nativeLoopElemType(home, e);
    const Value guard = elemLoopGuard(e);
    const size_t n = pick ? pick->all().size() : arr->size();
    for (size_t k = 0; k < n; k++) {
        const size_t at = pick ? pick->second[k] : rev ? n - 1 - k : k;
        if (at >= arr->size()) continue;
        out.push_back(isContainerElem((*arr)[at]) ? (*arr)[at] : makeArraySlotProxy(arr, at, natT, &guard));
    }
    return true;
}
// ---- a call handed a container that no expression names -----------------------
// `X».&f` calls f on each leaf of X as `f(@a[0])` would: an `is rw` parameter,
// a `\x`, a block's `$_` and a capture's part are that element's container,
// and a leaf that is in none is refused as `f(5)` is.

// Can this code store through its first argument, or through one of the `more`
// after it? Only code that plainly cannot answers false, and is handed values.
bool Interpreter::storesIntoArg(const Value& code, size_t more) {
    if (code.t != VT::Code || !code.code()) return false;
    Callable& c = *code.code();
    for (auto& k : c.cold().candidates) if (storesIntoArg(k, more)) return true;
    if (c.ci().isMultiDispatcher || c.cold().isNative || c.ci().isMethod) return false;
    if (c.ci().isWhateverCode) return true;
    if (c.ci().builtin) {   // (--exe compiles no routine that stores into its argument)
        const std::string& n = c.ci().name;
        return !c.ci().programCode() && (n == "postfix:<++>" || n == "postfix:<-->" || n == "prefix:<++>" || n == "prefix:<-->");
    }
    if (c.ci().params && !c.ci().params->empty()) {
        size_t at = 0;
        for (auto& p : *c.ci().params) {
            if (p.named || p.invocant) continue;
            if (namesContainer(p) || p.isCapture()) return true;
            if (p.slurpy || at++ == more) break;
        }
        return false;
    }
    return c.ci().isBlock && !c.ci().hadSig && c.ci().placeholders.empty() && !topicReadOnly(this, c);
}

// The place of item `i` of a list: the container it is, the Array's own slot —
// the list may be a view of one (`@a.reverse`) — or none (Any).
Value Interpreter::placeOfElem(const Value& list, size_t i) {
    const Value& el = (*list.arr())[i];
    if (isContainerElem(el)) return el;
    Value home = list;
    if (!realArray(list)) {
        if (!viewElemSlot(list, i)) return Value::any();
        const ElemView& vw = *list.elemView();
        home = Value::array();
        home.setArr(vw.src);
        home.ofTypeM() = vw.elemType;
        i = vw.at(i);
    }
    if (home.elemDefault() && unset((*home.arr())[i])) return elementProxy(home, Value(), Value::integer((long long)i), false, "");   // (a hole reads as the default)
    const std::string natT = nativeElemTypeOf(home);
    const Value guard = natT.empty() ? elemAliasGuard(home, false, "") : Value::any();
    return makeArraySlotProxy(home.arrS(), i, natT, &guard);
}
// …and of a Hash's value, or of a BagHash's weight
Value Interpreter::placeOfValue(const Value& h, const std::string& key) {
    auto it = h.hash()->find(key);
    if (it == h.hash()->end()) return Value::any();
    if (isContainerElem(it->second)) return it->second;
    if (isFixedQuant(h) || (!isQuant(h) && !h.hashKind.empty())) return Value::any();
    if (isQuant(h) || h.objKeyed) {   // (the key itself, not the string it is filed under)
        const std::shared_ptr<Value> quant = isQuant(h) ? quantElem(*h.hash(), it->first, it->second) : nullptr;
        return elementProxy(h, Value(), quant ? *quant : hashEntryKey(h, key, it->second), true, "");
    }
    const Value guard = elemAliasGuard(h, true, "");
    return makeHashSlotProxy(h.hashS(), key, &guard);
}

// Can the items be found again without running anything of the program's?
static bool readsTwice(Interpreter& I, const Expr* e) {
    if (quietExpr(e)) return true;
    if (e->kind == NK::ListExpr) {
        Value c;
        for (auto& x : static_cast<const ListExpr*>(e)->items) if (!readsTwice(I, x.get()) && !I.quietContainer(x.get(), c)) return false;
        return true;
    }
    bool same;
    const Expr* in = e->kind == NK::Index || (e->kind == NK::MethodCall && !static_cast<const MethodCall*>(e)->args.empty()) ? nullptr : viewedBy(e, same);
    return in && readsTwice(I, in);
}
// The places behind a list that has been answered already, and holds values:
// `($x, $y)`, `%h<a b>`, `%h.values`, and a slice's missing elements, which a
// store makes. True with none: the list holds bare values, and is known to
// (`1, 2`, `$l` holding such a List). False: some routine answered it (`.map`,
// a sub's `($x, $y)`), and what it read its items from is not known.
bool Interpreter::placesAnswered(Expr* e, const Value& got, ValueList& out) {
    if (got.t != VT::Array || !got.arr() || !got.isList || got.holdsContainers() || got.elemView()) return true;
    if (!e) return false;
    if (Value held; viewed(e, held) && held.holdsContainers() && held.arr() && held.arr()->size() == got.arr()->size()) {
        out = *held.arr();   // (`my $l = ($x, 5)`, read as values)
        for (auto& x : out) if (!isContainerElem(x)) x = Value::any();
        return true;
    }
    const bool kv = e->kind == NK::MethodCall && static_cast<MethodCall*>(e)->method == "kv";   // (its values have places)
    if ((immutableLoopSource(e) && !kv) || (e->kind == NK::VarExpr && got.s != "Seq") || e->kind == NK::NameTerm) return true;
    if (!readsTwice(*this, e)) return false;
    LoopView view{*this, true};
    const size_t n = got.arr()->size();
    Value rest;
    bool found = false;
    auto* ix = e->kind == NK::Index ? static_cast<Index*>(e) : nullptr;
    if (e->kind == NK::ListExpr) found = listContainers(static_cast<ListExpr*>(e)->items, out, rest);
    else if (ix && ix->isHash && sliceKey(ix->index.get())) found = sliceContainers(ix, out);
    for (auto& x : out) if (!x.isCell() && !isProxy(x)) x = Value::any();   // (a value among the variables)
    if (!found) { out.clear(); found = viewContainers(e, out); }
    if (ix && !ix->isHash && plainIndex(ix) && out.size() != n && viewed(ix->base.get(), rest) && realArray(rest)) {
        out.clear();
        for (auto& k : eval(ix->index.get()).flatten()) {
            if (k.t != VT::Int || k.toInt() < 0) break;
            const size_t at = (size_t)k.toInt();
            out.push_back(at < rest.arr()->size() ? placeOfElem(rest, at) : elementProxy(rest, Value(), k, false, containerNameOf(ix->base.get(), '@')));
        }
        found = true;
    }
    if (found && out.size() == n) return true;
    out.clear();
    return false;
}

// `code(PLACE, …)`: the call is made with an expression that names the place,
// so the binder, the multi dispatcher and a block's topic treat it as they
// treat a variable, a value with no place (Any) as they treat a literal, and
// one whose place is not known (Nil) as a variable holding a copy.
Value Interpreter::callWithPlace(const Value& code, const Value& val, const Value& place, const ValueList& extra,
                                 const std::vector<ExprPtr>* argExprs) {
    static const std::string kPlace = "$\x01p";
    ValueList as;
    as.reserve(extra.size() + 1);
    as.push_back(place.isCell() ? *place.cellS() : isProxy(place) ? deproxy(place) : val);   // (a hole reads as its array's default)
    for (auto& x : extra) as.push_back(x);
    struct Lent {   // (none of them is the call's: the AST's, and the one below)
        std::vector<ExprPtr> v;
        ~Lent() { for (auto& e : v) (void)e.release(); }
    } lent;
    const bool fixed = place.t == VT::Any && !place.isCell();
    static BoolLit literal(true);
    // (a closure may keep the parameter, and with it this expression and the
    // scope it is read in: the scope holds both)
    std::shared_ptr<VarExpr> named = fixed ? nullptr : std::make_shared<VarExpr>(kPlace);
    lent.v.emplace_back(fixed ? static_cast<Expr*>(&literal) : named.get());
    if (argExprs) for (auto& e : *argExprs) lent.v.emplace_back(e.get());
    // (an argument that is a place is read as it is now: an earlier leaf's call may have written it)
    if (argExprs && argExprs->size() == extra.size())
        for (size_t i = 0; i < extra.size(); i++) {
            const Expr* e = (*argExprs)[i].get();
            const bool var = e->kind == NK::VarExpr && static_cast<const VarExpr*>(e)->name[0] == '$';
            if ((var || (e->kind == NK::Index && plainIndex(static_cast<const Index*>(e)))) && quietExpr(e)) as[i + 1] = eval(const_cast<Expr*>(e));
        }
    if (fixed) return callCallable(code, std::move(as), &lent.v);
    auto env = std::make_shared<Env>();
    env->parent = tctx().cur;
    env->define(kPlace, place.t == VT::Nil ? val : place);
    Value keep = Value::array();
    keep.extM() = std::move(named);
    env->define(kPlace + "e", std::move(keep));
    struct Cur { ExecContext& t; std::shared_ptr<Env> was; ~Cur() { t.cur = std::move(was); } } back{tctx(), tctx().cur};
    tctx().cur = std::move(env);
    return callCallable(code, std::move(as), &lent.v);
}

// Can a block store through what it is handed? `{ $_++ }`, `-> $x is rw {…}`,
// `&f`; a WhateverCode (`* > 1`) and a block that only reads cannot.
static bool blockStores(Interpreter* I, const Expr* b, Env* from) {
    if (b->kind == NK::VarExpr) return static_cast<const VarExpr*>(b)->name[0] == '&';
    if (b->kind != NK::BlockExpr) return false;
    auto* be = static_cast<const BlockExpr*>(b);
    if (be->params.empty()) return computePlaceholders(be->body).empty() && !bodyReadsTopic(I, be->body, from);
    for (auto& p : be->params) if (namesContainer(p)) return true;
    return false;
}
static bool containerReader(const std::string& m) { return m == "map" || m == "grep" || m == "first"; }
bool Interpreter::readsContainers(const MethodCall* mc) {
    return containerReader(mc->method) && mc->args.size() == 1 && plainCall(mc) && mc->inv->kind == NK::ListExpr &&
           !static_cast<ListExpr*>(mc->inv.get())->userComma && namesPlaces(static_cast<ListExpr*>(mc->inv.get())->items) &&
           blockStores(this, mc->args[0].get(), tctx().cur.get());
}
bool Interpreter::readsContainers(const Call* c) {
    if (c->callee || c->dotAmp || !containerReader(c->name) || c->args.size() < 2 || tctx().cur->find(callAmpName(c))) return false;
    for (auto& a : c->args) if (!a || a->kind == NK::Pair) return false;
    const Expr* l = c->args[1].get();
    if (c->args.size() == 2 && l->kind != NK::Index && l->kind != NK::MethodCall && (l->kind == NK::Range || !argIsNeverContainer(l)) && !(l->kind == NK::VarExpr && static_cast<const VarExpr*>(l)->name[0] == '$'))
        return false;   // (`map {…}, @a` walks the Array's own)
    return blockStores(this, c->args[0].get(), tctx().cur.get());
}
// `(@g[0], @g[1]).map({ $_ = 9 })`, `map { $_ = 9 }, @g[0]`: the block is handed the containers
Value Interpreter::readContainers(MethodCall* mc) {
    ValueList items;
    Value rest;
    const bool all = listContainers(static_cast<ListExpr*>(mc->inv.get())->items, items, rest);
    Value inv = all ? containerArray(std::move(items)) : std::move(rest);
    return methodCall(inv, mc->method, evalArgs(mc->args));
}
Value Interpreter::readContainers(Call* c) {
    Value block = evalValueOf(c->args[0].get());
    ValueList items;
    Value rest;
    if (c->args.size() == 2) {
        Value cont;
        const Named how = namedContainer(c->args[1].get(), rest, cont);
        if (how == Named::Unknown || rest.t == VT::Array || rest.t == VT::Range || rest.t == VT::Hash || rest.t == VT::Object)
            { ValueList as{block, rest}; return (*builtinPtr(c->name))(*this, as); }
        items.push_back(how == Named::Found ? std::move(cont) : fixedValue(rest));
    }
    else if (!listContainers(c->args, items, rest, 1)) return methodCall(rest, c->name, ValueList{block});
    return methodCall(containerArray(std::move(items)), c->name, ValueList{block});
}
// A place that can be found again for nothing: the container of an item that
// is being KEPT (a capture's part, a list's, a raw slurpy's), whose value has
// been taken already
bool Interpreter::quietContainer(const Expr* e, Value& cont) {
    Value val;
    if (e->kind == NK::Index) return plainIndex(static_cast<const Index*>(e)) && quietExpr(e) &&
                                     namedElement(const_cast<Index*>(static_cast<const Index*>(e)), val, cont) == Named::Found;
    if (e->kind != NK::MethodCall) return false;
    auto* mc = static_cast<const MethodCall*>(e);
    if (!plainCall(mc) || !mc->args.empty() || !quietExpr(mc->inv.get())) return false;
    const Value inv = eval(mc->inv.get());
    if (inv.t != VT::Object || !inv.obj() || !inv.obj()->cls) return false;
    const Value* own = inv.obj()->cls->findMethodForCall(mc->method);
    if (own && own->t == VT::Code && own->code() && own->code()->ci().body) return false;
    return accessorContainer(inv, mc->method, cont) == Named::Found;
}

// The source of a loop that takes containers, evaluated once. True: it is a
// list of containers, or one, and the loop has run over them. False: `got` is
// its value, for the loop to walk as it does any other.
bool Interpreter::forContainers(ForStmt* fs, LoopView& view, ValueList* col, Value& got) {
    ValueList items;
    if (sourceContainers(fs, view, got, items)) { walkContainers(fs, items, col); return true; }
    // a List that holds containers (`my $l = ($x, 5)`, a raw slurpy), each item its own
    if (Value l; loopTakes(fs) == 2 && ((l = got).holdsContainers() || (viewed(fs->list.get(), l) && l.holdsContainers())) && l.t == VT::Array &&
                 l.arr() && l.isList && !got.itemized && !l.ext()) {
        for (auto& x : *l.arr()) items.push_back(isContainerElem(x) ? x : fixedValue(x));
        walkContainers(fs, items, col);
        return true;
    }
    return false;
}
bool Interpreter::sourceContainers(ForStmt* fs, LoopView& view, Value& got, ValueList& items) {
    Expr* e = fs->list.get();
    if (e->kind == NK::ListExpr) {
        auto* l = static_cast<ListExpr*>(e);
        if (l->userComma || !namesPlaces(l->items)) { got = eval(e); return false; }
        if (!listContainers(l->items, items, got)) return false;
        return true;
    }
    if (e->kind == NK::Index && sliceKey(static_cast<Index*>(e)->index.get()) && sliceContainers(static_cast<Index*>(e), items)) return true;
    if (Value c; e->kind == NK::Index && static_cast<Index*>(e)->isHash && singleDims(static_cast<Index*>(e)) &&
                 namedByDims(static_cast<Index*>(e), got, c) == Named::Found) {
        items.push_back(std::move(c));
        return true;
    }
    if (e->kind == NK::Call && static_cast<Call*>(e)->name == "flat" && !static_cast<Call*>(e)->callee && !tctx().cur->find("&flat")) {
        for (auto& a : static_cast<Call*>(e)->args) {
            if (viewContainers(a.get(), items)) continue;
            Value v, c;
            const Named how = namedContainer(a.get(), v, c);
            const bool walks = !v.itemized && (v.t == VT::Array || v.t == VT::Range || v.t == VT::Hash || v.t == VT::Object);
            if (how == Named::Found && !walks) { items.push_back(std::move(c)); continue; }
            if (isEndlessTailSource(v)) { got = lazyTailOver(heldValues(items), v); return false; }
            ValueList as{v};
            for (auto& x : (*builtinPtr("flat"))(*this, as).flatten()) items.push_back(fixedValue(x));
        }
        return true;
    }
    if ((fs->vars.size() > 1 && !(e->kind == NK::MethodCall && static_cast<MethodCall*>(e)->method == "kv")) ||
        (!fs->params.empty() && e->kind != NK::VarExpr))
        if (viewContainers(e, items)) return true;
    if (e->kind == NK::MethodCall && (view.e || static_cast<MethodCall*>(e)->method == "first"))   // (`f().first(…)`, `@g[0].head`: one element, its own)
        if (const std::string& m = static_cast<MethodCall*>(e)->method; m == "first" || m == "head" || m == "tail")
            if (auto v = endsArrayView(e); v && v->second.size() == 1) {
                Value home = Value::array(); home.setArr(v->first);
                const Value& el = (*v->first)[v->second[0]];
                const Value guard = elemLoopGuard(e);
                items.push_back(isContainerElem(el) ? el : makeArraySlotProxy(v->first, v->second[0], nativeLoopElemType(home, e), &guard));
                return true;
            }
    if (view.e) { got = view.source(e); return false; }
    if (e->kind == NK::Range || (e->kind == NK::VarExpr && static_cast<VarExpr*>(e)->name[0] != '$')) { got = eval(e); return false; }
    Value cont;
    const Named how = namedContainer(e, got, cont);
    if (how == Named::Unknown) return false;
    // One item, or something to iterate? A Scalar holds one, whatever it is; so
    // is any value that is itemized or is nothing to walk.
    const bool walks = got.t == VT::Array || got.t == VT::Hash || got.t == VT::Range || got.t == VT::Object || got.t == VT::Code ||
                       got.t == VT::Match || (got.t == VT::Str && !got.hashKind.empty());
    // (`$x := @a` and a typed parameter hold theirs bare: what the value is says)
    const auto* ve = e->kind == NK::VarExpr ? static_cast<const VarExpr*>(e) : nullptr;
    const bool listy = got.t == VT::Array || got.t == VT::Range || (got.t == VT::Hash && got.hashKind.empty());
    const bool bare = ve && (ve->bareParam || valueBoundVar(ve->name) || (listy && !got.itemized && nameLetterAt(ve->name, 1)));   // (…and so does an `is raw` one)
    const bool scalar = how == Named::Found && ve && ve->name != "$_" && ve->name[1] != '.' && !bare;
    if (bare && walks && !(listy && got.itemized)) return false;
    if (walks && !got.itemized && !scalar && !(e->kind == NK::Index && how == Named::Found && got.t != VT::Array && got.t != VT::Hash && got.t != VT::Range))
        return false;
    items.push_back(how == Named::Found ? std::move(cont) : fixedValue(got));
    return true;
}

void Interpreter::walkContainers(ForStmt* fs, ValueList& items, ValueList* col) {
    const size_t nv = !fs->params.empty() ? fs->params.size() : fs->vars.empty() ? 1 : fs->vars.size();
    auto heldIn = [&](const Value& c) { return c.isCell() ? *c.cellS() : deproxy(c); };
    auto bind = [&](Env* sc, size_t k, const Value& item) {
        static const std::string kTopic = "$_";
        const std::string& nm = fs->vars.empty() ? kTopic : fs->vars[k];
        const unsigned char tr = k < fs->varTraits.size() ? fs->varTraits[k] : 0;
        const bool held = item.isCell() || isProxy(item), whole = wholeProxy(item);
        const bool raw = fs->vars.empty() || (tr & ForStmt::VT_RAW) || ascii::isalpha((unsigned char)nm[0]) || nm[0] == '_';
        if (!raw && (tr & ForStmt::VT_RW) && (item.immutableBind || whole)) refuseRwValue(nm, heldIn(item));
        if (whole && nm[0] == '$' && raw) { sc->define(nm, wholeTopic(heldIn(item), sc)); return; }
        if (raw || ((tr & ForStmt::VT_RW) && (held || !item.readonly))) { sc->define(nm, item); return; }
        Value v = held ? heldIn(item) : item;
        v.immutableBind = false;
        if (nm[0] == '$') { itemizeScalar(v); paramTakesValue(*this, v); v.readonly = true; if (v.natBits()) dropNativeTags(v); }
        else if (v.t == VT::Array || v.t == VT::Hash) v.itemized = v.readonly = false;
        sc->define(nm, std::move(v));
    };
    if (fs->modifier && fs->vars.empty()) {   // (no scope of its own: `my` in the statement leaks out)
        struct TopicBack {
            std::shared_ptr<Env> env; bool had; Value was; bool bindsArray;
            ~TopicBack() { if (env->ex) env->ex->topicBindsArray = bindsArray; if (had) env->vars["$_"] = was; else env->vars.erase("$_"); }
        } back{tctx().cur, tctx().cur->vars.count("$_") != 0, Value::any(), tctx().cur->ex && tctx().cur->ex->topicBindsArray};
        if (back.had) back.was = back.env->vars["$_"];
        for (size_t i = 0; i < items.size(); i++) {
            const bool whole = wholeProxy(items[i]);
            back.env->vars["$_"] = whole ? wholeTopic(heldIn(items[i]), back.env.get()) : items[i];
            if (!runLoopBody(fs->body.get(), back.env, fs->label, i == 0, i + 1 == items.size(), col)) break;
        }
        return;
    }
    for (size_t i = 0; i < items.size(); i += nv) {
        if (i + nv > items.size())
            throw RakuError{Value::typeObj("X::AdHoc"), "Too few positionals passed; expected " + std::to_string(nv) +
                                                        " arguments but got " + std::to_string(items.size() - i)};
        auto scope = makeSlabShared<Env>();
        scope->parent = tctx().cur;
        attachBlockPad(fs->body.get(), scope.get());
        if (fs->params.empty()) for (size_t k = 0; k < nv; k++) bind(scope.get(), k, items[i + k]);
        else {
            ValueList row;
            bool anyRw = false;   // (`<->` marks the loop, not the Params)
            for (auto& p : fs->params) anyRw = anyRw || p.isRw;
            for (size_t k = 0; k < nv; k++) { row.push_back(heldIn(items[i + k])); row.back().namedArg = false; }
            bindParams(fs->params, row, scope, false, /*blockParams=*/true);
            for (size_t k = 0; k < nv; k++) {
                const Param& p = fs->params[k];
                const bool rw = p.isRw || (fs->rwVars && !anyRw);
                if (p.isCopy || !(rw || namesContainer(p))) continue;
                const Value& item = items[i + k];
                if (rw && item.immutableBind) refuseRwValue(p.name, item);
                if (Value* v = scope->localRaw(p.name)) *v = item;
            }
        }
        if (!runLoopBody(fs->body.get(), scope, fs->label, i == 0, i + nv >= items.size(), col)) break;
    }
}

// ---- an Array or a Hash as a whole, as the target of an assignment --------
// `@(X) = …`, `%(X) = …`, a zen slice `X[] = …`, `X{} = …`, `X.list = …`,
// `X.hash = …`: the store goes into the container X answers, and whatever else
// holds it sees the new contents. X runs once. 0: no such target.
char Interpreter::wholeTarget(Expr* t, Value& held) {
    Expr* in = nullptr;
    char want = 0;   // ('*': a zen slice is whichever its value is)
    if (t->kind == NK::Unary) {
        auto* u = static_cast<Unary*>(t);
        want = opEq(u->op, "ctx@") ? '@' : opEq(u->op, "ctx%") || opEq(u->op, "ctx%{}") ? '%' : opEq(u->op, "decont") ? '*' : 0;
        in = u->operand.get();
    }
    else if (t->kind == NK::MethodCall) {
        auto* mc = static_cast<MethodCall*>(t);
        if (!plainCall(mc) || !mc->args.empty()) return 0;
        want = opEq(mc->method, "list") ? '@' : opEq(mc->method, "hash") ? '%' : 0;
        in = mc->inv.get();
    }
    if (!want || !in) return 0;
    held = deproxy(eval(in));
    held.itemized = held.readonly = held.immutableBind = false;
    if (held.t == VT::Object && held.obj()) {
        if (t->kind == NK::MethodCall) return 0;   // (its own `list`)
        if (held.obj()->cls && held.obj()->cls->findMethod("STORE")) return 'S';
        if (held.obj()->hasBoxed && selfContainer(held.obj()->boxed())) held = held.obj()->boxed();
    }
    const char is = selfContainer(held);
    if (is && (want == '*' || is == want)) return is;
    if (want == '*' && held.t == VT::Hash && (held.hashKind == "SetHash" || held.hashKind == "BagHash" || held.hashKind == "MixHash")) return '%';
    if (want == '%') { held = Value::makeHash(); return '%'; }   // (`%(X)` made a Hash of it, which nobody holds)
    throwTypedV("X::Assignment::RO", {{"typename", Value::str(held.typeName())}, {"value", held}},
                "Cannot modify an immutable " + held.typeName() + " (" + held.gist() + ")");
    return 0;
}
// …filled as `@a = …` and `%h = …` fill theirs (arrayStore, hashStore): the
// element type, default and shape are the container's own.
void Interpreter::storeWhole(Value& held, char sigil, Value rhs, bool item) {
    if (sigil == 'S') { methodCall(held, "STORE", ValueList{rhs}); return; }
    Value to = held;   // (shares its storage)
    if (sigil == '%') {
        hashStore(to, rhs, true, "");
        if (to.hash() && held.hash() && to.hash() != held.hash()) *held.hash() = *to.hash();
        return;
    }
    if (held.shape() && !held.shape()->empty()) { rtShapedStore(to, coerceArray(rhs), held.ofType()); return; }
    refuseLazyNative(to, rhs);
    arrayStore(to, rhs, true, item, "");
    if (to.arr() && held.arr() && to.arr() != held.arr()) *held.arr() = *to.arr();
}

}  // namespace rakupp
