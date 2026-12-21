// Objects: user classes and enums, exceptions, gather/take, scalars, the
// small value classes (Set/Bag/Mix, Capture, Version, IO::Path), and the
// regex shells P3 fills in.

// A container box: `is rw` parameters, `:=` targets, and attribute slots that
// need identity. Generated code reads `.v` where the analysis says so.
class RScalar { constructor(v) { this.v = v; } }

// --- exceptions --------------------------------------------------------------
function die(...args) {
    if (args.length === 1) {
        const a = args[0];
        if (a instanceof RakuError) throw a;
        if (a instanceof RObj && a.ty.isa(T.Exception)) throw a;
        if (a instanceof RType && a.isa(T.Exception)) throw new RakuError(a.name, a.name);
        if (a instanceof RFailure) throw a.err;
    }
    throw new RakuError(args.length ? args.map(str).join('') : 'Died');
}
// sink context: a Failure throws, a lazy Seq is iterated (`@in.map({ … })` as a statement runs)
function sink(v) { if (v instanceof RFailure && !v.handled) throw v.err; if (v instanceof RSeq && !v.done) v.arr(); if (v instanceof RObj) { const m = v.ty.findUser('sink'); if (m) m(v); } return v; }   // a statement-level object runs its .sink
function failure(err) { return new RFailure(err instanceof RakuError ? err : new RakuError(str(err))); }
function fail(...args) {
    if (args.length === 1 && (args[0] instanceof RakuError)) return failure(args[0]);
    return failure(new RakuError(args.length ? args.map(str).join('') : 'Failed'));
}
// Normalize whatever was thrown into an Exception-like value for CATCH / $!.
function exc(e) {
    if (e instanceof RakuError) return e;
    if (e instanceof RObj) return e;
    if (e instanceof RangeError && /call stack/i.test(e.message)) return new RakuError('Maximum call stack size exceeded (raise it with node --stack-size)', 'X::Internal');
    if (e instanceof Error) return new RakuError(e.message, 'X::Internal');
    return new RakuError(String(e), 'X::AdHoc');
}
function isControl(e) { return e instanceof DoneCtl || e instanceof NextCtl || e instanceof LastCtl || e instanceof RedoCtl || e instanceof RetCtl || e instanceof ExitCtl || e instanceof SuccCtl || e instanceof TakeCtl; }
function excMessage(e) { if (e instanceof RakuError) return e.message; if (e instanceof RObj) { const m = e.ty.findUser('message'); if (m) return str(m(e)); const a = e['a_message']; if (a !== undefined) return str(a); } return str(e); }
function excType(e) { if (e instanceof RakuError) return T[e.type] || mkExType(e.type); if (e instanceof RObj) return e.ty; return T.Exception; }
// The engine's own exception names, and the Raku class each answers to. Same
// list as rakuppOnlyExceptionParent in the interpreter, and it has to stay the
// same list: a program that catches `when X::AdHoc` must catch these on BOTH
// backends, and the corpus gate compares the two.
const EX_PARENT = {
    'X::IO::Open': 'X::AdHoc', 'X::IO::Spurt': 'X::AdHoc',
    'X::IO::Exists': 'X::AdHoc', 'X::IO::Exclusive': 'X::AdHoc',
    'X::Signature::ArityMismatch': 'X::AdHoc', 'X::Parameter::RequiredNamed': 'X::AdHoc',
    'X::Scheduler::Cue': 'X::AdHoc', 'X::Recursion': 'X::AdHoc',
    'X::Feature::NotBuilt': 'X::AdHoc',
};
function mkExType(name) {
    if (!T[name]) {
        const p = EX_PARENT[name];
        return mkType(name, [p ? (T[p] || mkExType(p)) : T.Exception]);
    }
    return T[name];
}
// X::AdHoc is what a `die` with a plain value is wrapped in, and its whole
// content is `.payload` — the die argument, which for `die "msg"` is the
// message. `payload` on a RakuError means something else here (the named
// fields an exception carries: .method, .typename, …), so an AdHoc kind has to
// answer .payload from the message instead, as the interpreter does.
function isAdHocKind(t) { return t === 'X::AdHoc' || EX_PARENT[t] === 'X::AdHoc'; }
function excPayload(e) {
    if (e instanceof RakuError && isAdHocKind(e.type)) return e.message;
    return e && e.payload ? namedHash(e.payload) : mkHash();
}
function rethrow(e) { throw e; }
function warn(...args) { host.stderr(args.map(str).join('') + '\n'); return true; }

// --- gather / take ----------------------------------------------------------
class TakeCtl { }
const takeStack = [];
function take(v) {
    if (!takeStack.length) throw new RakuError('take without gather');
    takeStack[takeStack.length - 1].push(v);
    return v;
}
// Every take lexically inside: a generator (lazy). Otherwise the body runs
// eagerly with a dynamic collector.
function gather(genFn, lazy) { return new RSeq(genFn(), !!lazy); }
function gatherEager(fn) {
    const buf = [];
    takeStack.push(buf);
    try { fn(); } finally { takeStack.pop(); }
    return mkSeq(buf);
}

