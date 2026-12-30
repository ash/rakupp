// HeldPlaces.cpp — what finding a place runs, runs once
//
// `@g[k()][0] = 5` reaches its element several times over: evalAssign asks what
// kind of container `@g[k()]` is before it resolves the element, `++` asks the
// same, `.push` reads its invocant and then its slot, a call reads an argument
// and then links an `is rw` parameter to it. Each of those evaluates the
// subscripts below the place again, so `k` ran two or three times, and
// `@a[$i++][$i++] = 9` wrote to a row nobody named.
//
// So an operation that looks at a place more than once holds it first: the
// value of every key on the way to the place, and of every call or method the
// way starts from, is taken once, left to right, and eval() answers those
// nodes from what is held (takeParkedSubscript) until the operation is over.
// Only nodes that can run code are held; a place made of variables and
// literals costs one test.
//
// What stays true: an entry answers for its node in the frame that held it, so
// a recursion through the same statement holds its own.
#include "HeldPlaces.h"
#include "Interpreter.h"
#include "InterpreterParts.h"

#include <charconv>
#include <exception>
#include <memory>
#include <unordered_set>

namespace rakupp {

bool containerName(const Expr* e) {
    if (!e || e->kind != NK::VarExpr) return false;
    auto* v = static_cast<const VarExpr*>(e);
    const std::string& n = v->name;
    if (v->declare || v->viaPseudoPkg || n.size() < 2 || n[0] != '$') return false;
    const unsigned char c = (unsigned char)n[1];
    return c >= 0x80 || ascii::isalpha(c) || c == '_' || c == '/' || c == '!' || c == '*';
}
bool quietLeaf(const Expr* e) {   // (whatever this answers no for only puts a reading off)
    return e->kind == NK::IntLit || e->kind == NK::StrLit || e->kind == NK::NumLit ||
           (e->kind == NK::VarExpr && !static_cast<const VarExpr*>(e)->declare);
}
bool variableReadLate(const std::vector<ExprPtr>& items, size_t i) {
    if (!containerName(items[i].get())) return false;
    for (size_t j = i + 1; j < items.size(); j++) if (!quietLeaf(items[j].get())) return true;
    return false;
}

// No for literals, variables, closures (made, not run) and the built-in operators over them.
bool quietExpr(const Expr* e) {
    if (!e) return true;
    auto all = [](const std::vector<ExprPtr>& v) {
        for (auto& x : v) if (!quietExpr(x.get())) return false;
        return true;
    };
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit: case NK::AllomorphLit:
        case NK::NameTerm: case NK::SelfTerm: case NK::Whatever: case NK::BlockExpr: return true;
        case NK::VarExpr: return !static_cast<const VarExpr*>(e)->declare;
        case NK::InterpStr: return all(static_cast<const InterpStr*>(e)->parts);
        case NK::ListExpr: return all(static_cast<const ListExpr*>(e)->items);
        case NK::ArrayLit: return all(static_cast<const ArrayLit*>(e)->items);
        case NK::Range: {
            auto* r = static_cast<const RangeExpr*>(e);
            return quietExpr(r->from.get()) && quietExpr(r->to.get());
        }
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(e);
            static const std::unordered_set<std::string> plain = {"+", "-", "~", "?", "!", "^", "so", "not"};
            return !u->postfix && plain.count(u->op) && quietExpr(u->operand.get());
        }
        case NK::Binary: {
            auto* b = static_cast<const Binary*>(e);
            static const std::unordered_set<std::string> plain = {
                "+", "-", "*", "/", "%", "**", "~", "x", "div", "mod", "+&", "+|", "+^", "+<", "+>",
                "==", "!=", "<", ">", "<=", ">=", "eq", "ne", "lt", "gt", "le", "ge", "min", "max", "&&", "||", "//"};
            return plain.count(b->op) && quietExpr(b->lhs.get()) && quietExpr(b->rhs.get());
        }
        case NK::Ternary: {
            auto* t = static_cast<const Ternary*>(e);
            return quietExpr(t->cond.get()) && quietExpr(t->then.get()) && quietExpr(t->els.get());
        }
        case NK::Index: {   // (a class of the program's own may count its AT-KEYs: the key is not held for that)
            auto* ix = static_cast<const Index*>(e);
            return ix->adverb.empty() && quietExpr(ix->base.get()) && quietExpr(ix->index.get());
        }
        default: return false;
    }
}
static bool callNode(const Expr* e) {
    return e->kind == NK::Call || e->kind == NK::ArrayLit ||
           (e->kind == NK::MethodCall && !static_cast<const MethodCall*>(e)->mutate);
}
// `(…)`, `$(…)`, `@(…)`, and the target of `temp @a[k()] = 5`: the place inside
static Expr* placeInside(const Expr* e) {
    if (e->kind == NK::Assign) return static_cast<const Assign*>(e)->target.get();
    if (e->kind == NK::ListExpr) {
        auto* l = static_cast<const ListExpr*>(e);
        return l->items.size() == 1 ? l->items[0].get() : nullptr;
    }
    if (e->kind == NK::Unary) {
        auto* u = static_cast<const Unary*>(e);
        if (!u->postfix && (u->op == "ctx$" || u->op == "ctx@" || u->op == "ctx%" || u->op == "item")) return u->operand.get();
    }
    return nullptr;
}

