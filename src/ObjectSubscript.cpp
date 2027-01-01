// ObjectSubscript.cpp — a subscript of an object, where the program answers it
//
// A program's own `postcircumfix:<{ }>` (`<[ ]>`, `<{; }>`, `<[; ]>`) is one more
// candidate of the subscript operator. Everything a subscript does asks it
// first, through these routines: a read (evalIndex), a place to write (lvalue:
// `op=`, `++`, a list assignment, a bind) and `=` (evalAssignInner).
#include "ElemNode.h"
#include "Interpreter.h"
#include "InterpreterParts.h"

#include <exception>
#include <memory>

namespace rakupp {

void coerceElemValue(Interpreter& I, const std::string& want, Value& v, char how = 'o');   // InterpreterBinding.cpp

// `$obj{$k}` as the class itself answers it, with no operator of the program's asked
static ElemNode& coreElemNode(bool isHash) {
    static thread_local std::unique_ptr<ElemNode> nodes[2];
    auto& n = nodes[isHash];
    if (!n) { n = std::make_unique<ElemNode>(isHash ? "%h" : "@a", isHash); n->ix->coreOnly = true; }
    return *n;
}

Value* Interpreter::userSubscript(const Index* ix) {
    if (!ix->index || ix->zen || ix->coreOnly || (ix->multiDim && ix->index->kind != NK::ListExpr)) return nullptr;
    Value* fn = extFindRoutine(ix->isHash ? (ix->multiDim ? "&postcircumfix:<{; }>" : "&postcircumfix:<{ }>")
                                          : (ix->multiDim ? "&postcircumfix:<[; ]>" : "&postcircumfix:<[ ]>"));
    return fn && fn->t == VT::Code ? fn : nullptr;
}
Value Interpreter::userSubscriptKey(Index* ix) {
    if (ix->multiDim) {
        Value ixs = Value::array(); ixs.isList = true;
        for (auto& de : static_cast<ListExpr*>(ix->index.get())->items) ixs.arr()->push_back(eval(de.get()));
        return ixs;
    }
    Value k = subscriptKey(ix->index.get());
    if (k.t == VT::Array && ix->index->kind == NK::ArrayLit && ix->angleKey) k.isList = true;   // (`<a b>` is a List)
    return k;
}
// Index::adverb holds them joined by ':', each `name`, `!name`, `$var` (the
// variable's name and value) or `name?$var` (the variable's value)
void Interpreter::userSubscriptAdverbs(const Index* ix, ValueList& args) {
    auto valueOf = [&](const std::string& var) { Value* p = tctx().cur->find(var); return p ? *p : Value::any(); };
    for (size_t at = 0; at < ix->adverb.size();) {
        const size_t end = std::min(ix->adverb.find(':', at), ix->adverb.size());
        std::string name = ix->adverb.substr(at, end - at);
        at = end + 1;
        const bool off = !name.empty() && name[0] == '!';
        if (off) name.erase(0, 1);
        if (name.empty()) continue;
        Value v = Value::boolean(!off);
        if (const size_t q = name.find('?'); q != std::string::npos) { v = valueOf(name.substr(q + 1)); name.resize(q); }
        else if (name.size() > 1 && name[0] == '$') { v = valueOf(name); name.erase(0, 1); }
        Value adv = Value::pair(name, std::move(v)); adv.namedArg = true;
        args.push_back(std::move(adv));
    }
}
// Does one of its candidates take these arguments? Asked before the call, so
// that an error from inside the operator is never taken for "no candidate".
bool Interpreter::userSubscriptTakes(const Value& fn, const ValueList& args) {
    if (!fn.code()) return false;
    if (!fn.code()->ci().isMultiDispatcher) return scoreCandidate(fn, args) >= 0;
    for (auto& cand : fn.code()->cold().candidates)
        if (scoreCandidate(cand, args) >= 0) return true;
    return false;
}
// A read. Only an object, or a user class's type object, is offered to it: an
// Array, a Hash, a Str, a Buf and a CArray keep the built-in subscript, which is
// the hot path and what Rakudo's own narrower candidates win anyway. A call
// that matches no candidate is the built-in's, as Rakudo's `Any` candidate has it.
bool Interpreter::userSubscriptRead(Index* ix, const Value& base, Value& out) {
    if (base.t == VT::Object ? !base.obj() || !base.obj()->cls : base.t != VT::Type || !classes_.count(base.s)) return false;
    Value* fn = userSubscript(ix);
    if (!fn) return false;
    ValueList args{base, userSubscriptKey(ix)};
    userSubscriptAdverbs(ix, args);
    try { out = callCallable(*fn, args); }
    catch (RakuError& e) {
        if (isMultiNoMatch(e)) return false;
        throw;
    }
    return true;
}
// The container the operator answers for `$obj<k>`: a Proxy, or what an `is rw`
// or `is raw` one names. False when no operator takes the subscript, which is
// then the class's own. A plain value it answers is no target: an assignment
// refuses it, and a read through here still sees it.
bool Interpreter::userSubscriptPlace(Index* ix, const Value& base, Value*& place, bool asInvocant) {
    if (base.t != VT::Object || !base.obj() || !base.obj()->cls) return false;
    Value* fn = userSubscript(ix);
    if (!fn) return false;
    const Value op = *fn;
    ValueList args{base, userSubscriptKey(ix)};
    userSubscriptAdverbs(ix, args);
    if (!userSubscriptTakes(op, args)) {
        if (!ix->multiDim) parkSubscript(ix->index.get(), args[1]);   // (the class's own arm reads it next)
        return false;
    }
    static thread_local Value hold;
    ExecContext& t = tctx();
    struct WantG { ExecContext& t; int w; Value* o; ~WantG() { t.wantLvalue = w; t.lvalueOut = o; } } wg{t, t.wantLvalue, t.lvalueOut};
    t.wantLvalue = (int)t.callFrames.size() + 1;
    t.lvalueOut = nullptr;
    Value got = callCallable(op, std::move(args));
    Value* out = t.lvalueOut;
    if (out && !t.lvalueOutLocal) { place = out; return true; }
    hold = out ? *out : std::move(got);
    place = &hold;
    if (!out && !asInvocant && !(hold.t == VT::Hash && hold.hashKind == proxyKind())) noPlaceFor(t, hold);
    return true;
}
// `$obj<k> = v` where the program has such an operator. Rakudo calls it with
// the value as a third argument, except for `{ }` with an adverb; before
// 2026.12 an adverbed one was always assigned to what the two-argument
// candidate answers, and that is still what happens where no candidate takes
// three. Done: stored. Place: lvalue() has the container, whatever the key is.
// No: the class's own protocol stores it.
Interpreter::UserStore Interpreter::userSubscriptStore(Assign* a, const Value& base, Value& out, bool sink) {
    auto* ix = static_cast<Index*>(a->target.get());
    if (base.t != VT::Object || !base.obj() || !base.obj()->cls) return UserStore::No;
    Value* fn = userSubscript(ix);
    if (!fn) return UserStore::No;
    const Value op = *fn;
    const bool tried = tctx().heldRhsFor == a;   // (the value came back from below: no candidate took it)
    const bool direct = !tried && (ix->adverb.empty() || ix->angleKey);
    auto pass = [&] { if (ix->adverb.empty()) tctx().coreSubscriptOf = ix; return UserStore::No; };
    if (!direct && ix->adverb.empty()) return pass();
    ValueList args{base, userSubscriptKey(ix)};
    auto park = [&](Parked how) {
        if (!ix->multiDim) { parkSubscript(ix->index.get(), args[1], how); return; }
        auto& dims = static_cast<ListExpr*>(ix->index.get())->items;
        for (size_t d = 0; d < dims.size(); d++) parkSubscript(dims[d].get(), (*args[1].arr())[d], how);
    };
    if (direct) {
        bool three = false;   // (the value is not asked for when no candidate has room for it)
        auto room = [&](const Value& c) { three = three || (c.code() && codeArity(c) >= 3); };
        if (op.code() && op.code()->ci().isMultiDispatcher) for (auto& c : op.code()->cold().candidates) room(c);
        else room(op);
        if (three) {
            Value v = rhsValueOf(a);
            ValueList all{args[0], args[1], v};
            userSubscriptAdverbs(ix, all);
            if (userSubscriptTakes(op, all)) {
                Value r = callCallable(op, std::move(all));
                out = sink ? Value::any() : deproxy(r);
                return UserStore::Done;
            }
            ParkedSubscriptsScope parked{*this};
            park(Parked::Kept);
            elemStoreHeld(a, std::move(v), nullptr, Value(), out, sink);
            return UserStore::Done;
        }
        if (ix->adverb.empty()) { park(Parked::Once); return pass(); }
    }
    ValueList two = args;
    userSubscriptAdverbs(ix, two);
    park(Parked::Once);
    return userSubscriptTakes(op, two) ? UserStore::Place : UserStore::No;
}

// …for the targets whose base evalAssignInner's object arm does not resolve
// itself: an adverb, several dimensions, a call's result or a sigilless name
Interpreter::UserStore Interpreter::userSubscriptTarget(Assign* a, Value& out, bool sink) {
    auto* ix = static_cast<Index*>(a->target.get());
    const NK bk = ix->base->kind;
    if (!ix->index || !(ix->multiDim || !ix->adverb.empty() || bk == NK::Call || bk == NK::NameTerm)) return UserStore::No;
    Value* named = bk == NK::VarExpr ? tctx().cur->find(static_cast<VarExpr*>(ix->base.get())->name) : nullptr;
    if ((named && named->t != VT::Object && named->t != VT::Hash) || !userSubscript(ix)) return UserStore::No;   // (a Hash may be a Proxy)
    Value held = deproxy(eval(ix->base.get()));
    if (bk == NK::Call || bk == NK::MethodCall) parkSubscript(ix->base.get(), held, Parked::Kept);
    return userSubscriptStore(a, held, out, sink);
}

// The class has the method, or an attribute that handles it (`has %!s handles <AT-KEY>`)
static bool answersTo(const Value& obj, const char* method) {
    if (obj.obj()->cls->findMethod(method)) return true;
    for (ClassInfo* c = obj.obj()->cls.get(); c; c = c->parent.get())
        for (auto& at : c->attrs)
            for (auto& h : at.handles) if (h == method || h == "*") return true;
    return false;
}
// `$x := $obj<k>`, `$x := $obj[1]`: the name takes the container that the
// program's operator, AT-KEY or AT-POS answers, and the object stays what it is.
// A plain value they answer is bound as one. False: not an object's, or a slice
// or an adverb of the class's own, which is read like any other value.
bool Interpreter::bindObjectElem(Assign* a, const Value& base, Value& out) {
    const Value self = deproxy(base);
    if (self.t != VT::Object || !self.obj() || !self.obj()->cls) return false;
    auto* ix = static_cast<Index*>(a->value.get());
    tctx().lvalueNoPlace = false;
    Value* p = nullptr;
    Value bound;
    if (userSubscriptPlace(ix, self, p, /*asInvocant=*/false)) {
        bound = *p;
        tctx().lvalueNoPlace = !tctx().lvalueImmutable.empty();
        tctx().lvalueImmutable.clear();
    }
    else {
        if (ix->multiDim || !ix->adverb.empty() || !answersTo(self, ix->isHash ? "AT-KEY" : "AT-POS")) return false;
        Value k = subscriptKey(ix->index.get()), home = self;
        if (k.t == VT::Whatever || k.t == VT::Range || (k.t == VT::Array && !k.itemized) || isJunction(k)) { parkSubscript(ix->index.get(), k); return false; }
        if (!ix->isHash && k.t == VT::Code && k.code() && k.code()->ci().isWhateverCode)
            k = whateverPos(k, methodCall(home, "elems", ValueList{}).toInt());
        ElemScope scope(tctx(), coreElemNode(ix->isHash), home, k);
        tctx().lastLvalueElemType.clear();
        p = lvalue(coreElemNode(ix->isHash).ix);
        if (!p) return false;
        bound = *p;
    }
    const bool isPlace = bound.t == VT::Hash && bound.hashKind == proxyKind();
    if (std::exchange(tctx().lvalueNoPlace, false)) { if (!isPlace) bound.readonly = bound.immutableBind = true; }
    else if (bound.isCell()) bound = makeSharedCellProxy(bound.cellS());
    else if (!isPlace) {   // the slot itself: its value moves into a cell both reach
        PRef<Value> cell = makePayload<Value>(std::move(bound));
        bound = makeSharedCellProxy(cell);
        *p = bound;
        if (const std::string want = std::exchange(tctx().lastLvalueElemType, std::string()); !want.empty()) {   // (a typed container's: the name checks too)
            bound = Value::makeHash(); bound.hashKind = proxyKind();
            slotProxyPair(bound, [cell](Interpreter&, ValueList&) -> Value { return *cell; },
                [cell, want](Interpreter& I, ValueList& sa) -> Value {
                    Value v = sa.empty() ? Value::any() : sa[0];
                    coerceElemValue(I, want, v);
                    I.checkElemType(want, v, "");
                    return *cell = v;
                });
        }
    }
    *lvalue(a->target.get()) = bound;
    out = deproxy(bound);
    return true;
}

// `%h<a b> = 1, 2` and `@a[0, 1] = 1, 2` on an object: a store for each key, as
// the class does one. `{ }` calls its ASSIGN-KEY where it has one; anything
// else is written through what AT-KEY or AT-POS answers, which has to be a
// container (Rakudo's `[ ]` slice never calls ASSIGN-POS).
Value Interpreter::objectSliceStore(Value& obj, const Value& keys, const Value& rv, bool isHash, bool wholeSlice) {
    Value self = obj;   // (a method call may move what `obj` names)
    if (isHash && (wholeSlice || keys.t == VT::Whatever)) throwStarKeyStore();
    const bool assigns = isHash && answersTo(self, "ASSIGN-KEY");
    long long n = -1;
    auto elems = [&] { if (n < 0) n = methodCall(self, "elems", ValueList{}).toInt(); return n; };
    ValueList ks;
    if (wholeSlice) for (long long i = 0, e = elems(); i < e; i++) ks.push_back(Value::integer(i));
    else if (keys.t == VT::Range) ks = isHash ? keys.flatten() : dimKeysAt(keys, elems());
    else { Value kv = keys; if (kv.ext() && !seqIsLazy(kv)) forceLazy(kv); if (kv.arr()) ks = *kv.arr(); }   // (one level: a list among them is one key)
    if (!isHash) for (auto& k : ks) if (k.t == VT::Code && k.code() && k.code()->ci().isWhateverCode) k = whateverPos(k, elems());
    ValueList vs;
    if (rv.t == VT::Range) vs = rv.flatten();
    else if (rv.t == VT::Array && rv.arr() && !rv.itemized) {
        if (rv.ext() && rv.arr()->size() < ks.size()) materializeLazy(rv, ks.size());
        vs = *rv.arr();
    }
    else vs.push_back(rv);
    ElemNode& node = coreElemNode(isHash);
    Value out = Value::array(); out.isList = true;
    for (size_t i = 0; i < ks.size(); i++) {
        Value v = i < vs.size() ? vs[i] : Value::nil();
        elementItem(v);
        if (assigns) { out.arr()->push_back(deproxy(methodCall(self, "ASSIGN-KEY", ValueList{ks[i], v}))); continue; }
        if (v.t == VT::Nil) v = Value::any();
        ElemScope scope(tctx(), node, self, ks[i]);
        tctx().lvalueNoPlace = false;
        Value* p = lvalue(node.ix);
        if (!p) throw RakuError{Value::typeObj("X::Assignment::RO"), "Target is not assignable"};
        if (std::exchange(tctx().lvalueNoPlace, false)) {
            if (isHash) throwImmutable(*p);
            throw RakuError{Value::typeObj("X::AdHoc"), "Cannot assign to an immutable value"};
        }
        storeThrough(*p, v);
        out.arr()->push_back(std::move(v));
    }
    return out;
}

}  // namespace rakupp
