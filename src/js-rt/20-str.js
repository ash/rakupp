// Strings: graphemes (UAX #29, the same rule chain as src/Unicode.cpp over the
// same generated tables), and the Str methods the core covers.

// --- grapheme-cluster breaks ------------------------------------------------
const GB_Other = 0, GB_CR = 1, GB_LF = 2, GB_Control = 3, GB_Extend = 4, GB_ZWJ = 5, GB_RI = 6, GB_Prepend = 7,
      GB_SpacingMark = 8, GB_L = 9, GB_V = 10, GB_T = 11, GB_LV = 12, GB_LVT = 13, GB_ExtPict = 14;
function gbProp(cp) {
    if (cp < 0x300) {
        if (cp === 0x0D) return GB_CR;
        if (cp === 0x0A) return GB_LF;
        if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F)) return GB_Control;
        if (cp === 0xA9 || cp === 0xAE) return GB_ExtPict;
        if (cp === 0xAD) return GB_Control;
        return GB_Other;
    }
    if (cp === 0x200D) return GB_ZWJ;
    if (cp >= 0x1F1E6 && cp <= 0x1F1FF) return GB_RI;
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0xA960 && cp <= 0xA97C)) return GB_L;
    if ((cp >= 0x1160 && cp <= 0x11A7) || (cp >= 0xD7B0 && cp <= 0xD7C6)) return GB_V;
    if ((cp >= 0x11A8 && cp <= 0x11FF) || (cp >= 0xD7CB && cp <= 0xD7FB)) return GB_T;
    if (cp >= 0xAC00 && cp <= 0xD7A3) return ((cp - 0xAC00) % 28 === 0) ? GB_LV : GB_LVT;
    let lo = 0, hi = GBRANGE.length / 3;
    while (lo < hi) {
        const mid = (lo + hi) >> 1;
        const s = GBRANGE[mid * 3], e = GBRANGE[mid * 3 + 1];
        if (cp < s) hi = mid;
        else if (cp > e) lo = mid + 1;
        else switch (GBRANGE[mid * 3 + 2]) {
            case 1: return GB_Extend;
            case 2: return GB_SpacingMark;
            case 3: return GB_Control;
            case 4: return GB_Prepend;
            case 5: return GB_ExtPict;
            default: return GB_Other;
        }
    }
    return GB_Other;
}
function incbProp(cp) {
    let lo = 0, hi = INCB.length / 3;
    while (lo < hi) {
        const mid = (lo + hi) >> 1;
        const s = INCB[mid * 3], e = INCB[mid * 3 + 1];
        if (cp < s) hi = mid; else if (cp > e) lo = mid + 1; else return INCB[mid * 3 + 2];
    }
    return 0;
}
// Split into grapheme clusters. ASCII strings are their own characters.
function graphemes(s) {
    if (unitIsGrapheme(s)) return s.split('');
    const out = [];
    let start = 0, i = 0;
    const n = s.length;
    let first = s.codePointAt(0);
    let prev = gbProp(first), pictSeq = prev === GB_ExtPict, riRun = prev === GB_RI ? 1 : 0,
        incbState = incbProp(first) === 1 ? 2 : 0;
    i = first > 0xFFFF ? 2 : 1;
    while (i < n) {
        const cp = s.codePointAt(i);
        const cur = gbProp(cp), ip = incbProp(cp);
        let brk;
        if (prev === GB_CR && cur === GB_LF) brk = false;
        else if (prev === GB_Control || prev === GB_CR || prev === GB_LF) brk = true;
        else if (cur === GB_Control || cur === GB_CR || cur === GB_LF) brk = true;
        else if (prev === GB_L && (cur === GB_L || cur === GB_V || cur === GB_LV || cur === GB_LVT)) brk = false;
        else if ((prev === GB_LV || prev === GB_V) && (cur === GB_V || cur === GB_T)) brk = false;
        else if ((prev === GB_LVT || prev === GB_T) && cur === GB_T) brk = false;
        else if (cur === GB_Extend || cur === GB_ZWJ) brk = false;
        else if (cur === GB_SpacingMark) brk = false;
        else if (prev === GB_Prepend) brk = false;
        else if (incbState === 2 && ip === 2) brk = false;
        else if (pictSeq && prev === GB_ZWJ && cur === GB_ExtPict) brk = false;
        else if (prev === GB_RI && cur === GB_RI && (riRun % 2 === 1)) brk = false;
        else brk = true;
        if (brk) { out.push(s.slice(start, i)); start = i; }
        riRun = (cur === GB_RI) ? (brk ? 1 : riRun + 1) : 0;
        if (cur === GB_ExtPict) pictSeq = true;
        else if (!brk && pictSeq && (cur === GB_Extend || cur === GB_ZWJ)) pictSeq = true;
        else pictSeq = false;
        incbState = (ip === 1 || (incbState === 2 && ip === 3)) ? 2 : 0;   // GB9c, Unicode 18
        prev = cur;
        i += cp > 0xFFFF ? 2 : 1;
    }
    out.push(s.slice(start));
    return out;
}
// The grapheme starting at t[i], without segmenting all of the rest of t: a
// window is enough once a boundary falls inside it (the rule looks one ahead).
function firstGrapheme(t, i) { for (let w = 32; ; w *= 4) { const g = graphemes(t.slice(i, i + w))[0]; if (g.length < w || i + w >= t.length) return g; } }
function chars(s) { s = str(s); return unitIsGrapheme(s) ? s.length : graphemes(s).length; }
function codes(s) { let n = 0; for (const _ of str(s)) n++; return n; }
function substr(s, from, len) {
    s = str(s);
    const g = unitIsGrapheme(s) ? null : graphemes(s);
    const total = g ? g.length : s.length;
    // a start before the beginning is refused as one past the end is, with
    // Rakudo's hint when there is a distance to name (`*-10` for 10, `*-2`
    // for -2, none for -4 in a string of 3), as the interpreter's substr
    const f = typeof from === 'function' ? toInt(from(total)) : toInt(from);
    if (f < 0 || f > total) throw new RakuError(`Start argument to substr out of range. Is: ${f}, should be in 0..${total}; ${-f > total ? '' : `use *-${Math.abs(f)} if you want to index relative to the end`}`, 'X::OutOfRange');
    // …and the length: `*` and Inf are the rest, a callable is handed the
    // length still available, and a negative one is refused, not read as none
    const rest = total - f;
    const l = len === undefined || len instanceof RWhatever || len === T.Whatever ||
              (typeof len !== 'function' && toFloat(len) === Infinity) ? rest
            : typeof len === 'function' ? toInt(len(rest)) : toInt(len);
    if (l < 0) throw new RakuError(`Number of characters argument to substr out of range. Is: ${l}, should be in 0..^Inf; use *${l} if you want to index relative to the end`, 'X::OutOfRange');
    return g ? g.slice(f, f + l).join('') : s.substr(f, l);
}
function flip(s) { s = str(s); return unitIsGrapheme(s) ? s.split('').reverse().join('') : graphemes(s).reverse().join(''); }
function uc(s) { return str(s).toUpperCase(); }
function lc(s) { return str(s).toLowerCase(); }
function tc(s) { s = str(s); if (s === '') return s; const g = graphemes(s); return g[0].toUpperCase() + g.slice(1).join(''); }
function tclc(s) { return tc(lc(s)); }
function wordcase(s) { return str(s).replace(/[^\s]+/g, w => tclc(w)); }
function fc(s) { return str(s).toUpperCase().toLowerCase(); }   // full folding: ß → ss, ς → σ
function trim(s) { return str(s).replace(/^\s+|\s+$/g, ''); }
function trimLeading(s) { return str(s).replace(/^\s+/, ''); }
function trimTrailing(s) { return str(s).replace(/\s+$/, ''); }
function chomp(s) { s = str(s); return s.endsWith('\n') ? s.slice(0, -1) : s; }
function chop(s, n = 1) { s = str(s); const g = graphemes(s); return g.slice(0, Math.max(0, g.length - toInt(n))).join(''); }
function ord(s) { s = str(s); return s === '' ? Nil : s.codePointAt(0); }
function chr(n) { return String.fromCodePoint(Number(toInt(n))); }
function ords(s) { return mkList(Array.from(str(s), c => c.codePointAt(0))); }
function chrs(l) { return arr(l).map(chr).join(''); }
function strIndex(s, needle, start) {
    s = str(s); needle = str(needle);
    if (unitIsGrapheme(s)) { const i = s.indexOf(needle, start === undefined ? 0 : toInt(start)); return i < 0 ? Nil : i; }
    const g = graphemes(s), ng = graphemes(needle);
    const from = start === undefined ? 0 : toInt(start);
    outer: for (let i = from; i + ng.length <= g.length; i++) {
        for (let j = 0; j < ng.length; j++) if (g[i + j] !== ng[j]) continue outer;
        return i;
    }
    return Nil;
}
function strRindex(s, needle, start) {
    s = str(s); needle = str(needle);
    const i = s.lastIndexOf(needle, start === undefined ? Infinity : toInt(start));
    if (i < 0) return Nil;
    return unitIsGrapheme(s) ? i : graphemes(s.slice(0, i)).length;
}
function contains(s, needle, start) {
    if (needle instanceof RJunction) return junctionOp(x => contains(s, x, start), needle, null);
    if (needle instanceof RRegex) return !!runSearch(str(s), needle, null, start === undefined ? 0 : toInt(start));
    return str(s).indexOf(str(needle), start === undefined ? 0 : toInt(start)) >= 0;
}
function startsWith(s, p) { return str(s).startsWith(str(p)); }
function endsWith(s, p) { return str(s).endsWith(str(p)); }
function strSplit(s, sep, limit, named) {
    s = str(s);
    const skipEmpty = named && truthy(named.get('skip-empty'));
    let parts;
    const adverbed = named && ['v', 'k', 'kv', 'p'].some(k => truthy(named.get(k) ?? false));
    if (sep instanceof RRegex) parts = regexSplit(s, sep, limit, named);
    else if (sep instanceof RList) parts = splitPieces(s, sep.arr().map(x => x instanceof RRegex ? x : str(x)), limit, named);
    else {
        const d = str(sep);
        if (d === '') parts = ['', ...graphemes(s), ''];
        else if (adverbed) parts = splitPieces(s, [d], limit, named);
        else parts = s.split(d);
        if (limOf(limit) !== Infinity) {
            const l = limOf(limit);
            if (l > 0 && parts.length > l) { const head = parts.slice(0, l - 1); head.push(parts.slice(l - 1).join(d)); parts = head; }
        }
    }
    if (skipEmpty) parts = parts.filter(p => p !== '');
    return mkSeq(parts);   // split answers a Seq
}
// split on a LIST of separators (strings or regexes): at each position the longest wins, ties to the earlier one;
// :v / :k / :kv / :p interleave the separator, its index in the list, both, or the pair
const limOf = (l) => l === undefined || l === null || l instanceof RWhatever || typeof l === 'function' || l === T.Whatever || toFloat(l) === Infinity ? Infinity : Number(toInt(l));
function splitPieces(s, seps, limit, named) {
    const v = named && truthy(named.get('v') ?? false), kk = named && truthy(named.get('k') ?? false), kv = named && truthy(named.get('kv') ?? false), p = named && truthy(named.get('p') ?? false);
    const lim = limOf(limit);
    const out = []; let last = 0, pieces = 0, i = 0;
    while (i < s.length && pieces < lim - 1) {
        let best = -1, bestEnd = -1;
        for (let j = 0; j < seps.length; j++) {
            const sp = seps[j]; let e = -1;
            if (sp instanceof RRegex) e = matchEndAt(s, sp, i); else if (sp !== '' && s.startsWith(sp, i)) e = i + sp.length;
            if (e > bestEnd) { bestEnd = e; best = j; }
        }
        if (bestEnd > i) {
            out.push(s.slice(last, i)); pieces++;
            const val = seps[best] instanceof RRegex ? new RMatch(s, i, bestEnd) : s.slice(i, bestEnd);
            if (v) out.push(val); else if (kk) out.push(best); else if (kv) out.push(best, val); else if (p) out.push(new RPair(best, val));
            last = i = bestEnd;
        } else i++;
    }
    out.push(s.slice(last));
    return out;
}
function words(s, limit) { s = str(s).trim(); const w = s === '' ? [] : s.split(/\s+/); return mkList(limOf(limit) !== Infinity ? w.slice(0, limOf(limit)) : w); }
function lines(s) { s = str(s); if (s === '') return mkList([]); const l = s.split('\n'); if (l[l.length - 1] === '') l.pop(); return mkList(l.map(x => x.endsWith('\r') ? x.slice(0, -1) : x)); }
function comb(s, pat, ...rest) {
    s = str(s);
    const [cpos, cnamed] = splitArgs(rest); const limit = cpos[0];
    if (pat === undefined || pat instanceof RNamed) return mkList(graphemes(s));
    if (pat instanceof RRegex) {
        if (truthy(cnamed.get('match') ?? false)) { const ms = allMatches(s, pat, null, false); return mkList(limit !== undefined ? ms.slice(0, Number(toInt(limit))) : ms); }   // :match — the Match objects
        return regexComb(s, pat, limit);
    }
    if (typeof pat === 'number' || typeof pat === 'bigint') {
        const n = Number(pat), g = graphemes(s), out = [];
        for (let i = 0; i < g.length; i += n) out.push(g.slice(i, i + n).join(''));
        return mkList(out);
    }
    const p = str(pat), out = [];
    if (p === '') return mkList(graphemes(s));
    if (unitIsGrapheme(s)) {
        let i = 0; while ((i = s.indexOf(p, i)) >= 0) { out.push(p); i += p.length; if (limit !== undefined && out.length >= toInt(limit)) break; }
        return mkList(out);
    }
    // whole clusters only, as the interpreter's graphemeFind: "a\r\nb".comb("\n") finds none
    const g = graphemes(s), ng = graphemes(p);
    outer: for (let i = 0; i + ng.length <= g.length; ) {
        for (let j = 0; j < ng.length; j++) if (g[i + j] !== ng[j]) { i++; continue outer; }
        out.push(p); i += ng.length;
        if (limit !== undefined && out.length >= toInt(limit)) break;
    }
    return mkList(out);
}
function indent(s, n) {
    const k = toInt(n);
    if (k >= 0) { const pad = ' '.repeat(k); return str(s).split('\n').map(l => l === '' ? l : pad + l).join('\n'); }
    return str(s).split('\n').map(l => l.replace(new RegExp('^\\s{0,' + (-k) + '}'), '')).join('\n');
}
function strRepeatList(s, n) { return xrepeat(s, n); }
function strJoin(l, sep) { return arr(l).map(str).join(sep === undefined ? '' : str(sep)); }
function strEncode(s, ...a) {
    const [pos, named] = splitArgs(a);
    const enc = pos.length ? str(pos[0]).toLowerCase().replace(/[-_]/g, '') : 'utf8';
    if (enc === 'ascii' || enc === 'latin1' || enc === 'iso88591') {   // one byte per code point, :replacement for the rest
        const limit = enc === 'ascii' ? 128 : 256;
        let rep = named.get('replacement'); rep = rep === undefined ? null : (rep === true ? '?' : str(rep));
        const out = [];
        for (const ch of str(s)) { const cp = ch.codePointAt(0); if (cp < limit) out.push(cp); else if (rep !== null) { for (const r of rep) out.push(r.codePointAt(0)); } else throw new RakuError(`Error encoding ${enc === 'ascii' ? 'ASCII' : 'Latin-1'} string: could not encode codepoint ${cp}`); }
        return mkList(out);
    }
    return mkList(Array.from(new TextEncoder().encode(str(s))));
}
function isNumericStr(s) { try { strToNumeric(s); return true; } catch (e) { return false; } }
function strParseNumeric(s, what) {
    const n = strToNumeric(str(s));
    return n;
}
function strInt(s) { return toInt(strToNumeric(str(s))); }
function strNum(s) { const n = strToNumeric(str(s)); return typeof n === 'number' && !Number.isInteger(n) ? n : mkNum(toFloat(n)); }
function strRat(s) { const n = strToNumeric(str(s)); return n instanceof RRat ? n : mkRat(big(toInt(n)), 1n); }
function succ(v) { return inc(v); }
function pred(v) { return dec(v); }
function strNfc(s) { return str(s).normalize('NFC'); }
function strNfd(s) { return str(s).normalize('NFD'); }
function samecase(s, pat) {
    const a = graphemes(str(s)), p = graphemes(str(pat));
    return a.map((c, i) => { const q = p[Math.min(i, p.length - 1)]; return q === q.toUpperCase() && q !== q.toLowerCase() ? c.toUpperCase() : q === q.toLowerCase() && q !== q.toUpperCase() ? c.toLowerCase() : c; }).join('');
}
function strTrans(s, pairs, named) {
    s = str(s);
    const map = new Map();
    const ps = pairs instanceof RList ? pairs.arr() : [pairs];
    const squash = named && truthy(named.get('s') ?? named.get('squash') ?? false), del = named && truthy(named.get('d') ?? named.get('delete') ?? false);
    const comp = named && truthy(named.get('c') ?? named.get('complement') ?? false);
    if (ps.some(p => p instanceof RPair && p.k instanceof RRegex)) return transRegex(s, ps, squash);
    // A LIST key may name whole strings, not characters — `.trans(['&', '<'] =>
    // ['&amp;', '&lt;'])` is how HTML is escaped — and a multi-character key
    // cannot live in the per-grapheme map below. Those go to the longest-match
    // scan, which is the same one a regex key takes.
    if (ps.some(p => p instanceof RPair && expandTrans(p.k).some(f => graphemes(f).length !== 1)))
        return transRegex(s, ps, squash);
    // :complement — the left side names what to KEEP; every other character
    // becomes the first replacement character, or goes when there is none
    let compTo = null;
    for (const p of ps) {
        if (!(p instanceof RPair)) continue;
        const from = expandTrans(p.k), to = expandTrans(p.v);
        if (compTo === null && from.length) compTo = to.length ? to[0] : '';
        for (let i = 0; i < from.length; i++) map.set(from[i], del ? (i < to.length ? to[i] : '') : (to.length ? to[Math.min(i, to.length - 1)] : ''));
    }
    let out = '', prev = null;   // :squash — a run of characters mapping to the same replacement becomes one
    for (const g of graphemes(s)) {
        if (comp && compTo !== null) {
            if (map.has(g)) { out += g; prev = null; continue; }
            if (squash && prev === compTo) continue;
            out += compTo; prev = compTo;
            continue;
        }
        if (!map.has(g)) { out += g; prev = null; continue; }
        const r = map.get(g);
        if (squash && prev === r) continue;
        out += r; prev = r;
    }
    return out;
}
// .trans with a regex key: at each position the longest match among all the pairs wins
function transRegex(s, ps, squash) {
    let out = ''; let i = 0, prev = null;
    while (i < s.length) {
        let bestEnd = -1, bestRep = '';
        for (const p of ps) {
            if (!(p instanceof RPair)) continue;
            if (p.k instanceof RRegex) { const e = matchEndAt(s, p.k, i); if (e > bestEnd) { bestEnd = e; bestRep = typeof p.v === 'function' ? str(p.v(new RMatch(s, i, e))) : str(p.v); } }
            else { const from = expandTrans(p.k), to = expandTrans(p.v); for (let j = 0; j < from.length; j++) if (s.startsWith(from[j], i) && i + from[j].length > bestEnd) { bestEnd = i + from[j].length; bestRep = to.length ? to[Math.min(j, to.length - 1)] : ''; } }
        }
        if (bestEnd > i) { if (!(squash && prev === bestRep)) out += bestRep; prev = bestRep; i = bestEnd; } else { const e = clusterEnd(s, i); out += s.slice(i, e); i = e; prev = null; }
    }
    return out;
}
function expandTrans(v) {
    // Inside a LIST an element is one whole search term: `['&amp;']` is the five
    // characters, not five one-character terms. Splitting them into graphemes
    // paired the two sides off by position — `"` mapped to the `p` of `&quot;` —
    // and produced text that looked escaped and was not. A nested list or a
    // Range inside the list still expands.
    if (v instanceof RList) return v.arr().flatMap(x => (x instanceof RList || x instanceof RRange) ? expandTrans(x) : [str(x)]);
    if (v instanceof RRange) return arr(v).map(str);
    const s = str(v);
    if (!s.includes('..')) return graphemes(s);
    const out = []; const g = graphemes(s);
    for (let i = 0; i < g.length; i++) {
        if (i + 3 < g.length && g[i + 1] === '.' && g[i + 2] === '.') {   // a..z inside the string
            const lo = g[i].codePointAt(0), hi = g[i + 3].codePointAt(0);
            for (let c = lo; c <= hi; c++) out.push(String.fromCodePoint(c));
            i += 3;
        } else out.push(g[i]);
    }
    return out;
}
// sprintf — the subset the corpus uses: %s %d %i %u %f %e %g %x %X %o %b %c %% with flags, width, precision, `*`
function sprintf(fmt, ...args) {
    fmt = str(fmt);
    let ai = 0;
    const next = () => { if (ai >= args.length) throw new RakuError('Your printf-style directives specify ' + (ai + 1) + ' arguments, but ' + args.length + ' argument' + (args.length === 1 ? ' was' : 's were') + ' supplied', 'X::Str::Sprintf::Directives::Count'); return args[ai++]; };
    let out = '';
    for (let i = 0; i < fmt.length; i++) {
        const c = fmt[i];
        if (c !== '%') { out += c; continue; }
        i++;
        if (fmt[i] === '%') { out += '%'; continue; }
        let flags = '';
        while ('-+ 0#'.includes(fmt[i])) flags += fmt[i++];
        let width = '';
        if (fmt[i] === '*') { width = String(toInt(next())); i++; } else while (fmt[i] >= '0' && fmt[i] <= '9') width += fmt[i++];
        let prec = null;
        if (fmt[i] === '.') { i++; prec = ''; if (fmt[i] === '*') { prec = String(toInt(next())); i++; } else while (fmt[i] >= '0' && fmt[i] <= '9') prec += fmt[i++]; if (prec === '') prec = '0'; }
        while ('hlqLV'.includes(fmt[i])) i++;
        const conv = fmt[i];
        let s;
        const left = flags.includes('-'), zero = flags.includes('0') && !left, plus = flags.includes('+'), space = flags.includes(' '), alt = flags.includes('#');
        const signed = (neg, body) => neg ? '-' + body : plus ? '+' + body : space ? ' ' + body : body;
        const padNum = (sign, body) => {
            const w = width === '' ? 0 : parseInt(width, 10);
            if (zero && sign.length + body.length < w) body = '0'.repeat(w - sign.length - body.length) + body;
            return sign + body;
        };
        switch (conv) {
            case 's': s = str(next()); if (prec !== null) s = graphemes(s).slice(0, parseInt(prec, 10)).join(''); break;
            case 'd': case 'i': case 'u': {
                const v = toInt(toNumeric(next()));
                let b = big(v); const neg = b < 0n; if (neg) b = -b;
                let body = b.toString();
                if (prec !== null) while (body.length < parseInt(prec, 10)) body = '0' + body;
                s = padNum(neg ? '-' : plus ? '+' : space ? ' ' : '', body);
                break;
            }
            case 'f': case 'F': { const v = toFloat(next()); const p = prec === null ? 6 : parseInt(prec, 10); const neg = v < 0 || Object.is(v, -0); let body = Number.isFinite(v) ? Math.abs(v).toFixed(p) : numToStr(Math.abs(v)); s = padNum(neg ? '-' : plus ? '+' : space ? ' ' : '', body); break; }
            case 'e': case 'E': { const v = toFloat(next()); const p = prec === null ? 6 : parseInt(prec, 10); const neg = v < 0; let body = Math.abs(v).toExponential(p).replace(/e([+-])(\d)$/, 'e$10$2'); if (conv === 'E') body = body.toUpperCase(); s = padNum(neg ? '-' : plus ? '+' : space ? ' ' : '', body); break; }
            case 'g': case 'G': { const v = toFloat(next()); const p = prec === null ? 6 : Math.max(1, parseInt(prec, 10)); const neg = v < 0; let body = fmtG(Math.abs(v), p); if (conv === 'G') body = body.toUpperCase(); s = padNum(neg ? '-' : plus ? '+' : space ? ' ' : '', body); break; }
            case 'x': case 'X': case 'o': case 'b': case 'B': {
                let b = big(toInt(toNumeric(next()))); const neg = b < 0n; if (neg) b = -b;
                const base = conv === 'o' ? 8 : (conv === 'b' || conv === 'B') ? 2 : 16;
                let body = b.toString(base); if (conv === 'X') body = body.toUpperCase();
                if (prec !== null) while (body.length < parseInt(prec, 10)) body = '0' + body;
                const pre = alt && b !== 0n ? (conv === 'o' ? '0' : conv === 'x' ? '0x' : conv === 'X' ? '0X' : '0b') : '';
                s = padNum((neg ? '-' : '') + pre, body);
                break;
            }
            case 'c': s = chr(next()); break;
            default: throw new RakuError(`Directive ${conv} not applicable`, 'X::Str::Sprintf::Directives::Unsupported');
        }
        const w = width === '' ? 0 : parseInt(width, 10);
        const cl = chars(s);
        if (cl < w) s = left ? s + ' '.repeat(w - cl) : ' '.repeat(w - cl) + s;
        out += s;
    }
    if (ai < args.length) throw new RakuError('Your printf-style directives specify ' + ai + ' argument' + (ai === 1 ? '' : 's') + ', but ' + args.length + ' argument' + (args.length === 1 ? ' was' : 's were') + ' supplied', 'X::Str::Sprintf::Directives::Count');
    return out;
}
function fmt(v, f) { return sprintf(f === undefined ? '%s' : f, v); }
// Str.Int / .Num etc. for the base-N methods
function parseBase(s, base) {
    s = str(s).replace(/_/g, '');
    let neg = false; if (s[0] === '-') { neg = true; s = s.slice(1); } else if (s[0] === '+') s = s.slice(1);
    const b = Number(toInt(base));
    const digits = '0123456789abcdefghijklmnopqrstuvwxyz';
    let n = 0n; const bb = BigInt(b);
    for (const ch of s.toLowerCase()) {
        const d = digits.indexOf(ch);
        if (d < 0 || d >= b) throw new RakuError(`Cannot convert string to number: base-${b} number must begin with valid digits or '.' in '${s}'`, 'X::Str::Numeric');
        n = n * bb + BigInt(d);
    }
    return normBig(neg ? -n : n);
}
function toBase(v, base, digits) {
    const b = Number(toInt(base)), x = toNumeric(v);
    if (x instanceof RRat || x instanceof RNum || (typeof x === 'number' && !Number.isInteger(x))) {
        const f = toFloat(x);
        let ip = Math.trunc(f), fp = Math.abs(f - ip);
        let s = big(ip).toString(b).toUpperCase();
        if (fp > 0) { s += '.'; for (let i = 0; i < 10 && fp > 0; i++) { fp *= b; const d = Math.floor(fp); s += d.toString(b).toUpperCase(); fp -= d; } }
        return s;
    }
    // an Int has no fraction: the digits asked for are zeros
    const n = digits === undefined || digits instanceof RWhatever ? 0 : Number(toInt(digits));
    return big(x).toString(b).toUpperCase() + (n > 0 ? '.' + '0'.repeat(n) : '');
}
function strUniname(s) { return Nil; }

Object.assign(R, {
    graphemes, chars, codes, substr, flip, uc, lc, tc, tclc, wordcase, fc, trim, trimLeading, trimTrailing, chomp, chop,
    ord, chr, ords, chrs, strIndex, strRindex, contains, startsWith, endsWith, strSplit, words, lines, comb, indent,
    strJoin, strEncode, strInt, strNum, strRat, succ, pred, strNfc, strNfd, samecase, strTrans, sprintf, fmt,
    parseBase, toBase, isNumericStr, strToNumeric,
});