// --- user classes -------------------------------------------------------------
// R.class(name, spec) — spec: { parents: [RType], roles: [RType], attrs: [{name, sigil, pub, rw, def, required, type}],
//                              methods: {name: fn(self, ...)}, multis: {name: [[fn, guard]...]}, isRole }
function defClass(name, spec) {
    const parents = (spec.parents && spec.parents.length) ? spec.parents : [T.Any];
    const ty = new RType(name, parents, { roles: spec.roles || [], attrs: spec.attrs || [], isUser: true, isRole: !!spec.isRole });
    // role attributes and methods are composed into the class
    for (const r of ty.roles) {
        for (const a of r.attrs) if (!ty.attrs.some(x => x.name === a.name && x.sigil === a.sigil)) ty.attrs.push(a);
        for (const k of Object.keys(r.methods)) if (!(k in ty.methods)) ty.methods[k] = r.methods[k];
    }
    if (spec.methods) for (const k of Object.keys(spec.methods)) ty.methods[k] = spec.methods[k];
    // accessors for public attributes (a user method of the same name wins)
    for (const a of ty.attrs) {
        if (a.pub && !ty.methods[a.name]) {
            const key = attrProp(a);
            ty.methods[a.name] = a.rw ? accessorRw(key) : function (self) { return self[key]; };
        }
        for (let i = 0; i < (a.handles ? a.handles.length : 0); i++) {
            const mname = a.handles[i], target = (a.handlesTo && a.handlesTo[i]) || mname, key = attrProp(a);
            ty.methods[mname] = function (self, ...args) { return mc(self[key], target, ...args); };
        }
    }
    ty.ctor = function () { };
    if (spec.rules) { ty.rules = spec.rules; ty.isGrammar = true; }
    ty.allAttrs = function () {         // derived class first, as the interpreter renders them
        const out = [];
        for (const t of this.mro) if (t.attrs) for (const a of t.attrs) if (!out.some(x => x.name === a.name)) out.push(a);
        return out;
    };
    if (name) T[name] = ty;
    return ty;
}
function accessorRw(key) { const f = function (self, ...args) { if (args.length && !(args[0] instanceof RNamed)) self[key] = args[0]; return self[key]; }; f.lvKey = key; return f; }
RType.prototype.allAttrs = function () { return []; };
// Mu.new: build an instance, fill attributes from named args, run BUILD/TWEAK
// Type.new(...): a user-defined `new` runs (its `self.bless` builds the object); otherwise the default constructor
const inUserNew = new Set();
function construct(ty, ...args) {
    if (ty instanceof RType && ty.isUser && !inUserNew.has(ty)) {
        const un = ty.findUser('new');
        if (un) { inUserNew.add(ty); try { return un(ty, ...args); } finally { inUserNew.delete(ty); } }
    }
    return buildObj(ty, ...args);
}
// Array.new(…) takes its arguments by the single-argument rule: one Iterable is its elements (a Hash its
// Pairs), and several stay as they are — Array.new((1, 2), (3, 4)) is two Lists, Array.new(%h, 2) a Hash and a 2
function newArgsList(args) { const pos = args.filter(a => !(a instanceof RNamed)); return pos.length === 1 ? itemsOf(pos[0]).slice() : pos.flatMap(a => a instanceof RSlip ? listItems(a) : [a]); }
function buildObj(ty, ...args) {
    if (ty.isUser && (ty.isa(T.Array) || ty.isa(T.List)) && !ty.mro.some(t => t.attrs && t.attrs.length)) { const a = mkArray(listItems(args.length && !(args[0] instanceof RNamed) ? args[0] : []).slice()); a.ty = ty; return a; }   // class X is Array
    if (!ty.isUser) {
        if (ty.paramOf) { if (ty.paramBase === T.Array) return withOf(mkArray(newArgsList(args)), ty.paramOf); if (ty.paramBase === T.Hash) return withOf(newHash(args.length ? mkList(args) : undefined), ty.paramOf); }   // Array[Int].new(…)
        if (ty === T.Str) return ''; if (ty === T.Int) return 0; if (ty === T.Array) return mkArray(newArgsList(args)); if (ty === T.Hash) return newHash(args.length ? mkList(args) : undefined); if (ty === T.List) return mkList(args.filter(a => !(a instanceof RNamed)));
        if (ty === T.Pair) { const [pos, named] = splitArgs(args); if (pos.length >= 2) return pair(pos[0], pos[1]); const k = named.get('key'), v = named.get('value'); return pair(k === undefined ? Any : k, v === undefined ? Any : v); }
        if (ty === T.Set || ty === T.SetHash || ty === T.Bag || ty === T.BagHash || ty === T.Mix || ty === T.MixHash) return mkSetty(ty, args.filter(a => !(a instanceof RNamed)));
        if (ty === T.Range) { const [pos] = splitArgs(args); return range(pos[0], pos[1]); }
        if (ty === T.Failure) { const [pos] = splitArgs(args); return failure(pos.length ? (pos[0] instanceof RakuError ? pos[0] : new RakuError(str(pos[0]))) : new RakuError('Failed')); }
        if (ty.isa(T.Exception)) { const [pos, named] = splitArgs(args); const m = named.get('message'); return new RakuError(m === undefined ? (pos.length ? str(pos[0]) : ty.name) : str(m), ty.name, named.size ? named : null); }
        if (ty === T.Version) { const [pos] = splitArgs(args); return new RVersion(str(pos[0])); }
        if (ty === T['IO::Path'] || ty === T.IO) { const [pos] = splitArgs(args); return new RIOPath(str(pos[0])); }
        if (ty === T.FatRat || ty === T.Rat) { const [pos] = splitArgs(args); return mkRat(big(pos[0]), big(pos.length > 1 ? pos[1] : 1)); }
        if (ty === T.Complex) { const [pos, named] = splitArgs(args); const re = named.get('re'), im = named.get('im');
            return new RComplex(toFloat(re === undefined ? (pos.length ? pos[0] : 0) : re), toFloat(im === undefined ? (pos.length > 1 ? pos[1] : 0) : im)); }
        if (ty === T.Int || ty === T.Num || ty === T.Str || ty === T.Bool) { const [pos] = splitArgs(args); return pos.length ? coerce(ty, pos[0]) : (ty === T.Str ? '' : ty === T.Bool ? false : 0); }
        if (ty === T.Nil) return Nil;
        if (ty === T.Promise) return mkPromise();
        if (ty === SupplyT) return new RSupply();
        if (ty === SupplierT) return new RSupplier(false);
        if (ty === SupplierPreservingT) return new RSupplier(true);
        if (ty === ChannelT) return new RChannel();
        if (ty === LockT) return new RLock();
        if (ty === T.Any || ty === T.Mu) return new RObj(defClass(null, { parents: [T.Any] }));
        if (ty === T.Capture) { const [pos, named] = splitArgs(args); return new RCapture(pos, new Map(named)); }
        if (ty === T.Date || ty === T.DateTime) return dateNew(ty, args);
        throw new RakuError(`Cannot create a ${ty.name} with .new here`);
    }
    if (ty.isRole) { const anon = defClass(null, { parents: [T.Any], roles: [ty] }); anon.name = ty.name; return construct(anon, ...args); }
    const [pos, named] = splitArgs(args);
    if (pos.length && !ty.findUser('BUILD') && !ty.findUser('new')) throw new RakuError(`Default constructor for '${ty.name}' only takes named arguments`, 'X::Attribute::NoDefault');
    const o = new RObj(ty);
    // Class by class from the root: a class's BUILD, or its arguments when it
    // has none, then the default of each attribute that has nothing yet, then
    // its TWEAK. A default sees what the hooks before it did.
    const levels = ty.mro.filter(t => t.isUser).reverse();
    const hooks = levels.some(t => t.methods.BUILD || t.methods.TWEAK);
    for (const t of levels) for (const a of t.attrs) seedAttr(o, a, hooks);
    for (const t of levels) buildLevel(o, t, named, hooks);
    return o;
}
const NATIVE_ZERO = /^(?:u?int(?:8|16|32|64)?|byte|atomicint|num(?:32|64)?)$/;
// What an attribute starts from. Where a hook may write it before its default's
// turn, the write has to be seen, an `= Any` too: a `$` one is watched for it,
// and a container keeps the body it began with.
function seedAttr(o, a, hooks) {
    const key = attrProp(a);
    let v = a.sigil === '@' ? mkArray([]) : a.sigil === '%' ? mkHash() : a.type ? (T[a.type] || (NATIVE_ZERO.test(a.type) ? 0 : a.type === 'str' ? '' : Any)) : Any;
    if ((a.sigil === '@' || a.sigil === '%') && a.type && T[a.type]) withOf(v, T[a.type]);   // has Str @.d: an Array[Str]
    if (hooks && (a.def || a.required)) {
        if (a.sigil === '@') v.began = v.a; else if (a.sigil === '%') v.began = v.m;
        else {
            const plain = (x) => Object.defineProperty(o, key, { value: x, writable: true, enumerable: true, configurable: true });
            Object.defineProperty(o, key, { get: () => v, set: plain, enumerable: true, configurable: true });
            return;
        }
    }
    o[key] = v;
}
function attrWritten(o, a) {
    const d = Object.getOwnPropertyDescriptor(o, attrProp(a)), v = d.value;
    if (d.get) return false;
    if (a.sigil === '@') return !(v instanceof RList) || v.a !== v.began || v.a.length > 0;
    if (a.sigil === '%') return !(v instanceof RHash) || v.m !== v.began || v.m.size > 0;
    return !(NATIVE_ZERO.test(a.type || '') && toFloat(v) === 0);   // (a native number at 0 is nothing yet, as in Rakudo)
}
function storeAttr(o, a, v) {
    if (a.sigil === '@' && !(v instanceof RList && v.ty === T.Array)) v = newArray(v);
    else if (a.sigil === '%' && !(v instanceof RHash)) v = newHash(v);
    if ((a.sigil === '@' || a.sigil === '%') && a.type && T[a.type] && v && v.of === undefined) withOf(v, T[a.type]);
    if (a.coerce && a.type && T[a.type] && v !== Any && !(v instanceof RType)) v = coerce(T[a.type], v);   // `has IO::Path() $.p`
    o[attrProp(a)] = checkAttr(a, v);
}
// What `$!x = v` holds: a Nil resets to the declared type, and anything else
// must be of it. (a native type is not in T, and is not asked)
function checkAttr(a, v) {
    const wasNil = v === Nil, type = a.sigil === '&' ? 'Callable' : a.sigil === '$' ? a.type : '';
    if (!type || !T[type]) return wasNil && a.sigil === '$' ? Any : v;
    if (wasNil) v = T[type];
    const def = a.sigil === '$' ? a.smiley || 0 : 0;
    const ok = wasNil || isa(v, type) || (a.sigil === '&' && v instanceof RObj && v.ty.findUser('CALL-ME'));
    if (ok && (!def || (def === 1) === defined(v))) return v;
    throw new RakuError(`Type check failed in assignment to ${a.sigil}!${a.name}; expected ${type}${def === 1 ? ':D' : def === 2 ? ':U' : ''} but got ${typeName(v)} (${defined(v) ? raku(v) : typeName(v)})` +
        (def === 1 && v === T[type] ? ' (perhaps Nil was assigned to a :D which had no default?)' : ''), 'X::TypeCheck::Assignment');
}
function buildLevel(o, ty, named, hooks) {
    const buildM = ty.methods.BUILD, tweak = ty.methods.TWEAK;
    if (buildM) buildM(o, new RNamed(named));
    const given = (a) => !buildM && (a.pub || a.built) && !a.notBuilt && named.has(a.name);
    for (const a of ty.attrs) if (given(a)) storeAttr(o, a, named.get(a.name));
    for (const a of ty.attrs) {
        if (a.required && !given(a) && !buildM && !(hooks && attrWritten(o, a))) throw new RakuError(`The attribute '${a.sigil}!${a.name}' is required, but you did not provide a value for it.`, 'X::Attribute::Required');
    }
    for (const a of ty.attrs) if (a.def && !given(a) && !(hooks && attrWritten(o, a))) storeAttr(o, a, a.def(o));
    if (tweak) tweak(o, new RNamed(named));
}
function cloneObj(o, ...args) {
    if (o instanceof RObj) {
        const [, named] = splitArgs(args);
        const c = new RObj(o.ty);
        for (const k of Object.keys(o)) if (k !== 'ty') c[k] = o[k];
        for (const t of o.ty.mro) for (const a of t.attrs) if (a.pub && named.has(a.name)) {   // in every class that has a public one
            const v = named.get(a.name);
            c[attrProp(a)] = a.sigil === '@' ? newArray(v) : a.sigil === '%' ? newHash(v) : checkAttr(a, v);
        }
        return c;
    }
    if (o instanceof RList) return new RList(o.a.slice(), o.ty);
    if (o instanceof RHash) return new RHash(new Map(o.m), o.ty);
    if (o instanceof RSetty) return o.clone();
    return o;
}
function enumType(name, pairs, base) {
    const ty = mkType(name, [base || T.Int], { isEnum: true });
    ty.enumValues = pairs.map(([k, v]) => new REnum(ty, k, v));
    ty.isUser = true;
    return ty;
}
function enumFromKeys(ty, key) { return ty.enumValues.find(e => e.key === key) || Nil; }
function enumFromValue(ty, v) { return ty.enumValues.find(e => numeq(e.val, v)) || Nil; }
function attrGet(o, key) { return o[key]; }
// $!x = v / $.x = v: a typed (or coercion-typed) attribute checks what enters it
function attrSpec(o, name) { if (!(o instanceof RObj)) return null; for (const t of o.ty.mro) if (t.attrs) for (const a of t.attrs) if (a.name === name) return a; return null; }
function attrSet(o, name, v) {
    const a = attrSpec(o, name);
    if (a && a.sigil === '$' && a.type && T[a.type] && v !== Any && !(v instanceof RType)) {
        if (a.coerce) v = coerce(T[a.type], v);
        else if (!isa(v, a.type)) throw new RakuError(`Type check failed in assignment to $!${name}; expected ${a.type} but got ${typeName(v)} (${raku(v)})`, 'X::TypeCheck::Assignment');
    }
    o[a ? attrProp(a) : attrKey(name)] = v;
    return v;
}
// the emitter's key for an attribute name: `-` and other non-identifier bytes are escaped as _xx
// The property an attribute lives in: the emitter's spelling (`$!dec-lo` is
// `self.a_dec_2dlo`), so every reader and writer — construction, accessors,
// clone, .raku, eqv, handles — must use this one, never the raw name.
const ATTR_KEYS = new Map();
function attrKey(n) { let k = ATTR_KEYS.get(n); if (k === undefined) { k = 'a_' + mangleAttr(n); ATTR_KEYS.set(n, k); } return k; }
// …of one attribute: the emitter's own choice where the bare name is taken (Js.cpp, attrPropOf)
function attrProp(a) { return a.key || attrKey(a.name); }
function mangleAttr(n) { let o = ''; for (const ch of n) o += /[A-Za-z0-9]/.test(ch) ? ch : Array.from(new TextEncoder().encode(ch), b => '_' + b.toString(16).padStart(2, '0')).join(''); return o; }

