// CoreLanes.cpp — built-in methods a call reaches without the method chain
//
// `$t.contains('x')`, `@a.shift`, `%h.keys`, `$x.floor`: the methods programs
// call most on a plain Str, number, Array or Hash. The general arms answer them, after
// methodCallInner and its five parts have walked past every other kind of
// invocant and every other name: about 3,000 instructions to reach an arm of
// 70. Here each answer is the arm's own, for the plain case only, and it is
// reached two ways:
//
// - from the call site (leanMethodCall): which lane a call may take is decided
//   once, from its name and the arguments as written, and they are evaluated
//   without the argument list;
// - from methodCallEntry, by name, for every other caller of methodCall.
//
// A lane refuses whatever its arm would not answer the same way in one step:
// a tagged value (an enum, an allomorph, a native), an Array that is lazy,
// packed, typed, shaped or holding containers, an object hash, and any
// program that has added a method to a built-in type (Pristine.h). A refusal
// costs the tests made so far and the call goes on as it always did.
//
// RAKUPP_CORELANE_CHECK=FILE runs the general path too for every lane answer
// that changes nothing, and appends a line to FILE when the two differ.
#include <array>
#include "BuiltinsParts.h"
#include "CoreLanes.h"
#include "InterpreterParts.h"
#include "Pristine.h"
#include "ComplexOps.h"