int placeRuns(const Expr* e, bool calls) {
    switch (e->kind) {
        case NK::Index: {
            auto* ix = static_cast<const Index*>(e);
            signed char r = ix->placeRuns;
            if (r < 0) {
                const Expr* b = ix->base.get();
                const bool way = b && (b->kind == NK::ArrayLit ? !quietExpr(b) : callNode(b) || placeRuns(b, false));
                ix->placeRuns = r = (way ? 1 : 0) | (quietExpr(ix->index.get()) ? 0 : 2);
            }
            return r;
        }
        case NK::MethodCall: {
            const Expr* inv = static_cast<const MethodCall*>(e)->inv.get();
            return inv && ((calls && callNode(inv)) || placeRuns(inv, calls)) ? 1 : 0;
        }
        case NK::Ternary: return quietExpr(static_cast<const Ternary*>(e)->cond.get()) ? 0 : 1;
        default: {
            const Expr* in = placeInside(e);
            return in ? placeRuns(in, calls) : 0;
        }
    }
}

// Is `method` one that hands back a container? (A MULTI is when any candidate
// is: the dispatch picks which, and one that is not falls back to the held
// value — Red's column methods `multi method num1(Mu:U:) is rw` return a Proxy.)
bool Interpreter::answersPlace(ClassInfo& cls, const std::string& method) {
    Value* m = cls.findMethodForCall(method);
    if (!m || m->t != VT::Code || !m->code()) return false;
    if (m->code()->ci().retRw) return true;
    if (m->code()->ci().isMultiDispatcher)
        for (auto& c : m->code()->cold().candidates)
            if (c.t == VT::Code && c.code() && c.code()->ci().retRw) return true;
    return false;
}
// `$o.w[0] = 5` with `method w is rw`: the method answers the place itself, so
// it is called for that. An undefined one is made the container the subscript
// is about to make of it, which can then be held.
bool Interpreter::heldRwMethod(Expr* e, char grows, Value& out) {
    if (e->kind != NK::MethodCall) return false;
    auto* mc = static_cast<MethodCall*>(e);
    if (mc->meta || mc->hyper || mc->methodExpr || (mc->inv->kind != NK::VarExpr && mc->inv->kind != NK::SelfTerm)) return false;
    const Value inv = eval(mc->inv.get());
    if (inv.t != VT::Object || !inv.obj() || !inv.obj()->cls || !answersPlace(*inv.obj()->cls, mc->method)) return false;
    Value* p = lvalue(e, /*asInvocant=*/true);
    if (!p) return false;
    if (p->t == VT::Any && !p->readonly) {
        raceW(p) = grows == '%' ? Value::makeHash() : Value::array();
        if (scalarSlotExpr(e)) p->itemized = true;
    }
    out = p->hashKind == "Proxy" ? deproxy(*p) : *p;
    return true;
}
void Interpreter::holdValue(Expr* e, bool later, char grows) {
    const Env* frame = tctx().cur.get();
    for (auto& p : pendingSubscripts())
        if (p.e == e && p.frame == frame) return;   // (an operation around this one holds it)
    Value v;
    if (!later && !(grows && heldRwMethod(e, grows, v))) v = reusable(eval(e));
    parkSubscript(e, std::move(v), later ? Parked::Due : Parked::Kept);
}
// (a Seq is read once: kept, it has to give its values again)
Value Interpreter::reusable(Value v) {
    if (v.t == VT::Array && v.isList && v.seqTok()) seqUse(v, SeqUse::Cache);
    return v;
}
static void keyNodes(Expr* k, PlaceNodes& out) {
    if (quietExpr(k)) return;
    if (k->kind == NK::ListExpr) { for (auto& x : static_cast<ListExpr*>(k)->items) keyNodes(x.get(), out); return; }
    if (k->kind == NK::Range) {
        auto* r = static_cast<RangeExpr*>(k);
        keyNodes(r->from.get(), out);
        keyNodes(r->to.get(), out);
        return;
    }
    out.push_back({k, true, 0});
}
void placeNodes(Expr* e, bool ownKey, PlaceNodes& out) {
    auto way = [&](Expr* b, char grows) {
        if (!b) return;
        if (!callNode(b)) { placeNodes(b, true, out); return; }
        if (b->kind == NK::MethodCall) placeNodes(b, true, out);
        if (b->kind != NK::ArrayLit || !quietExpr(b)) out.push_back({b, false, grows});
    };
    switch (e->kind) {
        case NK::Index: {
            auto* ix = static_cast<Index*>(e);
            way(ix->base.get(), ix->isHash ? '%' : '@');
            if (ownKey) keyNodes(ix->index.get(), out);
            return;
        }
        case NK::MethodCall: way(static_cast<MethodCall*>(e)->inv.get(), 0); return;
        case NK::Ternary: keyNodes(static_cast<Ternary*>(e)->cond.get(), out); return;
        default: if (Expr* in = placeInside(e)) placeNodes(in, ownKey, out);
    }
}
// `later` leaves each node to be taken when it is first evaluated: an argument
// waits its turn.
void Interpreter::holdPlace(Expr* e, bool ownKey, bool later) {
    if (e->kind == NK::Index && ownKey && placeRuns(e, false) == 2) {   // (`%h{$x.name}`: the one key)
        Expr* k = static_cast<Index*>(e)->index.get();
        if (k->kind != NK::ListExpr && k->kind != NK::Range) return holdValue(k, later);
    }
    PlaceNodes nodes;
    placeNodes(e, ownKey, nodes);
    for (size_t i = 0; i < nodes.n; i++) holdValue(nodes[i].e, later, nodes[i].grows);
}
void Interpreter::HeldPlace::place(Expr* e, bool ownKey, bool calls) {
    if (!(placeRuns(e, calls) & (ownKey ? 3 : 1))) return;
    open();
    I.holdPlace(e, ownKey, false);
}