// --- named arguments -----------------------------------------------------------
function named(pairs) { return new RNamed(new Map(pairs)); }
function splitArgs(args) {
    if (args.length && args[args.length - 1] instanceof RNamed) return [args.slice(0, -1), args[args.length - 1].m];
    return [args, EMPTY_MAP];
}
const EMPTY_MAP = new Map();
// A Junction argument autothreads the call, as the interpreter's callCallable
// does: `fn` runs once per eigenstate and the answers make a junction of the
// same kind. `mask` has a '1' for each positional parameter that does not take
// a junction whole (null: every one, for a multi's dispatcher once no
// candidate took the junction), `keys` the named parameters that thread. An
// all/none threads before an any/one, wherever it stands (Rakudo's rule), and
// each call threads again, so further and nested junctions reach their
// leaves. Answers undefined when no argument needs it.
function autothread(fn, args, off, mask, keys) {
    let n = args.length, nm = null;
    if (n > off && args[n - 1] instanceof RNamed) { nm = args[n - 1].m; n--; }
    for (let pass = 0; pass < 2; pass++)
        for (let i = off; i < n; i++) {
            const j = args[i];
            if (!(j instanceof RJunction) || (mask !== null && mask[i - off] !== '1')) continue;
            if ((pass === 0) !== (j.kind === 'all' || j.kind === 'none')) continue;
            return threadOver(j, x => { const a = args.slice(); a[i] = x; return fn(...a); });
        }
    if (nm && keys) for (const k of keys) {
        const j = nm.get(k);
        if (j instanceof RJunction) return threadOver(j, x => { const a = args.slice(); a[n] = new RNamed(new Map(nm).set(k, x)); return fn(...a); });
    }
    return undefined;
}
function anyJunction(args) {
    for (const a of args) if (a instanceof RJunction || (a instanceof RNamed && [...a.m.values()].some(v => v instanceof RJunction))) return true;
    return false;
}
function threadOver(j, call) {
    const rs = j.items.map(call);
    return rs.some(r => r instanceof Promise) ? Promise.all(rs).then(v => new RJunction(j.kind, v)) : new RJunction(j.kind, rs);
}
// a code value (anonymous sub, typed pointy block) that autothreads: the
// wrapper is what callers see, so it keeps the closure's arity
function atWrap(f, mask, keys) {
    const w = function (...a) { const r = anyJunction(a) ? autothread(w, a, 0, mask, keys) : undefined; return r !== undefined ? r : f(...a); };
    Object.defineProperty(w, 'length', { value: f.length });
    return w;
}
function namedArg(m, keys, dflt) {
    for (const k of keys) if (m.has(k)) return m.get(k);
    return dflt;
}
function namedHash(m, skip) {          // *%_ / %named
    const h = new RHash();
    for (const [k, v] of m) if (!skip || !skip.has(k)) h.m.set(k, v);
    return h;
}
function checkNamed(m, allowed, who) {
    for (const k of m.keys()) if (!allowed.includes(k)) throw new RakuError(`Unexpected named argument '${k}' passed${who ? ' to ' + who : ''}`, 'X::AdHoc');
}
function notAny(pname) { throw new RakuError(`Type check failed in binding to parameter '${pname}'; expected Any but got Mu (Mu)`, 'X::TypeCheck::Binding::Parameter'); }
function arityError(who, expected, got) { if (got < expected) tooFew(who, expected, got); tooMany(who, expected, got); }
function tooMany(who, expected, got) { throw new RakuError(`Too many positionals passed${who ? ' to ' + who : ''}; expected ${expected} argument${expected === 1 ? '' : 's'} but got ${got}`, 'X::AdHoc'); }
function tooFew(who, expected, got) { throw new RakuError(`Too few positionals passed${who ? ' to ' + who : ''}; expected ${expected} argument${expected === 1 ? '' : 's'} but got ${got}`, 'X::AdHoc'); }
function typeCheck(v, tname, pname, who) {
    if (v instanceof RJunction) return v;
    if (!isa(v, tname)) throw new RakuError(`Type check failed in binding to parameter '${pname}'; expected ${tname} but got ${typeName(v)} (${raku(v)})`, 'X::TypeCheck::Binding::Parameter');
    return v;
}
function typeMatches(v, tname, def) {       // for multi-dispatch guards; def: 1 = :D, 2 = :U
    if (tname && !isa(v, tname)) return false;
    if (def === 1 && !defined(v)) return false;
    if (def === 2 && defined(v)) return false;
    return true;
}
function noMatch(who, args) { throw new RakuError(`Cannot resolve caller ${who}(${args.filter(a => !(a instanceof RNamed)).map(a => typeName(a) + (defined(a) ? '' : ':U')).join(', ')}); none of these signatures matches`, 'X::Multi::NoMatch'); }