namespace rakupp {

// An argument whose evaluation runs nothing of the program's and can be made
// again: a string literal, or a `$name` / `$!name` as it stands
static bool laneArgShape(const Expr* a) {
    switch (a->kind) {
        case NK::StrLit: case NK::IntLit: return true;
        case NK::InterpStr:
            for (auto& p : static_cast<const InterpStr*>(a)->parts)
                if (p->kind != NK::StrLit) return false;
            return true;
        case NK::VarExpr: {
            auto* v = static_cast<const VarExpr*>(a);
            const std::string& n = v->name;
            if (v->declare || v->nativeStrRead || n.size() < 2 || n[0] != '$') return false;
            const unsigned char c = (unsigned char)n[n[1] == '!' ? 2 : 1];   // (n[2] of "$!" is its terminator)
            return c == '_' || std::isalpha(c) || c >= 0x80;
        }
        default: return false;
    }
}

// The lane a lean call's site may take, from what is written there, noted on
// the node before the call is known to be lean (fatalCheckedMethodCall
// decides both at once): 1, its leanCall. 7 for the four that make an Array of
// an undefined invocant (`%h<k>.push: 1`): leanMethodCall hands such an
// invocant, and no other, to the arms evalMethodCallExpr has for them.
signed char Interpreter::leanWithLane(const MethodCall* mc) {
    const unsigned id = coreLaneOf(mc->method, mc->args.size());
    bool pure = id != 0;
    for (auto& a : mc->args) pure = pure && laneArgShape(a.get());
    if (pure) {
        mc->coreLane = (signed char)id;
        const Expr* iv = mc->inv.get();
        mc->laneInPlace = iv->kind == NK::VarExpr && static_cast<const VarExpr*>(iv)->padSlot >= 0 && !static_cast<const VarExpr*>(iv)->declare;
    }
    const std::string& m = mc->method;
    return opEq(m, "push") || opEq(m, "append") || opEq(m, "unshift") || opEq(m, "prepend") ? 7 : 1;
}

// TAB, LF, VT, FF, CR and the space: ASCII's White_Space
static inline bool asciiSpace(unsigned char c) { return c <= 32 && ((0x100003E00ull >> c) & 1); }
// White_Space at byte `p` of `s`, and that character's length either way
static inline bool spaceAt(std::string_view s, size_t p, size_t& adv) {
    const unsigned char c = (unsigned char)s[p];
    if (c < 0x80) { adv = 1; return asciiSpace(c); }
    adv = (size_t)((c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 1);
    return uniIsSpaceCp(cpAtByte(s, p));
}
// Unicode White_Space, as `.words` splits on — the ASCII-only set left NBSP,
// form feed and vertical tab in place
void trimBounds(std::string_view s, bool lead, bool trail, size_t& a, size_t& b) {
    a = 0; b = s.size();
    size_t l;
    if (lead) while (a < b && spaceAt(s, a, l)) a += l;
    if (trail)
        while (b > a) {   // step back to the start of the last character, test it
            size_t st = b - 1;
            while (st > a && ((unsigned char)s[st] & 0xC0) == 0x80) st--;
            if (!spaceAt(s, st, l) || st + l != b) break;
            b = st;
        }
}
// A direct scan, not `std::istringstream >>`. The stream form allocated a
// stream and a buffer per call and — the reason this is a fix, not just a
// speed-up — split on the C locale's idea of whitespace, which is ASCII only:
// `"a\c[NO-BREAK SPACE]b".words` was one word here and two in Rakudo. Raku
// splits on \s, which is Unicode's White_Space.
void strWords(std::string_view s, long long limit, ValueList& out) {
    size_t i = 0, adv;
    const size_t n = s.size();
    while (i < n) {
        while (i < n && spaceAt(s, i, adv)) i += adv;      // skip separators
        if (i >= n) break;
        const size_t start = i;
        while (i < n) {                                    // take the word
            const unsigned char c = (unsigned char)s[i];
            if ((unsigned char)(c - 0x21) < 0x5E) { i++; continue; }   // (a visible ASCII character: no space among them)
            if (c < 0x80) { if (asciiSpace(c)) break; i++; }
            else { if (spaceAt(s, i, adv)) break; i += adv; }
        }
        if (limit >= 0 && (long long)out.size() >= limit) break;
        out.push_back(Value::str(s.substr(start, i - start)));
    }
}
// A Str breaks on the whole logical-newline set — LF, CR, CRLF, FF, VT, NEL,
// LS, PS. Splitting on "\n" alone (with a trailing "\r" trimmed) left a lone
// CR, an old Mac line ending, inside the line: `"a\rb".lines` was one line
// where Rakudo has two. A FILE's `.lines` is deliberately NOT this set — its
// nl-in is ["\n", "\r\n"] — and goes through the handle path.
void strLines(const std::string& src, bool chomp, long long limit, ValueList& out) {
    for (size_t pos = 0; pos < src.size(); ) {
        if (limit >= 0 && (long long)out.size() >= limit) break;
        auto [at, len] = nextLogicalNewline(src, pos);
        if (at == std::string::npos) {                 // the last line, unterminated
            out.push_back(Value::str(std::string_view(src).substr(pos)));
            break;
        }
        out.push_back(Value::str(std::string_view(src).substr(pos, at - pos + (chomp ? 0 : len))));
        pos = at + len;
    }
}

// The kinds of invocant a lane is for (CoreLane's order), a bit for each:
// another kind is refused on this test alone, at the site and at the entry
static const std::array<uint32_t, 64> kLaneKinds = [] {
    auto bit = [](VT t) { return uint32_t(1) << (unsigned)t; };
    std::array<uint32_t, 64> k{};
    for (unsigned id = CL_None + 1; id <= CL_Pairs; id++)
        k[id] = id <= CL_Lines ? bit(VT::Str)
              : id <= CL_Numeric ? bit(VT::Str) | bit(VT::Num) | bit(VT::Int) | (id == CL_Int ? bit(VT::Rat) : 0)
              : id <= CL_Round ? bit(VT::Num) | bit(VT::Int)
              : id <= CL_Prepend ? bit(VT::Array) : bit(VT::Hash) | (id == CL_Keys ? bit(VT::Array) : 0);
    return k;
}();
static inline bool coreLaneKind(unsigned id, VT t) { return (kLaneKinds[id] >> (unsigned)t) & 1; }

// Each family of lanes is a function of its own: in one function the size of
// them all the compiler stopped inlining the loops (`.split` cost 9% more).
// Every one answers as the general arm does, or gives back `taken` as false
// where that arm does more than is done here.
static inline Value refusedLane(bool& taken) { taken = false; return Value(); }
static inline Value newSeq() { Value out = Value::array(); out.isList = true; out.s = "Seq"; return out; }
static inline bool machineInt(const Value& v) { return v.t == VT::Int && !v.big(); }
// rtElemsPlain, or a Seq whose values are all there: what a lane reads of a
// list is the same in both (whether the Seq may be read is the caller's to ask)
static inline bool laneListPlain(const Value& v) {
    return v.t == VT::Array && v.noWords() && v.arr() && !v.ext() && !(v.shape() && !v.shape()->empty()) &&
           (v.s.empty() || (v.isList && v.s == "Seq"));
}

// `.split(',')`: the pieces between the needle's occurrences, a Seq (an empty
// needle splits into characters: the arm's)
RAKUPP_NOINLINE static Value splitLane(std::string_view s, std::string_view n, bool& taken) {
    if (n.empty()) return refusedLane(taken);
    Value out = newSeq();
    size_t at = 0;
    for (size_t f; (f = graphemeFind(s, n, at)) != std::string::npos; at = f + n.size())
        out.arr()->push_back(Value::str(s.substr(at, f - at)));
    out.arr()->push_back(Value::str(s.substr(at)));
    return out;
}

// methodCallPart3's `.substr`, where the start and the count are machine Ints
// inside the string (out of it is a Failure, the arm's): by bytes where a byte
// is a character, by the table of characters the string keeps where it is not
RAKUPP_NOINLINE static Value substrLane(const Value& inv, const Value* a, size_t nargs, bool& taken) {
    if (!machineInt(a[0]) || !rtQueryPlain(a[0]) || (nargs == 2 && !(machineInt(a[1]) && rtQueryPlain(a[1]))))
        return refusedLane(taken);
    const bool bytes = cowByteIsGraphemeIndex(inv.s);
    const std::vector<uint32_t>* gt = bytes ? nullptr : cowGraphemeIndex(inv.s);
    if (!bytes && !gt) return refusedLane(taken);
    const long long n = bytes ? (long long)inv.s.size() : (long long)gt->size() - 1, start = a[0].i;
    if (start < 0 || start > n) return refusedLane(taken);
    long long len = nargs == 2 ? a[1].i : n - start;
    if (len < 0) return refusedLane(taken);
    if (len > n - start) len = n - start;
    if (!bytes) {
        const size_t from = (*gt)[(size_t)start];
        return Value::str(inv.s.str().substr(from, (*gt)[(size_t)(start + len)] - from));
    }
    if (len >= 256) {   // (CowStr::sub's own floor: a short slice copies)
        Value v; v.t = VT::Str;
        if (CowStr::sub(v.s, inv.s, (size_t)start, (size_t)len)) return v;
    }
    return Value::str(inv.s.str().substr((size_t)start, (size_t)len));
}

// methodCallPart3's `.trim` and its two halves, `.words` and `.lines`
RAKUPP_NOINLINE static Value strShapeLane(unsigned id, const Value& inv) {
    if (id == CL_Words || id == CL_Lines) {
        Value out = newSeq();
        if (id == CL_Words) strWords(inv.s.str(), -1, *out.arr());
        else strLines(inv.s.copyText(), true, -1, *out.arr());
        return out;
    }
    const std::string_view s = inv.s.str();
    size_t a, b;
    trimBounds(s, id != CL_TrimTrailing, id != CL_TrimLeading, a, b);
    return Value::str(s.substr(a, b - a));
}

// The coercions and the roundings of a Str, a Num, a machine Int
RAKUPP_NOINLINE static Value numberLane(unsigned id, const Value& inv, bool& taken) {
    switch (id) {
        // methodCallPart2's `.Num`: a Failure where the text is no number
        case CL_Num: {
            if (inv.t == VT::Num) return Value::number(inv.n);
            if (machineInt(inv)) return Value::number((double)inv.i);
            if (inv.t != VT::Str) return refusedLane(taken);
            Value nv = numifyStrFailure(inv.s.str());
            if (nv.t == VT::Hash && nv.hashKind == "Failure") return nv;
            return Value::number(inv.toNum());
        }
        // …its `.Int`: a finite Num's whole part, and an ASCII text's when it
        // reads as an Int (as a Rat or a Num it is truncated by the arm; a
        // numeral of another script is refused there)
        case CL_Int: {
            if (machineInt(inv)) return Value::integer(inv.i);
            if (inv.t == VT::Num) return std::isfinite(inv.n) ? numToIntExact(std::trunc(inv.n)) : refusedLane(taken);
            // (a Rat of denominator zero is a Failure, and one whose parts
            // outgrew a machine word is the arm's to truncate)
            if (inv.t == VT::Rat)
                return inv.ratD() && !inv.ratD()->isZero() && inv.ratD()->fitsLL() && inv.ratN()->fitsLL() ? Value::integer(inv.toInt())
                                                                                                         : refusedLane(taken);
            if (inv.t != VT::Str || !nfcAsciiPart(inv.s.str())) return refusedLane(taken);
            Value nv = numifyStrFailure(inv.s.str());
            if (nv.t == VT::Int || (nv.t == VT::Hash && nv.hashKind == "Failure")) return nv;
            return refusedLane(taken);
        }
        // …and its `.Numeric`: a number is itself, a text what `+$str` makes of it
        case CL_Numeric:
            if (inv.t == VT::Str) return numifyStrFailure(inv.s.str());
            if (inv.t == VT::Num || machineInt(inv)) return inv;
            return refusedLane(taken);
        // methodCallPart3's `.sqrt` (of a negative it is a Complex from 6.e on)
        // and its rounding of a finite Num: a half goes toward +Inf
        case CL_Sqrt: {
            if (inv.t != VT::Num && !machineInt(inv)) return refusedLane(taken);
            const double x = inv.t == VT::Num ? inv.n : (double)inv.i;
            return x < 0 ? refusedLane(taken) : Value::number(std::sqrt(x));
        }
        default:   // CL_Floor, CL_Ceiling, CL_Round
            if (machineInt(inv)) return Value::integer(inv.i);
            if (inv.t != VT::Num || !std::isfinite(inv.n)) return refusedLane(taken);
            return numToIntExact(id == CL_Floor ? std::floor(inv.n) : id == CL_Ceiling ? std::ceil(inv.n) : std::floor(inv.n + 0.5));
    }
}

// The fold behind `.sum`, `.min`, `.max` and the reductions `[+]`, `[*]`,
// `[min]`, `[max]` of elements that are all machine Ints, or all Nums. It walks
// the live elements, which no user code can run between. `at(k)` is the k-th.
//
// Ints: a sum or a product leaving int64 goes on through applyArith, where
// BigInts live. Nums: `.sum` starts from the Int 0, so two -0e0 sum to 0e0; a
// reduction, and a native array's `.sum`, start from the first element and
// answer -0e0. `cmp` puts a NaN after every number and calls the two zeros the
// same; a native array's `.min` and `.max` compare with `<` and `>`, so a NaN
// there wins only by coming first. The first of several equal elements is the answer.
template <class At>
static Value foldInts(size_t n, char how, At at) {
    if (how == '<' || how == '>') {
        long long best = at(0);
        for (size_t k = 1; k < n; k++) if (const long long x = at(k); how == '<' ? x < best : x > best) best = x;
        return Value::integer(best);
    }
    const bool mul = how == '*';
    long long acc = at(0);
    for (size_t k = 1; k < n; k++) {
        long long next;
        if (!(mul ? mul_ovf(acc, at(k), &next) : add_ovf(acc, at(k), &next))) { acc = next; continue; }   // (IntOps.h: MSVC has no builtin)
        Value big = Value::integer(acc);
        for (; k < n; k++) big = applyArith(mul ? "*" : "+", big, Value::integer(at(k)));
        return big;
    }
    return Value::integer(acc);
}
template <class At>
static Value foldNums(size_t n, char how, bool native, At at) {
    double acc = how == 's' && !native ? 0.0 + at(0) : at(0);
    if (how == '*') for (size_t k = 1; k < n; k++) acc *= at(k);
    else if (how == '<') { for (size_t k = 1; k < n; k++) if (const double x = at(k); x < acc || (!native && acc != acc && x == x)) acc = x; }
    else if (how == '>') { for (size_t k = 1; k < n; k++) if (const double x = at(k); x > acc || (!native && x != x && acc == acc)) acc = x; }
    else for (size_t k = 1; k < n; k++) acc += at(k);
    return Value::number(acc);
}
// …and of Complexes, which have a sum and a product
static std::optional<Value> foldComplexes(const ValueList& a, char how) {
    if (how == '<' || how == '>') return std::nullopt;
    for (const Value& v : a) {
        if (v.t != VT::Complex || !v.x_ || !v.hashKind.empty() || !v.enumName().empty() || !v.enumType().empty()) return std::nullopt;
        const ValueExt& x = *v.x_;
        if (x.big || x.pairKey || x.cont || x.seqTok || x.holdsCells) return std::nullopt;
    }
    Cx acc{a[0].n, a[0].im()};
    if (how == 's') acc = cxAddR(acc, 0.0);
    for (size_t k = 1; k < a.size(); k++) {
        const Cx z{a[k].n, a[k].im()};
        acc = how == '*' ? cxMul(acc, z) : cxAdd(acc, z);
    }
    return Value::complex(acc.re, acc.im);
}
std::optional<Value> numericFold(const Value& list, char how, bool reduction) {
    if (list.t != VT::Array) return std::nullopt;
    const bool native = !reduction && (list.ofType() == "num" || list.ofType() == "num64" || list.ofType() == "num32");
    if (list.pk_ == PK::Packed && list.packedLive()) {   // PACKED-ARRAY-PLAN: folded as words, never unpacked for it
        if (touched(Touch::Race)) return std::nullopt;
        const PackedArr* pa = list.packed();
        const int64_t* w = pa->w.data();
        const size_t n = pa->w.size();
        if (n == 0) return std::nullopt;
        if (!pa->isNum) return foldInts(n, how, [w](size_t k) { return (long long)w[k]; });
        return foldNums(n, how, native, [w](size_t k) { double d; std::memcpy(&d, w + k, 8); return d; });
    }
    if (!list.noWords() || !list.arr() || list.arr()->empty() || list.holdsContainers()) return std::nullopt;
    const ValueList& a = *list.arr();
    const VT t = a[0].t;
    if (t != VT::Int && t != VT::Num && t != VT::Complex) return std::nullopt;
    raceLen(&a, RaceAcc::Read);
    if (t == VT::Complex) return foldComplexes(a, how);
    for (const Value& v : a)
        if (v.t != t || v.x_ || (t == VT::Int && v.big()) || !v.hashKind.empty() || !v.enumName().empty() || !v.enumType().empty()) return std::nullopt;
    if (t == VT::Int) return foldInts(a.size(), how, [&a](size_t k) { return (long long)a[k].i; });
    return foldNums(a.size(), how, native, [&a](size_t k) { return (double)a[k].n; });
}

// `[+]`, `[*]`, `[min]` and `[max]` of ONE list, as that fold; false leaves it
// to applyReduce, as an operator the program declared does
bool Interpreter::numericReduce(const std::string& op, const Value& v, Value& out) {
    const char how = op == "+" ? '+' : op == "*" ? '*' : op == "min" ? '<' : op == "max" ? '>' : 0;
    if (!how || v.t != VT::Array || v.itemized || !v.enumName().empty() || isMultiDimShaped(v) || (v.ext() && !lazyReadOut(v))) return false;
    if (boundInfixPossible(op) && tctx().cur && tctx().cur->find("&infix:<" + op + ">")) return false;
    std::optional<Value> r = numericFold(v, how, true);
    if (r) out = std::move(*r);
    return r.has_value();
}

RAKUPP_NOINLINE static Value foldLane(unsigned id, const Value& inv, bool& taken) {
    if (!(inv.pk_ == PK::Packed && inv.packedLive()) && !laneListPlain(inv)) return refusedLane(taken);
    if (auto r = numericFold(inv, id == CL_Sum ? 's' : id == CL_Min ? '<' : '>')) return std::move(*r);
    return refusedLane(taken);
}

// `.join` and `.join($sep)` of a plain list of strings (or ObjAts,
// `@a».WHICH`) and machine Ints: methodCallTail's loop without its snapshot of
// the list
RAKUPP_NOINLINE static Value joinLane(const Value& inv, const Value* sepv, bool& taken) {
    if (!inv.arr() || !(inv.s.empty() || (inv.isList && inv.s == "Seq")) || inv.ext() || !inv.noWords() || inv.elemDefault() || inv.holdsContainers() ||
        (sepv && (sepv->t != VT::Str || !rtQueryPlain(*sepv))))
        return refusedLane(taken);
    const ValueList& src = *inv.arr();
    raceLen(&src, RaceAcc::Read);
    for (auto& e : src)
        if (!(machineInt(e) ? rtQueryPlain(e)
                            : e.t == VT::Str && e.enumName().empty() &&
                                  (e.hashKind.empty() || e.hashKind == "ObjAt" || e.hashKind == "ValueObjAt")))
            return refusedLane(taken);
    const std::string_view sep = sepv ? sepv->s.str() : std::string_view();
    const int sepNfc = sepv && cowIsNfc(sepv->s) ? 1 : 0;
    std::string out;
    bool first = true;
    for (auto& e : src) {
        if (!first && !sep.empty()) nfcAppendPart(out, sep, sepNfc);
        first = false;
        if (e.t == VT::Int) out += std::to_string(e.i);
        else nfcAppendPart(out, e.s.str(), e);
    }
    return Value::str(std::move(out));
}

// methodCallTail's `.keys`, `.kv` and `.pairs` of a Hash: a Seq of its keys, of
// each with its value, of the Pair each entry hands out
RAKUPP_NOINLINE static Value hashLane(unsigned id, const Value& inv, bool& taken) {
    if (!inv.hash() || inv.ext()) return refusedLane(taken);
    raceKeys(inv.hash(), RaceAcc::Read);
    Value out = newSeq();
    ValueList& to = *out.arr();
    to.reserve(inv.hash()->size() * (id == CL_Kv ? 2 : 1));
    // (asked once: in a hash keyed by Str a key is its text, hashEntryKey's last answer)
    const bool strKeys = !inv.hash()->hasObjKeys() && objHashKeyType(inv).empty();
    for (auto& kv : *inv.hash()) {
        Value key = strKeys && !kv.second.elemKey() ? Value::str(kv.first) : hashEntryKey(inv, kv.first, kv.second);
        if (id == CL_Pairs) {
            Value p = hashEntryPair(inv, kv.first, kv.second);
            // (a Str key of an object hash needs recovering too: the arm's)
            if (key.t != VT::Str) p.setPairKey(std::move(key)); else p.s = key.s;
            to.push_back(std::move(p));
            continue;
        }
        to.push_back(std::move(key));
        if (id == CL_Kv) to.push_back(kv.second);
    }
    return out;
}

// The answer of lane `id` for this invocant and arguments. The invocant is of
// the lane's kind (coreLaneKind): both callers have asked.
Value Interpreter::coreLane(unsigned id, const Value& inv, const Value* a0, size_t nargs, bool& taken) {
    if (!rtQueryPlain(inv) || !pristineBut(Touch::PlainValue | Touch::Reports)) return Value();
    taken = true;   // (each refusal below takes it back)
    switch (id) {
        // methodCallPart3's string arms, both sides read where they are
        case CL_Contains: case CL_StartsWith: case CL_EndsWith: case CL_Index: case CL_Split: {
            if (a0->t != VT::Str || !rtQueryPlain(*a0)) return refusedLane(taken);
            const std::string_view s = inv.s.str(), n = a0->s.str();
            if (id == CL_Contains) return Value::boolean(graphemeFind(s, n, 0) != std::string::npos);
            // (the prefix or suffix is whole characters: "a\r\nb" does not start with "a\r")
            if (id == CL_StartsWith)
                return Value::boolean(s.size() >= n.size() && s.compare(0, n.size(), n) == 0 && atGraphemeBoundary(s, n.size()));
            if (id == CL_EndsWith)
                return Value::boolean(s.size() >= n.size() && s.compare(s.size() - n.size(), n.size(), n) == 0 &&
                                      atGraphemeBoundary(s, s.size() - n.size()));
            if (id == CL_Split) return splitLane(s, n, taken);
            // (a byte is a character in both: the position is the byte's)
            if (!cowByteIsGraphemeIndex(inv.s) || !cowByteIsGraphemeIndex(a0->s)) return refusedLane(taken);
            const size_t at = s.find(n);
            return at == std::string::npos ? Value::nil() : Value::integer((long long)at);
        }
        case CL_Substr: return substrLane(inv, a0, nargs, taken);
        case CL_Trim: case CL_TrimLeading: case CL_TrimTrailing: case CL_Words: case CL_Lines: return strShapeLane(id, inv);
        // (a machine Int's are its digits and a sign: one grapheme each)
        case CL_Chars:
            if (inv.t == VT::Str) return Value::integer(cowGraphemeCount(inv.s));
            if (machineInt(inv)) return Value::integer((long long)std::to_string(inv.i).size());
            return refusedLane(taken);
        case CL_Num: case CL_Int: case CL_Numeric: case CL_Sqrt: case CL_Floor: case CL_Ceiling: case CL_Round:
            return numberLane(id, inv, taken);
        // An Array's or a List's count, and a Seq's whose values are all
        // there; a packed native array's from its words (arr() would unpack it)
        case CL_Elems: case CL_End: {
            long long n;
            if (inv.pk_ == PK::Packed && inv.packedLive() && !touched(Touch::Race)) n = (long long)inv.packed()->w.size();
            else {
                if (!laneListPlain(inv)) return refusedLane(taken);
                const ValueList* a = inv.arr();
                raceLen(a, RaceAcc::Read);
                n = (long long)a->size();
            }
            return Value::integer(id == CL_Elems ? n : n - 1);
        }
        case CL_Sum: case CL_Min: case CL_Max: return foldLane(id, inv, taken);
        case CL_Join: return joinLane(inv, nargs ? a0 : nullptr, taken);
        // methodCallTail's `.pop` and `.shift` of an Array that has an element
        // to give (an empty one answers a Failure, a hole the default)
        case CL_Shift: case CL_Pop: {
            if (!rtPushPlainTarget(inv) || inv.elemDefault()) return refusedLane(taken);
            ValueList* const ap = inv.arr();   // (once: an array that was packed is asked each time)
            ValueList& a = *ap;
            if (a.empty() || (id == CL_Pop ? a.back() : a.front()).isHole()) return refusedLane(taken);
            Interpreter::ParStripe mutStripe(*this, ap); raceLen(ap, RaceAcc::Write);
            Value out = std::move(id == CL_Pop ? a.back() : a.front());
            if (id == CL_Pop) a.pop_back(); else a.erase(a.begin());
            if (out.t == VT::Array) out.itemized = true;
            return out;
        }
        // methodCallTail's `.head`, `.tail` and `.first` with no argument: the
        // element where it is (readWhereItIs), an Array's as the item it is
        case CL_Head: case CL_Tail: case CL_First: {
            if (!laneListPlain(inv) || !inv.ofType().empty() || inv.elemDefault() || inv.holdsContainers() || inv.elemView())
                return refusedLane(taken);
            const ValueList* a = inv.arr();
            raceLen(a, RaceAcc::Read);
            if (a->empty()) return Value::nil();
            Value out = id == CL_Tail ? a->back() : a->front();
            if (out.isHole()) return refusedLane(taken);
            if (!inv.isList) itemizeScalar(out);
            return out;
        }
        // `.push` of one value that is an element as it is (methodCall's own
        // arm), and `.append`, `.unshift` and `.prepend` of one that no rule
        // of theirs spreads: a number or a string
        case CL_Push: case CL_Append: case CL_Unshift: case CL_Prepend: {
            const Value& v = *a0;
            if (!rtPushPlainTarget(inv) ||
                !(id == CL_Push ? rtPushPlainArg(v)
                                : (v.t == VT::Int || v.t == VT::Num || v.t == VT::Str || v.t == VT::Rat) && rtQueryPlain(v)))
                return refusedLane(taken);
            ValueList* const ap = inv.arr();
            Interpreter::ParStripe mutStripe(*this, ap); raceLen(ap, RaceAcc::Write);
            if (id == CL_Push) rtPushPlain(*ap, v);
            else if (id == CL_Append) ap->push_back(v);
            else ap->insert(ap->begin(), v);
            return inv;
        }
        // methodCallTail's `.keys` of an Array or a List: its positions
        case CL_Keys:
            if (inv.t == VT::Array) {
                if (!rtElemsPlain(inv)) return refusedLane(taken);
                raceLen(inv.arr(), RaceAcc::Read);
                const size_t n = inv.arr()->size();
                Value out = newSeq();
                ValueList& to = *out.arr();
                to.reserve(n);
                for (size_t k = 0; k < n; k++) to.push_back(Value::integer((long long)k));
                return out;
            }
            [[fallthrough]];
        default: return hashLane(id, inv, taken);   // CL_Keys, CL_Kv, CL_Pairs
    }
}

// ---------------------------------------------------------------------------
// The check: the general path's answer beside the lane's
// ---------------------------------------------------------------------------
static const char* const g_laneCheckFile = [] { const char* e = std::getenv("RAKUPP_CORELANE_CHECK"); return e && *e ? e : nullptr; }();
static thread_local bool g_laneOff = false;   // the general path is being asked: no lane answers

static std::string laneShown(Interpreter& I, const Value& v) {
    if (v.t == VT::Hash && v.hashKind == "Failure") {
        auto it = v.hash()->find("message");
        return "Failure: " + (it == v.hash()->end() ? std::string() : it->second.toStr());
    }
    return v.typeName() + (v.t == VT::Array ? "/" + v.s.copyText() + (v.isList ? "L" : "A") : "") + " " +
           I.methodCall(v, "raku", ValueList{}).toStr();
}

static void laneCheck(Interpreter& I, const Value& inv, const std::string& m, const ValueList& args, const Value& got) {
    std::string lane, general;
    g_laneOff = true;
    try { general = laneShown(I, I.methodCall(inv, m, ValueList(args))); }
    catch (RakuError& e) { general = "threw: " + e.message; }
    catch (...) { g_laneOff = false; throw; }
    try { lane = laneShown(I, got); } catch (RakuError& e) { lane = "threw: " + e.message; }
    g_laneOff = false;
    if (lane == general) return;
    if (FILE* f = std::fopen(g_laneCheckFile, "a")) {
        std::fprintf(f, ".%s on %s: lane %s, general %s\n", m.c_str(), inv.typeName().c_str(), lane.c_str(), general.c_str());
        std::fclose(f);
    }
}

// From methodCallEntry: any caller's call of one of the names
Value Interpreter::coreLaneNamed(unsigned id, const Value& inv, const std::string& m, const ValueList& args, bool& taken) {
    if (!coreLaneKind(id, inv.t) || g_laneOff) return Value();
    if (RAKUPP_UNLIKELY(g_laneCheckFile != nullptr) && id >= CL_Push && id <= CL_Prepend) return Value();   // (the general path's own, where it can be compared)
    Value out = coreLane(id, inv, args.empty() ? nullptr : &args[0], args.size(), taken);
    if (RAKUPP_UNLIKELY(g_laneCheckFile != nullptr) && taken && id != CL_Shift && id != CL_Pop) laneCheck(*this, inv, m, args, out);
    return out;
}

// A variable a lane may read where it stands: the pad slot the general read
// (eval's VarExpr arm) copies, when that copy would be the slot's value and
// nothing more: a plain read, of a slot that holds neither a Proxy nor a List
// of containers. Null for anything else, and the general read is taken.
static inline const Value* laneSlot(Expr* e, Env* cur) {
    if (e->kind != NK::VarExpr) return nullptr;
    auto* ve = static_cast<VarExpr*>(e);
    if (ve->plainRead <= 0 || ve->declare) return nullptr;   // (plainRead: the first general read decides it)
    const Value* p = Interpreter::padPtrIn(ve, cur);
    if (!p || (p->t == VT::Hash ? !p->hashKind.empty() : p->t == VT::Array && p->isList && p->holdsContainers())) return nullptr;
    return p;
}

// A Seq is read once (SeqToken): what a lane's method does to an unread one,
// as seqMethodUse says it by name. 0: not a method whose lane a Seq takes.
// A lane runs no code of the program's, so the Seq is marked once the lane
// has answered; one that is consumed already is evalMethodCallExpr's to
// refuse, and so is a lane's own refusal, with the Seq as it was.
static inline unsigned char seqLaneMark(unsigned id) {
    switch (id) {
        case CL_Elems: case CL_End: return kSeqCached;
        case CL_Sum: case CL_Min: case CL_Max: case CL_Join: case CL_Head: case CL_Tail: case CL_First: return kSeqConsumed;
        default: return 0;
    }
}
static inline bool seqLaneOpen(unsigned id, SeqToken* tok, unsigned char& mark) {
    return (mark = seqLaneMark(id)) != 0 && tok->state.load(std::memory_order_relaxed) != kSeqConsumed;
}
static inline void seqLaneDone(SeqToken* tok, unsigned char mark) {
    unsigned char u = kSeqUnread;
    tok->state.compare_exchange_strong(u, mark);
}

// The call from its site with the invocant, and an argument that is a
// variable, read where they stand: the general read copies the value out of
// its slot (230 instructions: a lock stripe, a count taken and given back)
// for a lane that only looks at it. 1: answered, in `out`. 0: not asked.
// -1: asked, and refused. Nothing the program could notice has run in either
// of the last two: an argument is a literal or a slot (laneArgShape), so no
// code of the program's can change the invocant between its read and its
// use. Not while another thread runs or --race watches: the general read's
// stripe and report are what those need.
int Interpreter::coreLaneSite(MethodCall* mc, Value& out) {
    ExecContext& tc = tctx();
    if (tc.bindRawTails || (parallelMode_ && liveWorkers_.load(std::memory_order_acquire) > 0) || RAKUPP_RACE_ON() ||
        RAKUPP_UNLIKELY(g_laneCheckFile != nullptr))
        return 0;
    Env* const cur = tc.cur.get();
    const Value* const inv = laneSlot(mc->inv.get(), cur);
    if (!inv) return 0;
    const unsigned id = (unsigned)mc->coreLane;
    if (!coreLaneKind(id, inv->t)) {
        // (`$p.sum` of a class with a `sum` of its own: the name's lane is
        // never this call's, so it stops paying for the question)
        if (inv->t == VT::Object) mc->laneInPlace = 0;
        return -1;
    }
    SeqToken* tok = nullptr;
    unsigned char mark = 0;
    if (inv->t == VT::Array) {   // (coreLaneCall's two)
        if (id >= CL_Shift && id <= CL_First && tc.keepListOf == mc) return -1;
        if (inv->isList && (tok = inv->seqTok()) && !seqLaneOpen(id, tok, mark)) return -1;
    }
    // (`.push` and its kin keep the argument, and hand the invocant back: a
    // copy of either is what the general read gives, a parameter's read-only
    // mark not on it)
    const bool keeps = id >= CL_Push && id <= CL_Prepend;
    const size_t n = mc->args.size();
    bool taken = false;
    if (!n) out = coreLane(id, *inv, nullptr, 0, taken);
    else if (n == 1 && !keeps) {   // the one argument where it is too: a variable's slot, a string literal's own value
        Expr* const ae = mc->args[0].get();
        const Value* a = nullptr;
        if (ae->kind == NK::VarExpr) { if (!(a = laneSlot(ae, cur))) return 0; }
        else if (ae->kind == NK::StrLit && static_cast<StrLit*>(ae)->evalState.load(std::memory_order_acquire) == 2)
            a = std::launder(reinterpret_cast<const Value*>(static_cast<StrLit*>(ae)->evalStore));   // (strLitValue's)
        if (a) out = coreLane(id, *inv, a, 1, taken);
        else { const Value lit = eval(ae); out = coreLane(id, *inv, &lit, 1, taken); }
    }
    else {
        Value held[2];
        for (size_t k = 0; k < n; k++) {
            Expr* const ae = mc->args[k].get();
            if (ae->kind != NK::VarExpr) { held[k] = eval(ae); continue; }   // (a literal)
            const Value* q = laneSlot(ae, cur);
            if (!q) return 0;
            held[k] = *q;
            held[k].readonly = held[k].immutableBind = false;
        }
        out = coreLane(id, *inv, held, n, taken);
    }
    if (!taken) return -1;
    if (tok) { seqLaneDone(tok, mark); if (id >= CL_Head) seqMint(out, *inv); }
    if (keeps || id == CL_Numeric) out.readonly = out.immutableBind = false;
    if (n ? id == CL_Split : id == CL_Keys || id == CL_Kv || id == CL_Pairs || id == CL_Words || id == CL_Lines) seqMint(out, *inv);
    return 1;
}

// From the call site: the arguments evaluated here, as evalArgs evaluates a
// literal or a plain variable. A refusal leaves the call to evaluate them again.
Value Interpreter::coreLaneCall(MethodCall* mc, const Value& inv, bool& taken) {
    const unsigned id = (unsigned)mc->coreLane;
    if (!coreLaneKind(id, inv.t) || RAKUPP_UNLIKELY(g_laneCheckFile != nullptr)) return Value();   // (checked where every call passes: the entry)
    // (a `my ($a, $b) = @list.pop` keeps the items' containers: keepEndsContainers;
    // a Seq is read once, and its lane marks it where no argument's code runs
    // between: seqLaneMark)
    const size_t n = mc->args.size();
    SeqToken* tok = nullptr;
    unsigned char mark = 0;
    if (inv.t == VT::Array) {
        if (id >= CL_Shift && id <= CL_First && tctx().keepListOf == mc) return Value();
        if (inv.isList && (tok = inv.seqTok()) &&
            (!seqLaneOpen(id, tok, mark) || (n && (n > 1 || mc->args[0]->kind != NK::StrLit))))
            return Value();
    }
    if (!n) {
        Value out = coreLane(id, inv, nullptr, 0, taken);
        if (tok) { if (taken) { seqLaneDone(tok, mark); if (id >= CL_Head) seqMint(out, inv); } return out; }
        if (id == CL_Keys || id == CL_Kv || id == CL_Pairs || id == CL_Words || id == CL_Lines) seqMint(out, inv);
        return out;
    }
    if (n == 2) {
        const Value a[2] = {eval(mc->args[0].get()), eval(mc->args[1].get())};
        return coreLane(id, inv, a, 2, taken);   // (`.substr`)
    }
    const Value a = eval(mc->args[0].get());
    Value out = coreLane(id, inv, &a, 1, taken);
    if (tok && taken) seqLaneDone(tok, mark);
    if (id == CL_Split) seqMint(out, inv);
    return out;
}

}  // namespace rakupp