// Which of a call's arguments are places found by running code: such a call
// holds them, each when its turn comes, for the parameter that takes it `is rw`
// and for the built-ins that read a place and write it (cas, push, ⚛++, temp).
static bool argPlaces(const std::vector<ExprPtr>& args) {
    for (auto& a : args) if (a && placeRuns(a.get(), false)) return true;
    return false;
}
void Interpreter::holdArgs(const std::vector<ExprPtr>& args) {
    for (auto& a : args) if (a && placeRuns(a.get(), false)) holdPlace(a.get(), true, true);
}
void Interpreter::HeldPlace::args(const Call* c) {
    if (c->placeArgs < 0) c->placeArgs = (argPlaces(c->args) ? 1 : 0) | (I.readsContainers(c) ? 2 : 0);
    if (c->placeArgs == 1) { open(); I.holdArgs(c->args); }
}
// …and a method's: `.=`, and the methods that change the container they are
// called on, go back to the invocant's slot after reading it.
int Interpreter::methodPlaces(const MethodCall* mc) {
    if (mc->places < 0) {
        static const std::unordered_set<std::string> changes = {
            "push", "append", "unshift", "prepend", "pop", "shift", "splice", "reallocate", "subst-mutate",
            "make", "freeze", "ASSIGN-POS", "ASSIGN-KEY", "BIND-POS", "BIND-KEY", "AT-POS", "AT-KEY"};
        const bool inv = mc->inv && (mc->mutate || mc->methodExpr || changes.count(mc->method) ||
                                     mc->method.rfind("write-", 0) == 0 || touched(Touch::Ext)) &&
                         placeRuns(mc->inv.get(), mc->mutate);
        mc->places = (inv ? 1 : 0) | (argPlaces(mc->args) ? 2 : 0) | (readsContainers(mc) ? 4 : 0);
    }
    return mc->places;
}
void Interpreter::HeldPlace::method(const MethodCall* mc) {
    const int p = I.methodPlaces(mc);
    if (!p || (p & 4)) return;
    open();
    if (p & 1) I.holdPlace(mc->inv.get(), true, false);
    if (p & 2) I.holdArgs(mc->args);
}