// --- Capture -------------------------------------------------------------------
class RCapture {
    constructor(pos, named) { this.pos = pos; this.named = named || new Map(); }
    gist() { return '\\(' + this.pos.map(raku).concat(Array.from(this.named, ([k, v]) => pairRaku(pair(k, v)))).join(', ') + ')'; }
    raku() { return this.gist(); }
    Str() { return this.pos.map(str).join(' '); }
}
function capture(...args) { const [pos, named] = splitArgs(args); return new RCapture(pos, new Map(named)); }

// --- Set / Bag / Mix -------------------------------------------------------------
class RSetty {
    constructor(ty) { this.ty = ty; this.m = new Map(); }   // whichKey → {v, n}
    isSet() { return this.ty === T.Set || this.ty === T.SetHash; }
    isMix() { return this.ty === T.Mix || this.ty === T.MixHash; }
    add(v, n) {
        const k = whichKey(v); const e = this.m.get(k);
        if (this.isSet()) { if (!e) this.m.set(k, { v, n: true }); return; }
        const cnt = n === undefined ? 1 : n;
        if (e) e.n = add(e.n, cnt); else this.m.set(k, { v, n: cnt });
    }
    get(v) { const e = this.m.get(whichKey(v)); return e ? e.n : (this.isSet() ? false : 0); }
    has(v) { return this.m.has(whichKey(v)); }
    set(k, v) { const kk = whichKey(k); if (this.isSet()) { if (truthy(v)) this.m.set(kk, { v: k, n: true }); else this.m.delete(kk); } else { if (numeq(v, 0)) this.m.delete(kk); else { const e = this.m.get(kk); if (e) e.n = v; else this.m.set(kk, { v: k, n: v }); } } return v; }
    delete(k) { const kk = whichKey(k); const e = this.m.get(kk); this.m.delete(kk); return e ? e.n : (this.isSet() ? false : 0); }
    keysList() { return Array.from(this.m.values(), e => e.v); }
    valuesList() { return Array.from(this.m.values(), e => e.n); }
    pairsList() { return Array.from(this.m.values(), e => pair(e.v, e.n)); }
    listItems() { return this.pairsList(); }   // a Set iterates as its Pairs too, `elem => True`
    total() { let t = 0; for (const e of this.m.values()) t = this.isSet() ? t + 1 : add(t, e.n); return t; }
    elems() { return this.m.size; }
    sortedEntries() { return Array.from(this.m.values()).sort((a, b) => cmpNum(a.v, b.v)); }
    Str() { return this.sortedEntries().map(e => (this.isSet() || numeq(e.n, 1)) ? str(e.v) : str(e.v) + '(' + str(e.n) + ')').join(' '); }   // a weight of 1 is bare
    gist() {
        const ents = this.sortedEntries();
        const body = ents.map(e => this.isSet() ? gist(e.v) : gist(e.v) + '(' + gist(e.n) + ')').join(' ');
        return this.ty.name + '(' + body + ')';
    }
    raku() {
        const ents = this.sortedEntries();
        if (this.isSet()) return this.ty.name + '.new(' + ents.map(e => raku(e.v)).join(',') + ')';
        return '(' + ents.map(e => raku(e.v) + '=>' + raku(e.n)).join(',') + ').' + this.ty.name;
    }
    eqv(o) { if (this.ty !== o.ty || this.m.size !== o.m.size) return false; for (const [k, e] of this.m) { const f = o.m.get(k); if (!f || !eqv(e.n, f.n)) return false; } return true; }
    clone() { const c = new RSetty(this.ty); for (const [k, e] of this.m) c.m.set(k, { v: e.v, n: e.n }); return c; }
}
function mkSetty(ty, src) {
    const s = new RSetty(ty);
    const items = src.length === 1 && !(src[0] instanceof RSetty) ? itemsOf(src[0]) : src;   // (a Set's elements, below)
    for (const it of items) {
        if (it instanceof RPair && !(ty === T.Set || ty === T.SetHash)) { s.add(it.k, it.v); continue; }
        if (it instanceof RHash) { for (const [k, v] of it.m) s.add(k, v); continue; }
        if (it instanceof RSetty) { for (const e of it.m.values()) s.add(e.v, e.n); continue; }
        s.add(it);
    }
    return s;
}
function toSetty(v, ty) {
    if (v instanceof RSetty) { if (v.ty === ty) return v; const s = new RSetty(ty); for (const e of v.m.values()) s.add(e.v, e.n); return s; }
    if (v instanceof RHash) { const s = new RSetty(ty); for (const [k, x] of v.m) { if (ty === T.Set || ty === T.SetHash) { if (truthy(x)) s.add(k); } else s.add(k, x); } return s; }
    return mkSetty(ty, [v]);
}
function setOp(op, a, b) {
    const anyBag = (a instanceof RSetty && !a.isSet()) || (b instanceof RSetty && !b.isSet()) || op === '⊎' || op === '⊍';   // a Bag operand, or (+)/(.), lifts a list to a Bag with its counts
    const A = a instanceof RSetty ? a : toSetty(a, anyBag ? T.Bag : T.Set), B = b instanceof RSetty ? b : toSetty(b, anyBag ? T.Bag : T.Set);
    const baggy = !A.isSet() || !B.isSet();
    const ty = A.isMix() || B.isMix() ? T.Mix : baggy ? T.Bag : T.Set;
    const out = new RSetty(ty);
    switch (op) {
        case '∪': for (const e of A.m.values()) out.add(e.v, baggy ? (A.isSet() ? 1 : e.n) : undefined);
                  for (const e of B.m.values()) { const cur = out.m.get(whichKey(e.v)); const n = B.isSet() ? 1 : e.n; if (!baggy) out.add(e.v); else if (!cur) out.add(e.v, n); else if (lt(cur.n, n)) cur.n = n; }
                  return out;
        case '∩': for (const e of A.m.values()) if (B.has(e.v)) out.add(e.v, baggy ? (lt(A.isSet() ? 1 : e.n, B.isSet() ? 1 : B.get(e.v)) ? (A.isSet() ? 1 : e.n) : (B.isSet() ? 1 : B.get(e.v))) : undefined);
                  return out;
        case '∖': for (const e of A.m.values()) { if (!baggy) { if (!B.has(e.v)) out.add(e.v); } else { const n = sub(A.isSet() ? 1 : e.n, B.isSet() ? (B.has(e.v) ? 1 : 0) : B.get(e.v)); if (gt(n, 0)) out.add(e.v, n); } }
                  return out;
        case '⊖': for (const e of A.m.values()) if (!B.has(e.v)) out.add(e.v); for (const e of B.m.values()) if (!A.has(e.v)) out.add(e.v); return out;
        case '⊎': for (const e of A.m.values()) out.add(e.v, A.isSet() ? 1 : e.n); for (const e of B.m.values()) out.add(e.v, B.isSet() ? 1 : e.n); if (out.ty === T.Set) { const o2 = new RSetty(T.Bag); for (const e of A.m.values()) o2.add(e.v, 1); for (const e of B.m.values()) o2.add(e.v, 1); return o2; } return out;
    }
    throw new RakuError('unknown set operator ' + op);
}
function setRel(op, a, b) {
    const A = a instanceof RSetty ? a : toSetty(a, T.Set), B = b instanceof RSetty ? b : toSetty(b, T.Set);
    switch (op) {
        case '⊆': for (const e of A.m.values()) if (!B.has(e.v) || (!A.isSet() && lt(B.get(e.v), e.n))) return false; return true;
        case '⊂': return setRel('⊆', A, B) && A.m.size !== B.m.size;
        case '⊇': return setRel('⊆', B, A);
        case '⊃': return setRel('⊂', B, A);
        case '≡': return A.eqv(B) || (A.m.size === B.m.size && Array.from(A.m.keys()).every(k => B.m.has(k)));
    }
    return false;
}
function elem(v, s) { if (s instanceof RSetty) return s.has(v); if (s instanceof RHash) return s.m.has(hashKey(v)); return itemsOf(s).some(x => eqv(x, v) || (isNumeric(x) && isNumeric(v) && numeq(x, v))); }

