// Glue the emitter relies on: closures with arity metadata, boxes for `is rw`,
// dynamic variables, coercions, adverbs, and the sub-type/enum helpers.

// a block with Raku arity/count metadata (map/sort/seqOp read it)
function blk(f, arity, count) { f.arity = arity; f.count = count === undefined ? arity : count; return f; }
// a WhateverCode: `* + 1`, `*.abs`
function wc(f, arity, src) { f.arity = arity; f.count = arity; f.rtype = T.WhateverCode; f.src = src; return f; }
function callCode(f, ...args) {
    if (typeof f === 'function') return f(...args);
    if (f instanceof RObj) { const m = f.ty.findUser('CALL-ME'); if (m) return m(f, ...args); }
    if (f instanceof RScalar) return callCode(f.v, ...args);
    if (f instanceof RType && f.isUser) return construct(f, ...args);
    throw new RakuError(`Cannot call a ${typeName(f)} (it is not a Callable)`);
}
// `is rw` parameters: a box with a `.v` accessor. Call sites hand in a
// getter/setter pair for a variable or a subscript; anything else is wrapped.
function rwBox(x) { if (x instanceof RScalar) return x; if (x && typeof x === 'object' && Object.getOwnPropertyDescriptor(x, 'v') && Object.getOwnPropertyDescriptor(x, 'v').get) return x; return new RScalar(x); }
function throwCtl(op, label) { throw op === 'next' ? new NextCtl(label) : op === 'last' ? new LastCtl(label) : new RedoCtl(label); }
// EXPR xx N with the left side re-evaluated per copy
function xxThunk(thunk, n) {
    if (n instanceof RWhatever || n === Infinity) return new RSeq((function* () { for (;;) yield thunk(); })(), true);
    const k = Number(toInt(n)); const out = [];
    for (let i = 0; i < k; i++) { const v = thunk(); if (v instanceof RSlip) out.push(...v.a); else out.push(v); }
    return mkList(out);
}
function namedFromHash(h, extra) { const m = new Map(); if (h instanceof RHash) for (const [k, v] of h.m) m.set(k, v); if (extra) for (const [k, v] of extra) m.set(k, v); return new RNamed(m); }
function kvAdverb(c, k, isHash) { const ex = isHash ? hexists(c, k) : aexists(c, k); return ex ? mkList([k, isHash ? hget(c, k) : aget(c, k)]) : mkSlip([]); }
function pAdverb(c, k, isHash) { const ex = isHash ? hexists(c, k) : aexists(c, k); return ex ? pair(k, isHash ? hget(c, k) : aget(c, k)) : mkSlip([]); }
// $obj.attr = v through an `is rw` accessor
function mcSet(inv, name, v) {
    if (inv instanceof RObj) { const m = inv.ty.findUser(name); if (m && m.lvKey) { inv[m.lvKey] = v; return v; } if (m) { const r = m(inv); if (r instanceof RScalar) { r.v = v; return v; } } }
    if (inv instanceof RIOHandle && name === 'out-buffer') { host.handleFlush(inv); inv.outBuffer = v === false ? 0 : v === true ? 8192 : Number(toInt(v)); return v; }   // False is unbuffered, True the default size; resizing flushes
    if (inv instanceof RList && inv.ty === T.Array && (name === 'head' || name === 'tail')) { return aset(inv, name === 'head' ? 0 : Math.max(0, inv.a.length - 1), v); }   // @a.head = 9
    throw new RakuError(`Cannot modify an immutable value returned by .${name}`);
}
// $obj.^name / Foo.^methods
function meta(inv, name, ...args) { const t = inv instanceof RType ? inv : typeOf(inv); return mc(t, name, ...args); }
// Int($x) / Str(…) / a subset or class coercion
function coerce(ty, v) {
    if (ty === T.Promise) { if (v instanceof RSupply) return supplyPromise(v); if (v instanceof RPromise) return v; }   // Promise(supply { … })
    if (ty === T.Int) return toInt(toNumeric(v));
    if (ty === T.Num) return mkNum(toFloat(v));
    if (ty === T.Str) return str(v);
    if (ty === T.Bool) return truthy(v);
    if (ty === T.Rat) return mc(v, 'Rat');
    if (ty === T.Numeric || ty === T.Real) return toNumeric(v);
    if (ty === T.Array) return newArray(v);
    if (ty === T.List) return mkList(itemsOf(v).slice());
    if (ty === T.Hash) return newHash(v);
    if (ty === T.Set || ty === T.Bag || ty === T.Mix) return toSetty(v, ty);
    if (ty === T.Complex) return new RComplex(toFloat(v), 0);
    if (ty === T.Version) return new RVersion(str(v));
    if (ty['IO::Path'] || ty === T['IO::Path'] || ty === T.IO) return ioPath(v);
    if (ty === T.Date || ty === T.DateTime) return dateNew(ty, [v]);
    if (ty.isUser) { const m = ty.find(ty.name); if (m) return m(v); if (isa(v, ty)) return v; throw new RakuError(`Impossible coercion from '${typeName(v)}' into '${ty.name}': no acceptable coercion method found`, 'X::Coerce::Impossible'); }
    if (ty.check) { if (isa(v, ty)) return v; throw new RakuError(`Type check failed in coercion; expected ${ty.name} but got ${typeName(v)}`); }
    return v;
}
// user dynamic variables: one process-wide table (dynamic scoping approximated)
// A name nobody declared is a Failure, as in the interpreter and Rakudo, not a
// death: `$*X // $default` and `with $*X` test it, and using it as a value
// throws X::Dynamic::NotFound then.
const dynTable = new Map();
function dynGet(name) { if (dynTable.has(name)) return dynTable.get(name); try { return dynVar(name); } catch (e) { return failure(new RakuError(`Dynamic variable ${name} not found`, 'X::Dynamic::NotFound')); } }
function dynSet(name, v) { dynTable.set(name, v); return v; }
function approxEq(a, b) { const x = toFloat(a), y = toFloat(b); if (x === y) return true; const tol = 1e-15; return Math.abs(x - y) <= tol * Math.max(Math.abs(x), Math.abs(y)); }
// `for 1..$n`: a counted iterator on the Int fast path, the generic range otherwise
function rangeIter(from, to, exFrom, exTo) {
    if (typeof from === 'number' && typeof to === 'number' && Number.isInteger(from) && Number.isInteger(to)) {
        let i = exFrom ? from + 1 : from; const end = exTo ? to - 1 : to;
        return { [Symbol.iterator]() { return this; }, next() { return i <= end ? { value: i++, done: false } : { value: undefined, done: true }; } };
    }
    return range(from, to, exFrom, exTo)[Symbol.iterator]();
}
// subset NAME of BASE where …
function subset(name, base, check, def) {
    const ty = new RType(name, [base]);
    ty.check = check; ty.isSubset = true; ty.defConstraint = def || 0;
    T[name] = ty;
    return ty;
}
const isaCore = isa;
function isaSubset(v, t) {
    if (!t.isSubset) return false;
    if (!typeOf(v).isa(t.parents[0]) && !(t.parents[0].isSubset && isaSubset(v, t.parents[0]))) return false;
    if (t.defConstraint === 1 && !defined(v)) return false;
    return t.check ? truthy(t.check(v)) : true;
}
// *@args flattening, as the interpreter's slurpySpread: THROUGH Lists, Seqs,
// Ranges and Slips (`f((1, (2, 3)))` binds three), a Hash or a Map as its
// Pairs, and an Array's elements whole, each being in its own container
// (`f([[1, 2], [3, 4]])` binds two Arrays). Anything itemized stays whole but
// a Slip, which is for dissolving. It went one level only and passed a Hash
// whole, so `f((%h, 1))` bound the Hash.
function slurpyFlat(items) {
    const out = [];
    const spreads = (x) => x instanceof RSlip || (x !== null && typeof x === 'object' && x.item !== true &&
        (x instanceof RList || x instanceof RSeq || x instanceof RRange || (x instanceof RHash && (x.ty === T.Hash || x.ty === T.Map))));
    const spread = (x) => {
        if (x instanceof RHash) out.push(...x.pairs());
        else if (x instanceof RList && x.ty === T.Array) out.push(...x.a);
        else for (const e of listItems(x)) { if (spreads(e)) spread(e); else out.push(e); }
    };
    for (const x of items) { if (spreads(x)) spread(x); else out.push(x); }
    return out;
}
// +@args, the single-argument rule: one Iterable argument is its elements, one
// level (a Hash its Pairs); a Set, a Bag, anything itemized, or several
// arguments bind as they came
function slurpyOne(items) {
    if (items.length !== 1) return items;
    const x = items[0];
    if (x instanceof RHash) return x.item !== true && (x.ty === T.Hash || x.ty === T.Map) ? x.pairs() : items;
    if (x instanceof RSlip || (x !== null && typeof x === 'object' && x.item !== true && (x instanceof RList || x instanceof RSeq || x instanceof RRange)))
        return itemsOf(x).slice();
    return items;
}
// the implicit @_ is a *@_, and binds as one — but a lazy argument stays whole
function atUnderArgs(items) {
    return items.flatMap(x => (x instanceof RSeq && x.lazy) || (x instanceof RRange && x.isInfinite()) ? [x] : slurpyFlat([x]));
}
function vivArray(v) { return (v instanceof RType || v === undefined) ? mkArray([]) : v; }
function withOf(c, ty) { c.of = ty; if (c instanceof RList) c.a = c.a.map(x => x === Any ? ty : checkOf(c, x)); else if (c instanceof RHash) for (const [k, v] of c.m) c.m.set(k, v === Any ? ty : checkOf(c, v)); return c; }   // what is already inside must fit too; an empty slot is the element type
function isAny(v) { return v !== Mu && !(v instanceof RJunction); }
// a minimal Signature object: what .signature.count / .arity / .params answer
class RSig { constructor(f) { this.f = f; } }