// eval()'s question: is this node's value held? (Newest first. An entry of a
// frame further out than the running call's is nobody's here.)
Interpreter::ParkedSubscript* Interpreter::parkedFor(const Expr* e) {
    auto& parked = pendingSubscripts();
    ExecContext& t = tctx();
    const Env* frame = t.cur.get();
    const size_t depth = t.callFrames.size();
    for (size_t i = parked.size(); i-- > 0;) {
        ParkedSubscript& p = parked[i];
        if (p.frame == frame) { if (p.e == e) return &p; }
        else if (p.depth < depth) return nullptr;
    }
    return nullptr;
}
bool Interpreter::takeParkedSubscript(const Expr* e, Value& out) {
    ParkedSubscript* p = parkedFor(e);
    if (!p || p->how == Parked::Running) return false;
    if (p->how == Parked::Once) {
        out = std::move(p->v);
        auto& parked = pendingSubscripts();
        parked.erase(parked.begin() + (p - parked.data()));
        pendingSubscriptsAny_.fetch_sub(1, std::memory_order_relaxed);
        return true;
    }
    if (p->how == Parked::Due) {
        p->how = Parked::Running;   // (its own evaluation comes back here)
        try { out = reusable(eval(const_cast<Expr*>(e))); }
        catch (...) { if ((p = parkedFor(e))) p->how = Parked::Due; throw; }
        if ((p = parkedFor(e))) { p->v = out; p->how = Parked::Kept; }
        return true;
    }
    out = p->place ? *p->place : p->v;
    return true;
}
// …and lvalue()'s, of a call the way to a place starts from: what it answered,
// when that is a container, whose storage the copy shares. Anything else (an
// undefined value an `is rw` method hands out) has to be found where it lives.
Value* Interpreter::heldCallPlace(const Expr* e) {
    ParkedSubscript* p = parkedFor(e);
    if (!p || p->how != Parked::Kept) return nullptr;
    if (p->place) return p->place.get();
    const Value& v = p->v;
    if (!((v.t == VT::Array && v.arr()) || (v.t == VT::Hash && v.hash() && v.hashKind != "Proxy") || (v.t == VT::Object && v.obj())))
        return nullptr;
    p->place = makePayload<Value>(std::move(p->v));
    return p->place.get();
}