// --- Version ---------------------------------------------------------------------
class RVersion {
    constructor(s) { this.s = str(s).replace(/^v/, ''); this.plus = this.s.endsWith('+'); this.parts = this.s.replace(/\+$/, '').split('.').map(p => /^\d+$/.test(p) ? Number(p) : p); }
    Str() { return this.s; }
    cmp(o) { const c = this.cmpParts(o); return c !== 0 ? c : (this.plus ? 1 : 0) - (o.plus ? 1 : 0); }   // v1.0+ is later than v1.0
    cmpParts(o) {   // ordering: a wildcard part sorts below any concrete part
        const n = Math.max(this.parts.length, o.parts.length);
        for (let i = 0; i < n; i++) {
            const a = this.parts[i] ?? 0, b = o.parts[i] ?? 0;
            if (a === '*' && b === '*') continue;
            if (a === '*') return -1;
            if (b === '*') return 1;
            if (typeof a === 'number' && typeof b === 'number') { if (a !== b) return a < b ? -1 : 1; continue; }
            const sa = String(a), sb = String(b); if (sa !== sb) return sa < sb ? -1 : 1;
        }
        return 0;
    }
    accepts(pat) {   // matching: the pattern's `*` matches any part, a trailing `*` the rest; `+` means this or later
        if (pat.plus) return this.cmpParts(pat) >= 0;
        const n = Math.max(this.parts.length, pat.parts.length);
        for (let i = 0; i < n; i++) {
            const pb = pat.parts[i];
            if (pb === '*') { if (i === pat.parts.length - 1) return true; continue; }
            const pa = this.parts[i] ?? 0;
            if (pa === '*') continue;
            if (String(pa) !== String(pb ?? 0)) return false;
        }
        return true;
    }
}
// --- Date / DateTime (the small subset) -------------------------------------------
class RDate {
    // `fmt` is a `:formatter(&code)` block. It renders the value EVERYWHERE a
    // string is wanted (str() routes every coercion through Str()), and rides
    // along to Dates derived from this one — .succ, .later, .truncated-to.
    constructor(ty, d, fmt) { this.ty = ty; this.d = d; if (fmt) this.fmt = fmt; }
    iso() { const d = this.d; const p = n => String(n).padStart(2, '0'); const ymd = d.getUTCFullYear() + '-' + p(d.getUTCMonth() + 1) + '-' + p(d.getUTCDate()); if (this.ty === T.Date) return ymd; return ymd + 'T' + p(d.getUTCHours()) + ':' + p(d.getUTCMinutes()) + ':' + p(d.getUTCSeconds()) + 'Z'; }
    // A formatter that stringifies its own argument is unbounded; render the
    // ISO form on re-entry rather than blowing the stack.
    Str() { if (typeof this.fmt !== 'function' || this.fmting) return this.iso(); this.fmting = true; try { return str(this.fmt(this)); } finally { this.fmting = false; } }
    raku() { const d = this.d; if (this.ty === T.Date) return 'Date.new(' + d.getUTCFullYear() + ',' + (d.getUTCMonth() + 1) + ',' + d.getUTCDate() + ')'; return 'DateTime.new(' + [d.getUTCFullYear(), d.getUTCMonth() + 1, d.getUTCDate(), d.getUTCHours(), d.getUTCMinutes(), d.getUTCSeconds()].join(',') + ')'; }
    daycount() { return Math.floor(this.d.getTime() / 86400000) + 40587; }   // Modified Julian Day
    numeric() { return this.ty === T.Date ? this.daycount() : this.d.getTime() / 1000; }
}
function dateNew(ty, args) {
    const [pos, named] = splitArgs(args);
    const fmt = named.get('formatter');
    // A Dateish or Instant argument is the day/instant it NAMES, not a POSIX
    // reading: the fall-through below multiplies `toFloat(pos[0])` by 1000, and
    // a Date numifies to its DAYCOUNT, so `Date.new($d)` answered 1970-01-01.
    // A Date target keeps the civil day (this runtime has no timezone of its
    // own, so the civil day and the UTC day are the same one); a DateTime
    // target keeps the whole instant, and a Date source is its midnight.
    if (pos.length === 1 && pos[0] instanceof RDate) {
        const s0 = pos[0].d;
        return new RDate(ty, ty === T.Date
            ? new Date(Date.UTC(s0.getUTCFullYear(), s0.getUTCMonth(), s0.getUTCDate()))
            : new Date(s0), fmt);
    }
    if (pos.length === 1) { if (typeof pos[0] === 'string' && !(ty === T.Date ? /^\d{4}-\d\d-\d\d$/ : /^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d/).test(pos[0])) throw new RakuError(`Invalid ${ty.name} string '${pos[0]}'; use ${ty === T.Date ? 'yyyy-mm-dd' : 'yyyy-mm-ddThh:mm:ssZ or yyyy-mm-ddThh:mm:ss+01:00'} instead`, 'X::Temporal::InvalidFormat'); return new RDate(ty, new Date(typeof pos[0] === 'string' ? pos[0] + (ty === T.Date ? 'T00:00:00Z' : '') : toFloat(pos[0]) * 1000), fmt); }
    if (pos.length >= 3) return new RDate(ty, new Date(Date.UTC(Number(pos[0]), Number(pos[1]) - 1, Number(pos[2]), Number(pos[3] || 0), Number(pos[4] || 0), Number(pos[5] || 0))), fmt);
    const g = k => named.has(k) ? Number(toInt(named.get(k))) : 0;
    return new RDate(ty, new Date(Date.UTC(g('year'), (named.has('month') ? g('month') : 1) - 1, named.has('day') ? g('day') : 1, g('hour'), g('minute'), g('second'))), fmt);
}
// --- IO shells; the host adapter (70-host.js) does the work ---------------------------
// cwd: the $*CWD the path was made under, which a relative one keeps meaning
// after a chdir, as in Rakudo (Codex review 2026-11-14, finding 09)
class RIOPath { constructor(path, cwd) { this.path = path; this.cwd = cwd !== undefined ? cwd : (typeof host === 'object' && host ? host.cwd : undefined); } }
class RIOHandle { constructor(kind, path) { this.kind = kind; this.path = path; this.buf = ''; this.pos = 0; this.eof = false; this.lines = null; } }

Object.assign(R, {
    RScalar, die, failure, fail, sink, exc, isControl, excMessage, excType, excPayload, mkExType, rethrow, warn, TakeCtl, take, gather, gatherEager,
    defClass, construct, buildObj, cloneObj, enumType, enumFromKeys, enumFromValue, attrGet, attrSet, named, splitArgs, autothread, anyJunction, atWrap, namedArg, namedHash, checkNamed,
    tooMany, tooFew, arityError, notAny, typeCheck, typeMatches, noMatch, RCapture, capture, RSetty, mkSetty, toSetty, setOp, setRel, elem,
    RVersion, RDate, dateNew, RIOPath, RIOHandle, EMPTY_MAP,
});