T.Signature.methods.count = s => s.f.count !== undefined ? s.f.count : (s.f.arity !== undefined ? s.f.arity : s.f.length);
T.Signature.methods.arity = s => s.f.arity !== undefined ? s.f.arity : s.f.length;
T.Signature.methods.params = s => mkList([]);
T.Signature.methods.gist = s => '(' + Array.from({ length: T.Signature.methods.arity(s) }, (_, i) => '$' + String.fromCharCode(97 + i)).join(', ') + ')';
T.Signature.methods.Str = T.Signature.methods.gist;
T.Signature.methods.returns = s => T.Mu;
// The program's own operator where an emitted one reaches it (Js.cpp
// userInfix, userUnary): the interpreter's decisions. A plain routine answers
// for every operand but a Whatever, which still curries the built-in; a multi
// only for an object or an enum it may have a candidate for, and what none of
// its candidates takes is the built-in's — as are core operands, directly.
function userOperand(v) { return v instanceof RObj || v instanceof REnum; }
function whateverish(v) { return v instanceof RWhatever || (typeof v === 'function' && v.rtype === T.WhateverCode); }
function noCandidate(e) { return e instanceof RakuError && (e.type === 'X::Multi::NoMatch' || e.type === 'X::Multi::Ambiguous'); }
function userInfix(f, multi, builtin, a, b) {
    if (!multi) return whateverish(a) || whateverish(b) ? builtin(a, b) : f(a, b);
    if (!userOperand(a) && !userOperand(b)) return builtin(a, b);
    try { return f(a, b); } catch (e) { if (noCandidate(e)) return builtin(a, b); throw e; }
}
// `$x op= y` decides differently (evalAssign): an object operand takes the
// routine, and whatever it raises leaves the answer to the built-in
function userInfixAssign(f, multi, builtin, a, b) {
    if (a instanceof RObj || b instanceof RObj) { try { return f(a, b); } catch (e) { if (!(e instanceof RakuError)) throw e; return builtin(a, b); } }
    return multi || whateverish(a) || whateverish(b) ? builtin(a, b) : f(a, b);
}
// a multi prefix (evalUnary): an object it has no candidate for is the built-in's
function userPrefix(f, builtin, a) {
    if (!(a instanceof RObj)) return builtin(a);
    try { return f(a); } catch (e) { if (e instanceof RakuError && e.type === 'X::Multi::NoMatch') return builtin(a); throw e; }
}
Object.assign(R, { userInfix, userInfixAssign, userPrefix });
Object.assign(R, { slurpyOne, atUnderArgs, vivArray, withOf, isAny, RSig, blk, wc, callCode, rwBox, throwCtl, xxThunk, namedFromHash, kvAdverb, pAdverb, mcSet, meta, coerce, dynGet, dynSet, approxEq, rangeIter, subset, slurpyFlat, factorial, isaSubset });
