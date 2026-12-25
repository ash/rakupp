// A subscript whose base is a Whatever, and the subscript over two values
// that it and `&postcircumfix:<[ ]>` are both built on.
//
// `*.[2]` is `-> $x { $x[2] }`. It used to be a second, smaller subscript,
// written out by hand inside evalIndex: one position or one key, read
// straight from an Array's or a Hash's storage. Everything the real
// subscript does that the copy did not was a wrong answer waiting for its
// program: a list whose producer had not run yet came back Nil (a `map`
// became such a list in f9f31192, and Math::NIntegrate's `@g.map(*.[$i])`
// lost a column), an adverb was dropped (`*.[2]:exists` answered the
// element), a zen slice died, an `is default` was ignored, and the index
// was read once, when the curry was written.
//
// There is one subscript now. The curried form evaluates its own index
// expression at each call, in the scope it was written in, and hands the
// argument and that key to subscriptOn, which evaluates an ordinary Index
// node over them.
#include "InterpreterParts.h"

namespace rakupp {

Value itemizeElem(const Value& v, bool fromList);   // InterpreterCore.cpp: an element as a subscript hands it out

// `base[key]` or `base{key}` over two values, with the adverbs a subscript
// may carry (`exists`, `!exists:kv`, `delete`, …); a null key is the zen
// slice. The operands are bound in a scope of their own and the subscript is
// evaluated as any other: the base under its kind's sigil, so `:delete`
// reaches the caller's container, and a List, Range or Seq key under `@`, so
// it slices (an itemized one is one position, as `@a[$r]` is).
//
// `asParameter` binds the base as a block binds its `$x`, whatever it is: that
// is what a curried subscript reads through, and it is how an empty List
// stays a List (`()[1]` is Nil, an Array's is Any) and a shaped Array keeps
// its bounds.
Value Interpreter::subscriptOn(const Value& b, const Value* key, bool hash, const std::string& adverb, bool asParameter, bool coreOnly) {
    if (!key && adverb.empty() && !asParameter) return b;
    const char bs = asParameter ? '$' : b.t == VT::Hash && !b.itemized ? '%' : b.t == VT::Array && !b.itemized ? '@' : '$';
    auto scope = makeSlabShared<Env>(); scope->parent = tctx().cur;
    scope->define(std::string(1, bs) + "__pc_base", b);
    Index ix; ix.line = testLine(); ix.isHash = hash; ix.adverb = adverb; ix.coreOnly = coreOnly;
    ix.base = std::make_unique<VarExpr>(std::string(1, bs) + "__pc_base");
    if (!key) { ix.zen = true; ix.index = std::make_unique<WhateverExpr>(); }
    // (a `*` for a key is the whole-slice `*` of the syntax, which parts of
    // the subscript know by its node: `%h{*}`, `@a[**]`)
    else if (key->t == VT::Whatever) {
        auto star = std::make_unique<WhateverExpr>();
        star->hyper = key->b;
        ix.index = std::move(star);
    }
    else {
        const char is = (key->t == VT::Array || key->t == VT::Range) && !key->itemized ? '@' : '$';
        scope->define(std::string(1, is) + "__pc_index", *key);
        ix.index = std::make_unique<VarExpr>(std::string(1, is) + "__pc_index");
    }
    struct Back { ExecContext& t; std::shared_ptr<Env> s; ~Back() { t.cur = s; } } back{tctx(), tctx().cur};
    tctx().cur = scope;
    return eval(&ix);
}

// Compiled `@a[1, (2, 3)]`: a list or a Range among the keys is a slice of its
// own, which the interpreter's subscript reads. One declared `lazy` ends with
// the array, so it is read here, as far as the array goes.
bool rtNestedSlice(Interpreter& I, const Value& base, const Value& key, Value& out) {
    if (base.t != VT::Array || !base.arr() || key.t != VT::Array || !key.arr() || !key.isList || key.itemized || isJunction(key)) return false;
    const long long n = (long long)base.arr()->size();
    const auto declared = [](const Value& v) {
        return v.t == VT::Array && v.arr() && v.ext() && static_cast<LazySeqState*>(v.ext().get())->declaredLazy;
    };
    if (key.ext() && !declared(key)) return false;
    const auto read = [&](const Value& v) {
        if (!declared(v)) return v;
        Value plain = Value::array(); plain.isList = true;
        auto st = std::static_pointer_cast<LazySeqState>(v.ext());
        for (size_t i = 0; i < v.arr()->size() || (st->appendNext && st->appendNext(*v.arr()) && i < v.arr()->size()); i++) {
            const Value& k = (*v.arr())[i];
            if (k.t == VT::Int && !k.big() && k.i >= n) break;
            plain.arr()->push_back(k);
        }
        return plain;
    };
    Value plain = read(key);
    bool nested = false;
    for (Value& k : *plain.arr())
        if (k.t == VT::Range || (k.t == VT::Array && k.arr() && k.enumName().empty())) { nested = true; break; }
    if (!nested) return false;
    Value keys = Value::array(); keys.isList = true;
    for (const Value& k : *plain.arr()) keys.arr()->push_back(read(k));
    out = I.subscriptOn(base, &keys, false, "");
    return true;
}

// Compiled `@a[$i; $j]`, read and written. One position per dimension is
// AT-POS's and ASSIGN-POS's own job; a dimension that turns out to hold a `*`,
// a list or a Range makes it a slice, over the positions the interpreter's
// multi-dimensional subscript takes (expandDimTuples).
static bool dimsSlice(const Value& base, ValueList& keys) {
    if (base.t != VT::Array) return false;
    bool slice = false;
    for (auto& k : keys) {
        if (isStarKey(k)) k = Value::whatever();
        if (k.t == VT::Whatever || k.t == VT::Array || k.t == VT::Range) slice = true;
    }
    return slice;
}
Value Interpreter::dimsGet(const Value& base, ValueList keys) {
    if (!dimsSlice(base, keys)) return methodCall(base, "AT-POS", std::move(keys));
    Value out = Value::array(); out.isList = true;
    for (auto& at : expandDimTuples(base, keys)) out.arr()->push_back(methodCall(base, "AT-POS", at));
    return out;
}
Value Interpreter::dimsSet(Value& base, ValueList keys, const Value& rhs) {
    if (!dimsSlice(base, keys)) { keys.push_back(rhs); return methodCall(base, "ASSIGN-POS", std::move(keys)); }
    const ValueList vs = rhs.t == VT::Array || rhs.t == VT::Range ? rhs.flatten() : ValueList{rhs};
    size_t n = 0;
    for (auto& at : expandDimTuples(base, keys)) {
        at.push_back(n < vs.size() ? vs[n] : Value::any()); n++;
        methodCall(base, "ASSIGN-POS", at);
    }
    return rhs;
}

// The WhateverCode a subscript on a Whatever is. `inner` is the Whatever, or
// the WhateverCode the subscript continues (`*.list.[2]`: `*.list`, then this).
// Nothing of the subscript is decided here: its key is its own expression,
// read at each call in the scope the curry was written in, so `*.[$i]` reads
// `$i` as it is then and `*.[$i++]` steps it.
Value Interpreter::curriedSubscript(Index* idx, const Value& inner) {
    auto scope = tctx().cur;
    Value code; code.t = VT::Code; code.setCode(makePayload<Callable>());
    code.code()->ciM().isWhateverCode = true;
    code.code()->ciM().builtin = [inner, idx, scope](Interpreter& I, ValueList& a) -> Value {
        Value arg = a.empty() ? Value::any() : a[0];
        const bool chained = inner.t == VT::Code && inner.code() && inner.code()->ci().isWhateverCode;
        Value b = chained ? I.callCallable(inner, ValueList{arg}) : arg;
        // THE SHORTCUT, for `.map(*.[1])` and `.grep(*.<k>)` over plain rows:
        // one literal position of an Array, or one literal key of a Hash,
        // that is there. It may answer only what the subscript below would,
        // so it takes only the values evalIndex's own fast read takes (a
        // plain Array or Hash with nothing behind it: no producer still to
        // run, no element type or default, no kind of its own), held as an
        // item or not, since a row of a list is an item; t/regression/
        // curried-subscript-is-the-subscript.raku holds it to the block form
        // over every kind of value.
        if (idx->adverb.empty() && !idx->zen && idx->index && !b.ext() && !b.packedLive() &&
            b.ofType().empty() && !b.elemDefault() && b.hashKind.empty() && !b.objKeyed) {
            const Expr* k = idx->index.get();
            if (!idx->isHash && b.t == VT::Array && b.arr() && k->kind == NK::IntLit) {
                auto* il = static_cast<const IntLit*>(k);
                if (il->big.empty() && il->v >= 0 && il->v < (long long)b.arr()->size()) {
                    raceElem(b.arr(), (size_t)il->v, RaceAcc::Read);
                    return itemizeElem((*b.arr())[(size_t)il->v], b.isList);   // (an Array's element is a container, a List's is not)
                }
            }
            else if (idx->isHash && b.t == VT::Hash && b.hash() && k->kind == NK::StrLit) {
                auto it = b.hash()->find(static_cast<const StrLit*>(k)->v);
                if (it != b.hash()->end()) return it->second;
            }
        }
        if (idx->zen || !idx->index) return I.subscriptOn(b, nullptr, idx->isHash, idx->adverb, true);
        Value key;
        {
            struct Back { ExecContext& t; std::shared_ptr<Env> s; ~Back() { t.cur = s; } } back{I.tctx(), I.tctx().cur};
            I.tctx().cur = scope;
            key = I.subscriptKey(idx->index.get());
        }
        return I.subscriptOn(b, &key, idx->isHash, idx->adverb, true);
    };
    return code;
}

// The zen slice, `$x[]` / `$x{}` / `$x<>`: the value, read through a Proxy,
// out of its item container. Written on a `*` (`star`), or continuing a
// WhateverCode (`*.list.[]`), it is the WhateverCode that does this to its
// argument; a Whatever that merely happens to be the value is a value.
Value Interpreter::zenSlice(Value v, bool star) {
    const bool chained = v.t == VT::Code && v.code() && v.code()->ci().isWhateverCode;
    if ((star && v.t == VT::Whatever) || chained) {
        Value code; code.t = VT::Code; code.setCode(makePayload<Callable>());
        code.code()->ciM().isWhateverCode = true;
        code.code()->ciM().builtin = [v, chained](Interpreter& I, ValueList& a) -> Value {
            Value arg = a.empty() ? Value::any() : a[0];
            return I.zenSlice(chained ? I.callCallable(v, ValueList{arg}) : arg, false);
        };
        return code;
    }
    v = deproxy(v);
    if (v.t == VT::Array || v.t == VT::Hash || v.t == VT::Range) v.itemized = false;
    return v;
}

} // namespace rakupp