// `C[k] op= v`: the element is made last.
//
// `@a[5] += die` made @a[5] and then died, and `@a[3] += @a.elems` counted the
// element it was about to make. In Rakudo an element that is not there is a
// container of its own until the operation stores into it, and one of a native
// array is read when the operation reads it. So where the full path is about to
// make an element, or takes one of a native array, the right side runs first,
// with every key of the place as it was before it. One that is there already
// is found first, as ever: the right side may put another in its place
// (ElemHome). What is made and then refused (`@a[5] += 'abc'`) is taken back.
//
// What find() learns on its way: the keys it evaluated, and the deepest
// container that is there with the element of it that comes next. Pointers and
// values it has anyway: most elements are there, and need no more.
struct Interpreter::LateElem::Way {
    static constexpr int kKeys = 4;
    Expr* e[kKeys]; Value k[kKeys]; int n = 0;
    Value* at = nullptr;     // the place, when it is There and has a Value of its own
    Value* home = nullptr;   // …the container it is, or would be, an element of
    Value* undef = nullptr;  // …which holds an undefined value there, about to become a container
    size_t had = 0; long long pos = -1;
    bool native = false;
};
struct Interpreter::LateElem::Note {
    Value home, prev; size_t had = 0; long long pos = -1; std::string key; Value* root = nullptr;
    bool armed = false, fresh = false, putBack = false; int unwinding = 0;
    const Assign* holds = nullptr; const Assign* of = nullptr; Value ofRhs;
};
// Where the place `e` names is. Nothing is made, and no code runs that has not
// run (the calls and the keys on the way are held). Unknown is any container
// with rules of its own, which stays as it was.
Interpreter::LateElem::Is Interpreter::LateElem::find(Expr* e, Way& w) {
    w.at = nullptr;
    if (e->kind != NK::Index) {
        if (e->kind != NK::VarExpr && !I.parkedFor(e)) return Unknown;
        if (e->kind == NK::VarExpr) {
            auto* v = static_cast<VarExpr*>(e);
            if (v->declare) return Unknown;
            w.at = I.padPtr(v);
        }
        if (!w.at) try { w.at = I.lvalue(e, /*asInvocant=*/true); } catch (RakuError&) { return Unknown; }
        return w.at ? There : Unknown;
    }
    auto* ix = static_cast<Index*>(e);
    if (ix->zen || !ix->adverb.empty() || !ix->index || !ix->base) return Unknown;
    Is is = find(ix->base.get(), w);
    if (is == Unknown) return Unknown;
    Value* c = w.at;
    w.at = nullptr;
    // one key into `c` (null once something on the way is missing)
    auto step = [&](Expr* ke) -> Is {
        if (ke->kind == NK::Whatever || ke->kind == NK::Range || ke->kind == NK::ArrayLit) return Unknown;
        if (is == There) {
            if (!c) return Unknown;
            if (c->t == VT::Object) c = boxedElems(c, ix->isHash);   // (an object of `class H is Hash`: its own Hash)
            if (c->readonly || c->isCell()) return Unknown;
            if ((c->t == VT::Any && !c->isHole()) || (c->t == VT::Type && c->s == "Any")) { is = Missing; if (w.home) w.undef = c; else w.home = c; }
            else if (ix->isHash ? c->t != VT::Hash || !c->hash() : c->t != VT::Array || c->isList || (c->pk_ != PK::List && c->pk_ != PK::Packed))
                return Unknown;
            else if (!c->hashKind.empty() || (c->x_ && (c->ext() || c->shape() || c->elemView() || !c->enumName().empty()))) return Unknown;
        }
        // (a key parked to be read once is read here, and again by lvalue())
        if (ParkedSubscript* p = I.parkedFor(ke); p && p->how == Parked::Once) p->how = Parked::Kept;
        Value k = I.subscriptKey(ke);
        if (k.t == VT::Array || k.t == VT::Range || k.t == VT::Whatever) return Unknown;   // (a slice)
        const bool code = k.t == VT::Code;
        if (code && (ix->isHash || !k.code() || !k.code()->ci().isWhateverCode)) return Unknown;
        PackedArr* const pa = is == There && !ix->isHash && c->packedLive() ? c->packed() : nullptr;
        const size_t n = is != There ? 0 : ix->isHash ? c->hash()->size() : pa ? pa->w.size() : c->arr()->size();
        if (code) k = I.whateverPos(k, (long long)n);
        if (!ix->isHash && (k.t != VT::Int || k.big() || k.i < 0)) return Unknown;
        // (`=` hands its own key over as the container it is, read when it stores)
        if (ke->kind != NK::IntLit && ke->kind != NK::StrLit && !(e == stores && ke->kind == NK::VarExpr)) {
            if (w.n == Way::kKeys) return Unknown;
            w.e[w.n] = ke; w.k[w.n++] = k;
        }
        if (is != There) return is;
        w.home = c; w.had = n; w.pos = -1;
        if (ix->isHash) {
            w.native = false;
            char buf[24];
            std::string made;
            const bool plain = !k.x_ && k.hashKind.empty() && !c->objKeyed;
            const std::string_view key =
                plain && k.t == VT::Int && k.pk_ == PK::None ? std::string_view(buf, (size_t)(std::to_chars(buf, buf + sizeof buf, (long long)k.i).ptr - buf))
                : plain && k.t == VT::Str && !k.s.empty() && *k.s.c_str() != '\x01' ? std::string_view(k.s.str()) : std::string_view(made = hashSubKey(k, c));
            auto it = c->hash()->find(key);
            if (it == c->hash()->end()) { c = nullptr; return Missing; }
            c = &it->second;
            return There;
        }
        w.native = (c->pk_ == PK::Packed && !c->packed()->selfPacked) || (c->x_ && !c->ofType().empty() && isNativeTypeName(c->ofType()));
        if (k.i >= (long long)n) { c = nullptr; return Missing; }
        w.pos = k.i;
        if (pa) { c = nullptr; return There; }
        c = &(*c->arr())[(size_t)k.i];
        if (c->isHole()) { c = nullptr; return Missing; }
        return There;
    };
    if (ix->multiDim) {
        if (ix->index->kind != NK::ListExpr) return Unknown;
        for (auto& d : static_cast<ListExpr*>(ix->index.get())->items) if ((is = step(d.get())) == Unknown) return Unknown;
    }
    else if (ix->index->kind == NK::ListExpr) return Unknown;
    else is = step(ix->index.get());
    w.at = c;
    return is;
}
Interpreter::LateElem::Note& Interpreter::LateElem::noted() { if (!note) note = new Note; return *note; }
// the keys as they are now, whatever the right side does to its variables (`*-1` as the position it names)
void Interpreter::LateElem::hold(Way& w) {
    for (int i = 0; i < w.n; i++) {
        if (ParkedSubscript* p = I.parkedFor(w.e[i])) { p->v = std::move(w.k[i]); p->how = Parked::Kept; }
        else I.parkSubscript(w.e[i], std::move(w.k[i]), Parked::Kept);
    }
}
void Interpreter::LateElem::about(Expr* target) {
    Way w;
    const Is is = find(target, w);
    about(is, w);
}
void Interpreter::LateElem::about(Is is, Way& w) {
    const bool fresh = missing && is == There && w.at && w.home && !w.native && !w.home->elemDefault();
    if (is != Missing && !fresh) return;
    Note& n = noted();
    n.fresh = fresh; n.armed = true;
    n.unwinding = std::uncaught_exceptions();
    if (w.home->t == VT::Any || w.home->t == VT::Type) {   // an undefined value on the way: it is one again
        n.root = w.home;
        return;
    }
    n.home = *w.home; n.had = w.had; n.pos = w.pos;
    Value* const was = w.at ? w.at : w.undef;
    n.putBack = was;
    if (was) n.prev = *was;
    else if (w.pos >= 0 && !n.home.packedLive()) n.prev = Value::hole();
    if (was && n.home.t == VT::Hash) for (auto& kv : *n.home.hash()) if (&kv.second == was) { n.key = kv.first; break; }
}
void Interpreter::LateElem::rhsFirst(Assign* a) {
    if (a->op.size() == 1) stores = a->target.get();
    Way w;
    const Is is = find(a->target.get(), w);
    missing = is == Missing;
    if (!missing && !(is == There && w.native)) return;
    ExecContext& t = tctx();
    if (t.heldRhsFor == a || quietLeaf(a->value.get())) {   // (nothing runs before the element is made)
        if (missing) { about(is, w); hold(w); }
        return;
    }
    hold(w);
    Value v = a->op.size() == 1 ? I.evalValueOf(a->value.get()) : I.eval(a->value.get());
    Note& n = noted();
    n.holds = a; n.of = t.heldRhsFor; n.ofRhs = std::move(t.heldRhs);
    t.heldRhs = std::move(v); t.heldRhsFor = a;
    about(a->target.get());
}
bool Interpreter::LateElem::holdMissing(Expr* target) {
    Way w;
    missing = find(target, w) == Missing;
    if (missing) hold(w);
    return missing;
}
// (the right side made one of that name: the operation has the container it was
// named with, which held nothing)
void Interpreter::LateElem::madeHere(Value* lv) { if (note->fresh && lv && !lv->readonly && !lv->isCell()) *lv = Value::any(); }
void Interpreter::LateElem::finish() {
    std::unique_ptr<Note> n(note);
    note = nullptr;
    if (n->holds) { ExecContext& t = tctx(); t.heldRhsFor = n->of; t.heldRhs = std::move(n->ofRhs); }
    if (!n->armed || std::uncaught_exceptions() <= n->unwinding) return;
    if (n->root) { if (!n->root->readonly) *n->root = Value::any(); return; }
    Value& home = n->home;
    if (home.t == VT::Hash && home.hash()) {
        if (n->putBack) { if (auto it = home.hash()->find(n->key); it != home.hash()->end()) it->second = std::move(n->prev); }
        else I.dropNewKeys(home, n->had);
    }
    else if (home.t == VT::Array) {
        if (home.packedLive()) { if (home.packed()->w.size() > n->had) home.packed()->w.resize(n->had); }
        else if (ValueList* l = home.arr()) {
            if (n->pos >= 0 && n->pos < (long long)l->size()) (*l)[(size_t)n->pos] = std::move(n->prev);
            if (l->size() > n->had) l->resize(n->had);
        }
    }
}
// The calls lvalue() answers before it looks any further
Value* Interpreter::callPlace(Expr* e, bool asInvocant) {
    // `$a.VAR.history = ()` — an attribute of a Proxy SUBCLASS (see proxyAttrSlot)
    if (e->kind == NK::MethodCall)
        if (Value* ps = proxyAttrSlot(static_cast<MethodCall*>(e))) return ps;
    if (anyPendingSubscripts() && maybeParked(e))
        if (Value* h = heldCallPlace(e)) return h;
    // `++temp $c` / `temp $x = …` inside an expression: the temp (or let)
    // saves the container, and what it answers is that container itself
    if (e->kind != NK::Call) return nullptr;
    auto* c = static_cast<Call*>(e);
    if ((c->name != "temp" && c->name != "let") || c->callee || c->args.size() != 1 || c->args[0]->kind != NK::VarExpr)
        return nullptr;
    eval(e);
    return lvalue(c->args[0].get(), asInvocant);
}

}  // namespace rakupp
