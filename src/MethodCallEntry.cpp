// MethodCallEntry.cpp — what a plain value answers before the method chain
//
// methodCall's first arms (Builtins.cpp) hand a call here before the chain,
// whose arms for the commonest questions about a plain core value sit
// thousands of lines down it, and the two type questions that `~~` and `.isa`
// ask of one, kept per symbol generation. Each answer is the one the chain's
// own arm gives; anything tagged, user-declared or extended goes the long way.
#include "ComplexOps.h"
#include "NumTheory.h"
#include "BuiltinsParts.h"
#include "CoreLanes.h"
#include <unordered_set>
#include <array>
#include <atomic>
#include <string_view>

namespace rakupp {

extern std::atomic<uint64_t> g_symbolGen;   // Interpreter.cpp: moves on every structural symbol change
extern Interpreter* g_cbInterp;             // the interpreter free functions reach (InterpreterParts.h)

// `$x ~~ Int`, `when Pair`, `where Str` — a CORE type object against a plain
// built-in value. applyArithGeneral answers it at the bottom of two thousand
// lines of operator tests, so each `when` of a type-dispatching `given` cost a
// few hundred nanoseconds: a third of Mathematica::Serializer's encoder (#217).
// For the values below the answer depends on the value's kind and the type's
// name alone, so it is asked once per kind, type and symbol generation (every
// class, role, subset or augment declared moves it) and kept.
//
// The kinds: untagged (no allomorph, Instant, Buf, IO, Failure, Map …), no enum,
// no native width, and for a Hash or a list no cold block (element or key type,
// laziness, shape) — doubled for an itemized one. An Int is two kinds, by its
// sign, which is all UInt asks. 0: none of them.
static unsigned typeMatchShape(const Value& v) {
    if (!v.hashKind.empty() || !v.enumName().empty() || !v.enumType().empty() || v.natBits() || v.natFloat) return 0;
    unsigned k;
    switch (v.t) {
        case VT::Str:   k = 1; break;
        case VT::Int:   k = (v.big() ? v.big()->sign < 0 : v.i < 0) ? 10 : 2; break;
        case VT::Num:   k = 3; break;
        case VT::Rat:   k = v.fatRat() ? 5 : 4; break;
        case VT::Pair:  k = 6; break;
        case VT::Hash:  if (v.x_.get() || v.objKeyed) return 0; k = 7; break;
        case VT::Array: if (v.x_.get() || !v.s.empty()) return 0; k = v.isList ? 9 : 8; break;
        default: return 0;
    }
    return k * 2 + v.itemized;   // (below typeMatchMemo_'s 22)
}
// The core types it keeps answers for — never one a user subset or class has
// taken the name of (its `where` or ACCEPTS asks the value), and nothing
// parameterized or coercing (the caller refuses a type object with a cold
// block or a smiley).
static constexpr std::string_view kTypeMatchNames[] = {
    "Pair", "Str", "Int", "Rat", "FatRat", "Num", "Complex", "Numeric", "Real", "Rational", "Cool",
    "Bool", "Seq", "Positional", "Associative", "Map", "Hash", "Array", "List", "Iterable", "Stringy",
    "Blob", "Buf", "DateTime", "Date", "Dateish", "Callable", "Code", "Block", "Routine", "Sub",
    "Method", "Range", "Whatever", "WhateverCode", "HyperWhatever", "Junction", "Any", "Mu", "Nil",
    "Failure", "Exception", "Match", "Regex", "Set", "Bag", "Mix", "QuantHash", "Setty", "Baggy",
    "Mixy", "Capture", "Version", "Instant", "Duration", "Slip", "Enumeration", "IO::Path", "Uni",
    "UInt", "CArray"};
static_assert(std::size(kTypeMatchNames) < 64, "typeMatchMemo_ has a row per name, and row 0 is none");
static unsigned typeMatchHash(const char* p, size_t n) {
    return (unsigned(n) * 31u + (unsigned char)p[0] * 7u + (unsigned char)p[n / 2] * 3u +
            (unsigned char)p[n - 1]) & 255u;
}
static unsigned typeMatchCode(std::string_view n) {
    static const std::array<uint8_t, 256> table = [] {
        std::array<uint8_t, 256> t{};
        for (unsigned i = 0; i < std::size(kTypeMatchNames); i++) {
            unsigned h = typeMatchHash(kTypeMatchNames[i].data(), kTypeMatchNames[i].size());
            while (t[h]) h = (h + 1) & 255u;
            t[h] = uint8_t(i + 1);
        }
        return t;
    }();
    if (n.empty() || n.size() > 13) return 0;
    for (unsigned h = typeMatchHash(n.data(), n.size()); table[h]; h = (h + 1) & 255u)
        if (kTypeMatchNames[table[h] - 1] == n) return table[h];
    return 0;
}
// One memo slot: gen << 2 | 1 False, 2 True, 3 a name the program declared
// (not kept). `fill` asks the general path, whose Bool is kept.
template <class Fill>
static bool typeMemoRead(Interpreter& I, std::atomic<uint64_t>& slot, const Value& type, Value& out, Fill fill) {
    const uint64_t gen = g_symbolGen.load(std::memory_order_relaxed) + 1;
    const uint64_t seen = slot.load(std::memory_order_relaxed);
    if ((seen >> 2) == gen) {
        if ((seen & 3) == 3) return false;
        out = Value::boolean((seen & 3) == 2);
        return true;
    }
    if (I.coreNameTaken(type.s)) {
        slot.store(gen << 2 | 3, std::memory_order_relaxed);
        return false;
    }
    out = fill();
    if (out.t == VT::Bool) slot.store(gen << 2 | (out.b ? 2 : 1), std::memory_order_relaxed);
    return true;
}
// …and the type object itself: a plain core one, no smiley, parameter or coercion
static bool typeMemoType(const Value& r) {
    return r.t == VT::Type && !r.i && !r.x_.get() && r.hashKind.empty() && r.enumType().empty();
}
bool Interpreter::typeMatchMemo(const std::string& op, const Value& l, const Value& r, Value& out) {
    if (r.t != VT::Type || op.size() != 2 || op[0] != '~' || op[1] != '~') return false;
    if (l.t == VT::Object) return classMatchMemo(op, l, r, out);   // (ClassLanes.cpp)
    const unsigned k = typeMatchShape(l);
    // (a user metaobject, a one-shot value match pending and a user `infix:<~~>`
    // all change who answers; the memo stays out of their way)
    if (!k || valueSmartmatch_ || !pristineBut(Touch::Reports) || boundInfixPossible(op))
        return false;   // (Reports: a type test reads no container)
    // `Int:D` and `Int:U` ask what `Int` asks, and the kinds above are all of
    // defined values. None of them is a CArray, so none is a `CArray[num64]`.
    const bool bare = typeMemoType(r);
    if (!bare && !(r.hashKind.empty() && r.enumType().empty() && (r.i == 1 || r.i == 2 || !r.i) &&
                   (!r.x_.get() || (r.s == "CArray" && !r.ofType().empty()))))
        return false;
    const unsigned t = typeMatchCode(r.s);
    if (!t || !typeMemoRead(*this, typeMatchMemo_[t][k], r, out, [&] {
            return applyArith(op, l, bare ? r : Value::typeObj(r.s));   // (applyBinOp's own arms are for other shapes)
        })) return false;
    if (bare || !out.truthy()) return true;
    if (r.x_.get()) return false;
    if (r.i == 2) out = Value::boolean(false);
    return true;
}
// `$x.isa(Whatever)` — Mathematica::Serializer asks three of these of every
// value it encodes, and each walked the whole method dispatch to Part3's arm.
// The arm answers from the value's type name, so a plain value's kind decides
// it as it decides `~~`. Not a list (methodCall has container arms for those),
// and not while a built-in type has a method added or wrapped, a user
// metaobject is about, or --race watches the reads.
bool Interpreter::isaMemo(const Value& inv, const std::string& m, const ValueList& args,
                          const std::vector<ExprPtr>* rwArgs, Value& out) {
    if (!opEq(m, "isa") || args.size() != 1 || inv.t == VT::Array) return false;
    const unsigned k = typeMatchShape(inv);
    if (!k || !typeMemoType(args[0]) || !pristine()) return false;
    const unsigned t = typeMatchCode(args[0].s);
    return t && typeMemoRead(*this, isaMemo_[t][k], args[0], out, [&] {
        Value r = methodCallInner(inv, m, ValueList(args), rwArgs, false);
        if (RAKUPP_UNLIKELY(isNoMethod(r))) throwNoMethod(std::move(r));
        if (RAKUPP_UNLIKELY(r.t == VT::Pair && r.hashKind == kThrowTag)) throwMarked(std::move(r));
        return r;
    });
}

std::optional<Value> Interpreter::methodCallEntry(const Value& inv, const std::string& m, ValueList& args,
                                                  const std::vector<ExprPtr>* rwArgs) {
    if (Value r; m.size() == 3 && isaMemo(inv, m, args, rwArgs, r)) return r;
    // `Buf.new(…)` of machine Ints and `.allocate(n[, fill])`: Part1c's arm
    // (bufNewOrAllocate) without the walk to it, and without the re-entry into
    // methodCall every `.new` makes to catch a BUILD's Failure — 310 ns a buffer
    // against Rakudo's 56 (#217). A user class, package or alias of the name, a
    // sized or parameterized buffer, a method added to a built-in type and a
    // user metaobject all take the long way.
    if (inv.t == VT::Type && m.size() >= 3 && (opEq(m, "new") || opEq(m, "allocate")) &&
        (inv.s == "Buf" || inv.s == "Blob") && typeMemoType(inv) && pristine() && !coreNameTaken(inv.s)) {
        const bool allocate = m[0] == 'a';
        bool words = !allocate || args.size() == 1 || args.size() == 2;
        for (auto& a : args) if (a.t != VT::Int || a.big()) { words = false; break; }
        if (words && (!allocate || args[0].i >= 0)) return bufNewOrAllocate(inv, allocate, args);
    }
    // `Complex.new(RE, IM)` of two plain numbers, and `.re .im .abs .conj` of a
    // plain Complex: the general chain's own answers, 200 to 400 ns earlier
    if (m.size() >= 2 && m.size() <= 4) {
        if (inv.t == VT::Type && args.size() == 2 && opEq(m, "new") && inv.s == "Complex" && typeMemoType(inv) && pristine() &&
            !coreNameTaken(inv.s)) {
            auto part = [](const Value& v, double& d) {
                if (!v.hashKind.empty() || (v.t != VT::Num && v.t != VT::Rat && !(v.t == VT::Int && !v.big()))) return false;
                d = v.t == VT::Num ? v.n : v.t == VT::Int ? (double)v.i : v.toNum();
                return true;
            };
            if (double re, im; part(args[0], re) && part(args[1], im)) return Value::complex(re, im);
        }
        else if (inv.t == VT::Complex && args.empty() && inv.hashKind.empty() && pristineBut(Touch::PlainValue | Touch::Reports)) {
            if (opEq(m, "re")) return Value::number(inv.n);
            if (opEq(m, "im")) return Value::number(inv.im());
            if (opEq(m, "abs")) return Value::number(cxAbs({inv.n, inv.im()}));
            if (opEq(m, "conj")) return Value::complex(inv.n, -inv.im());
        }
    }
    // `$s.subst($str, $repl, :g)` where the pattern's bytes do not occur, so no
    // character of it can: the string as it is, which is what methodCallPart3's
    // literal arm answers after walking the chain and substSelect's adverb setup
    // (neither touches `$/`). Mathematica::Serializer escapes the quotes of
    // every string it encodes this way, and most strings have none (#217). Any
    // adverb but :g, an empty or tagged pattern, and a tagged invocant take
    // the long way.
    if (inv.t == VT::Str && m.size() == 5 && opEq(m, "subst") && inv.hashKind.empty() && inv.enumName().empty() &&
        pristineBut(Touch::PlainValue | Touch::Reports)) {
        const Value* pat = nullptr;
        size_t npos = 0;
        bool plain = true;
        for (auto& a : args) {
            if (a.t == VT::Pair && a.namedArg) { plain = plain && (a.s == "g" || a.s == "global"); continue; }
            if (npos++ == 0) pat = &a;
        }
        if (plain && npos == 2 && pat->t == VT::Str && pat->hashKind.empty() && pat->enumName().empty() &&
            !pat->s.empty() && inv.s.str().find(pat->s.str()) == std::string::npos)
            return Value::str(inv.s);
    }
    // The commonest zero-argument coercions and queries on a PLAIN core value,
    // answered before the general chain, which spent ~150-250 ns reaching them
    // in an interpreted loop. Each arm answers what the chain's own arm does.
    // Anything tagged goes the long way: an enum value or type, an allomorph, a
    // native, a big Int, and a lazy, packed, shaped or Seq array.
    // (The plain-value test is Interpreter.h's, which -O's rtMElems and
    // rtMDefined make too. `.Num`, `.chars` and an Array's `.elems` are answered
    // below, with the lanes.)
    if (args.empty() && m.size() >= 2 && m.size() <= 8 && rtQueryPlain(inv) &&
        pristineBut(Touch::PlainValue | Touch::Reports)) {   // (each arm below that reads a container reports it)
        // `.WHICH` of a plain value — the general arm's own answer (whichOf)
        auto which = [&]() {
            Value w = Value::str(whichOf(inv));
            w.hashKind = whichIsObjAt(inv) ? "ObjAt" : "ValueObjAt";
            return w;
        };
        switch (inv.t) {
            case VT::Num:
                if (opEq(m, "defined")) return Value::boolean(true);
                if (opEq(m, "WHICH")) return which();
                if (opEq(m, "abs")) return Value::number(std::fabs(inv.n));
                break;
            case VT::Int:
                if (inv.big()) break;
                if (opEq(m, "Int")) return Value::integer(inv.i);
                if (opEq(m, "Str")) return Value::str(std::to_string(inv.i));
                if (opEq(m, "defined")) return Value::boolean(true);
                if (opEq(m, "WHICH")) return which();
                // (-2**63's abs is a big Int: the chain's)
                if (opEq(m, "abs") && inv.i != std::numeric_limits<long long>::min())
                    return Value::integer(inv.i < 0 ? -inv.i : inv.i);
                if (opEq(m, "is-prime")) return Value::boolean(inv.i > 0 && isPrimeU64((uint64_t)inv.i));
                break;
            case VT::Str:
                if (opEq(m, "Str")) return inv;
                if (opEq(m, "defined")) return Value::boolean(true);
                if (opEq(m, "WHICH")) return which();
                // the case maps of MethodCallPart3's string arms
                if (opEq(m, "uc")) return Value::str(mapCase(inv.toStr(), 1, 0));
                if (opEq(m, "lc")) return Value::str(mapCase(inv.toStr(), 0, 0));
                if (opEq(m, "tc")) return Value::str(mapCase(inv.toStr(), 0, 1));
                break;
            case VT::Bool:
                if (opEq(m, "WHICH")) return which();
                break;
            // `.key` / `.value`: MethodCallTail.cpp's Pair arm, as -O's rtMKey/rtMValue make it
            case VT::Pair:
                if (opEq(m, "key")) return rtMKey(*this, inv);
                if (opEq(m, "value")) return rtMValue(*this, inv);
                break;
            case VT::Any:
            case VT::Nil:
                if (opEq(m, "defined")) return Value::boolean(false);
                break;
            // a CORE type object (a user class may declare its own WHICH)
            case VT::Type:
                if (opEq(m, "WHICH") && !coreNameTaken(inv.s)) return which();
                break;
            case VT::Array:
                // `@a.all` and its kin: a junction of the elements, when each is a plain scalar's value
                if ((opEq(m, "all") || opEq(m, "any") || opEq(m, "one") || opEq(m, "none")) && inv.arr() && inv.s.empty() && !inv.ext() &&
                    inv.noWords() && !(inv.shape() && !inv.shape()->empty()) && !inv.holdsContainers()) {
                    const ValueList& src = *inv.arr();
                    bool scalars = true;
                    for (auto& e : src) if (e.t != VT::Int && e.t != VT::Num && e.t != VT::Rat && e.t != VT::Str && e.t != VT::Bool) { scalars = false; break; }
                    if (scalars) {
                        raceLen(inv.arr(), RaceAcc::Read);
                        Value j = Value::array(); j.setEnumName(m);
                        j.setArr(makePayload<ValueList>(src));
                        return j;
                    }
                }
                // `.kv` of a plain Array: (0, a, 1, b, …), the Seq the list arm builds
                if (opEq(m, "kv") && inv.arr() && inv.s.empty() && !inv.ext() &&
                    inv.noWords() && !(inv.shape() && !inv.shape()->empty()) &&
                    !inv.holdsContainers() && !inv.elemDefault() && inv.ofType().empty()) {
                    Value out = Value::array(); out.isList = true; out.s = "Seq"; raceLen(inv.arr(), RaceAcc::Read);
                    const ValueList& src = *inv.arr();
                    out.arr()->reserve(src.size() * 2);
                    for (size_t i = 0; i < src.size(); i++) {
                        out.arr()->push_back(Value::integer((long long)i));
                        out.arr()->push_back(src[i]);
                        // (a nested Array or Hash of an Array is in a container)
                        Value& e = out.arr()->back();
                        if (!inv.isList && (e.t == VT::Array || e.t == VT::Hash || e.t == VT::Range)) e.itemized = true;
                    }
                    return out;
                }
                break;
            // `.values` of a plain Hash: a Seq of its values, as the hash arm and
            // methodCall's kv-family step make it
            case VT::Hash:
                // `.elems` (and `.end`) of a plain Hash: its size. The general
                // arm counted what toList made of it, a Pair built for every entry.
                if ((opEq(m, "elems") || opEq(m, "end")) && inv.hash() && !inv.ext()) {
                    raceKeys(inv.hash(), RaceAcc::Read);
                    return Value::integer((long long)inv.hash()->size() - (m[0] == 'e' && m[1] == 'n'));
                }
                if (opEq(m, "values") && inv.hash()) {
                    Value out = Value::array(); out.isList = true; out.s = "Seq"; raceKeys(inv.hash(), RaceAcc::Read);
                    out.arr()->reserve(inv.hash()->size());
                    for (auto& kv : *inv.hash()) out.arr()->push_back(kv.second);
                    return out;
                }
                break;
            default: break;
        }
    }
    // The built-in methods the call sites answer for themselves, for every
    // other caller (CoreLanes.cpp). Last: what is answered above does not ask.
    if (const unsigned lane = coreLaneOf(m, args.size())) { bool taken = false; Value r = coreLaneNamed(lane, inv, m, args, taken); if (taken) return r; }
    return std::nullopt;
}

// What a core type's name means in the scope that is running, when a top-level
// user class took it: that class's registry name, or null where the name is
// the core type's (outside the declaration's scope, or never taken). The
// declaration bound the source name to its type object, so the scope answers.
const std::string* Interpreter::ownNamesake(std::string_view name, Env* scope) {
    if (!settingNameTaken(name)) return nullptr;
    if (!scope) scope = tctx().typeScope ? tctx().typeScope : tctx().cur.get();
    if (scope == kSettingTypeScope) return nullptr;
    Value* tv = scope ? scope->find(std::string(name)) : nullptr;
    if (!tv || tv->t != VT::Type || tv->s.empty() || tv->s == name) return nullptr;
    auto it = classes_.find(tv->s);
    if (it != classes_.end() && it->second) return &it->second->name;
    // …or another type the name was bound to (`my constant Int = Version`): its name, kept where it does not move
    static std::mutex mu;
    static std::set<std::string> kept;
    std::lock_guard<std::mutex> lk(mu);
    return &*kept.insert(tv->s.copyText()).first;
}

bool ownNameTaken(const std::string& name) { return settingNameTaken(name); }

// The types whose NAME a user class may take and become a type of its own
// (ownNamesake): those Rakudo's setting declares, where the setting's lexical
// symbol is found ahead of a GLOBAL class of the same name. isKnownTypeName is
// not that test. It also passes names this engine merely knows (`Nd`, `CArray`,
// every `X::…`), and a class of such a name is an ordinary class, found by name
// from any compilation unit that loads it.
// (at most 64: each has a bit in g_takenSettingNames)
static const std::vector<std::string_view>& settingTypeList() {
    static const std::vector<std::string_view> k = {
        "Any", "Mu", "Cool", "Int", "Num", "Rat", "FatRat", "Complex", "Bool", "Str", "Numeric", "Real", "Rational",
        "Stringy", "List", "Array", "Seq", "Slip", "Hash", "Map", "Pair", "Range", "Set", "SetHash", "Bag", "BagHash",
        "Mix", "MixHash", "Buf", "Blob", "Date", "DateTime", "Duration", "Instant", "Version", "Exception", "Failure",
        "Promise", "Supply", "Supplier", "Channel", "Match", "Regex", "Code", "Block", "Sub", "Method", "Routine",
        "Junction", "Whatever", "Capture", "Signature", "Parameter", "Positional", "Associative", "Iterable", "Callable"};
    return k;
}
int settingTypeIndex(std::string_view n) {
    static const std::unordered_map<std::string_view, int> ix = [] {
        std::unordered_map<std::string_view, int> m;
        for (size_t i = 0; i < settingTypeList().size(); i++) m.emplace(settingTypeList()[i], (int)i);
        return m;
    }();
    if (n.size() < 2 || n.size() > 11) return -1;
    auto it = ix.find(n);
    return it == ix.end() ? -1 : it->second;
}
bool settingTypeName(std::string_view n) { return settingTypeIndex(n) >= 0; }
std::atomic<uint64_t> g_takenSettingNames{0};
void noteSettingNameTaken(std::string_view n) {
    const int i = settingTypeIndex(n);
    if (i < 0) return;
    const uint64_t bit = uint64_t(1) << i;
    if (!(g_takenSettingNames.load(std::memory_order_relaxed) & bit)) g_takenSettingNames.fetch_or(bit, std::memory_order_relaxed);
    touch(Touch::CoreName);
}
// The integer kernel, the lean call and the return-type shortcut read these names as the core types.
bool kernelTypeNameTaken() {
    static const uint64_t mask = [] {
        uint64_t m = 0;
        for (const char* n : {"Int", "Num", "Str", "Bool", "Rat", "FatRat", "Complex", "Real", "Numeric", "Rational", "Any", "Mu", "Cool", "Stringy"})
            m |= uint64_t(1) << settingTypeIndex(n);
        return m;
    }();
    return (g_takenSettingNames.load(std::memory_order_relaxed) & mask) != 0;
}

// …and for a parameter: the name as the scope its routine was DECLARED in
// reads it (a multi is scored from its caller's scope), else the alias target
// every other parameter resolves once.
const std::string& Interpreter::paramTypeFor(const Param* p, const Value& cand) {
    if (!p->typeIsSetting && touched(Touch::CoreName) && cand.t == VT::Code && cand.code())
        if (const std::string* own = ownNamesake(p->type, cand.code()->closure.get())) return *own;
    if (p->aliasTarget) return *p->aliasTarget;
    if (p->typeIsSetting) return *(p->aliasTarget = &p->type);
    // (two modules may each import an `Item` of their own, so the routine's scope
    // is asked before the answer every scope shares)
    if (cand.t == VT::Code && cand.code() && cand.code()->closure && !p->type.empty() &&
        !classes_.count(p->type) && !subsets_.count(p->type) && !settingNameTaken(p->type))
        if (const Value* tv = cand.code()->closure->find(p->type); tv && tv->t == VT::Type && tv->ofType().empty())
            if (auto it = classes_.find(tv->s); it != classes_.end() && it->second) return *(p->aliasTarget = &it->second->name);
    return *(p->aliasTarget = &typeAliasTarget(p->type));
}

// A mainline `my Int $x` is predeclared when its scope is entered, before a
// `class Int` above it has run, so its cell holds the core type object. When
// the declaration itself runs, the name means the user class: the cell and the
// value `$x = Nil` resets to are made that class's type object.
void Interpreter::retypeNamesake(const std::string& type, Value* slot, Env* de, const std::string& name) {
    if (!(slot->s == type) || type.empty()) return;
    const std::string* own = ownNamesake(type);
    if (!own) return;
    *slot = Value::typeObj(*own);
    de->x().varDefault[name] = *slot;
}

// The ladder answers many methods by NAME: the arm for `chars` or `sqrt` turns
// whatever reaches it into a string or a number. That is right for a Cool
// value, which has those methods, and wrong for a Pair, a Set, a Version, a
// Regex, a Block, a Date or a Promise, which Rakudo refuses: `(a => 1).uc` was
// "A\t1". Likewise `.succ` and `.pred`, which belong to the types that count
// and answered for a List or a Hash. True for such a call, before any arm
// sees it; the caller hands it to methodCallUnresolved.
//
// Which names: the methods Cool has beyond Any's (tabledTypeHasMethod, from
// Rakudo's own lists), and `succ`/`pred`. Which values: the kinds below that
// are NOT Cool. A name the kind owns itself stays its own (a Supply's `lines`,
// a Date's `IO` and `succ`). Every other kind of value, and every other name,
// is left to the ladder.
//
// …and an object (or type object) of a class outside Any, `class C is Mu`: it
// has Mu's methods and its own, so every other name is its `handles *`'s or its
// FALLBACK's, or no method at all.
static bool outsideAny(const ClassInfo* c) {
    for (; c; c = c->parent.get()) {
        if (!c->extraParents.empty() || c->isGrammar) return false;
        if (!c->parent) return c->nativeParent == "Mu";
    }
    return false;
}
static bool muHasMethod(const std::string& m) {   // (Mu.^methods, as Rakudo has them)
    static constexpr std::string_view kMu[] = {   // (sorted: a binary search)
        "ACCEPTS", "BUILDALL", "BUILD_LEAST_DERIVED", "Bool", "CREATE", "Capture", "DEFINITE", "DUMP",
        "DUMP-OBJECT-ATTRS", "DUMP-PIECES", "HOW", "INSTANTIATE-GENERIC", "Int", "Numeric", "POPULATE", "REPR",
        "Real", "Str", "Stringy", "VAR", "WALK", "WHAT", "WHERE", "WHICH", "WHO", "WHY", "bless", "can",
        "clone", "defined", "does", "emit", "gist", "gistseen", "is-generic", "is-lazy", "isa", "item",
        "iterator", "new", "not", "note", "perl", "perlseen", "print", "put", "raku", "rakuseen", "return",
        "return-rw", "say", "self", "set_why", "sink", "so", "split", "take"};
    return std::binary_search(std::begin(kMu), std::end(kMu), std::string_view(m)) || m.compare(0, 9, "dispatch:") == 0 || (!m.empty() && (m[0] == '^' || m[0] == '!'));
}
bool Interpreter::typeLacksMethod(const Value& inv, const MName& m) {
    if (inv.t == VT::Object || inv.t == VT::Type) {
        const ClassInfo* c = nullptr;
        if (inv.t == VT::Object) c = inv.obj() ? inv.obj()->cls.get() : nullptr;
        else if (auto it = classes_.find(inv.s); it != classes_.end()) c = it->second.get();
        if (c && outsideAny(c) && !muHasMethod(m.s) && !const_cast<ClassInfo*>(c)->findMethod(m)) return true;
    }
    const char* kind = "";   // the method table's name for the kind, where it has one
    bool cool = false;       // Cool, but neither a number nor a string: only `succ`/`pred` are not its
    switch (inv.t) {
    case VT::Pair: break;
    case VT::Regex: kind = "Regex"; break;
    case VT::Code:
        if (!inv.code() || inv.code()->ci().isWhateverCode) return false;   // (a WhateverCode curries)
        kind = inv.code()->ci().isBlock ? "Block" : "Routine";
        break;
    case VT::Range: case VT::Match: cool = true; break;
    case VT::Array:
        if (!inv.enumName().empty() || !inv.enumType().empty()) return false;   // a Junction autothreads; an enum's type object
        if (inv.hashKind == "Capture") break;
        if (!inv.hashKind.empty() || !(inv.s.empty() || inv.s == "Seq")) return false;   // (a Uni, a Slip, a Buf's list)
        cool = true;
        break;
    case VT::Hash:
        if (inv.hashKind.empty() || inv.hashKind == "Map") { cool = true; break; }
        if (inv.hashKind == "Promise" || inv.hashKind == "Channel" || inv.hashKind == "Supply") { kind = inv.hashKind == "Promise" ? "Promise" : inv.hashKind == "Channel" ? "Channel" : "Supply"; break; }
        if (inv.hashKind == "Set" || inv.hashKind == "SetHash" || inv.hashKind == "Bag" || inv.hashKind == "BagHash" ||
            inv.hashKind == "Mix" || inv.hashKind == "MixHash" || inv.hashKind == "Date" || inv.hashKind == "DateTime") break;
        return false;   // a handle, a Proc, a Failure, a Proxy: not for this test
    case VT::Str:
        if (inv.hashKind != "Version") return false;
        break;
    case VT::Any: break;
    case VT::Type:
        if (!(inv.s == "Any" || inv.s == "Mu")) return false;
        break;
    case VT::Object:   // an exception (its class's own methods were asked before this)
        if (!inv.obj() || !inv.obj()->cls || !inv.obj()->cls->isException()) return false;
        break;
    default: return false;
    }
    if (m == "succ" || m == "pred") return !(inv.t == VT::Hash && inv.hashKind == "Date");
    if (cool) return false;
    // (not one of Cool's own: asked of the table once a name, on each thread; the table does not change)
    static thread_local std::unordered_map<std::string, bool> coolOwn;
    auto co = coolOwn.find(m.s);
    if (co == coolOwn.end()) co = coolOwn.emplace(m.s, tabledTypeHasMethod("Cool", m.s) == 1 && tabledTypeHasMethod("Any", m.s) != 1).first;
    if (!co->second) return false;
    if (*kind) return tabledTypeHasMethod(kind, m.s) != 1;
    if (m == "Num" && inv.t == VT::Hash && quantValueType(inv.hashKind.str())) return false;   // (a Mix has its total as a Num)
    return !(m == "IO" && inv.t == VT::Hash && (inv.hashKind == "Date" || inv.hashKind == "DateTime"));   // (Dateish has an `IO`)
}

// A user class's TYPE OBJECT answers its own methods first, as an instance does
// (methodCallOwn). `class Date { method today {…} }; Date.today` met the
// built-in Date's `today` arm, which tests the name `Date`, long before the arm
// that looks a type object's class up (MethodCallPart2.cpp); `new` was the one
// name that had been reported and fixed. That arm keeps `new` (its multis ADD
// to the default constructor), a meta call (`.^name`), a role (punned there)
// and a name the class delegates with `handles`.
std::optional<Value> Interpreter::methodCallOwnType(const Value& inv, const std::string& name, ValueList& args,
                                                    const std::vector<ExprPtr>* rwArgs) {
    if (name.empty() || name[0] == '^' || name[0] == '!') return std::nullopt;
    auto it = classes_.find(inv.s);
    if (it == classes_.end() || !it->second || it->second->isRole) return std::nullopt;
    ClassInfo* ci = it->second.get();
    const MName m{name};
    // (a grammar's own `parse` keeps the arm that knows the built-in parse is what its `nextwith` reaches)
    if ((ci->isGrammar || ci->findRule("TOP")) && (name == "parse" || name == "subparse" || name == "parsefile")) return std::nullopt;
    if (!ci->delegatedNames.empty() && ci->delegatedNames.count(m)) return std::nullopt;
    ClassInfo* owner = nullptr;
    Value* um = ci->findMethodForCall(m, langRev_ < 2, &owner);
    if (!um || (um->t == VT::Code && um->code() && um->code()->ci().isStub)) return std::nullopt;
    return invokeMethodChain(m, ci, inv, std::move(args), rwArgs, um, owner);
}

// A Pod block's `.raku`, as Rakudo writes it: the constructor that builds it,
// `Pod::Heading.new(level => 1, config => {}, contents => [Pod::Block::Para.new(…)])`,
// each block inside it the same way. It was the block's text.
std::string Interpreter::podRaku(const Value& v) {
    if (v.t == VT::Array && v.arr()) {
        std::string o = "[";
        for (size_t i = 0; i < v.arr()->size(); i++) o += (i ? ", " : "") + podRaku((*v.arr())[i]);
        return o + "]";
    }
    if (!(v.t == VT::Hash && v.hashKind == "Pod" && v.hash())) return methodCall(v, "raku", ValueList{}).toStr();
    const auto& h = *v.hash();
    auto pc = h.find("podclass");
    // a declarator block's names its declarand and its two parts, the leading
    // one a Str in an Array and the trailing one an Array in one; its text is
    // in neither its `contents`
    if (pc != h.end() && pc->second.s.str() == "Pod::Block::Declarator") {
        auto part = [&](const char* k, bool nested) {
            auto it = h.find(k);
            if (it == h.end() || it->second.t != VT::Str) return std::string("[]");
            const std::string s = methodCall(it->second, "raku", ValueList{}).toStr();
            return nested ? "[[" + s + "],]" : "[" + s + "]";
        };
        auto w = h.find("WHEREFORE");
        return "Pod::Block::Declarator.new(WHEREFORE => " +
               methodCall(w == h.end() ? Value::any() : w->second, "raku", ValueList{}).toStr() +
               ", leading => " + part("leading", false) + ", trailing => " + part("trailing", true) +
               ", config => {}, contents => [])";
    }
    std::string o = (pc != h.end() ? pc->second.s.copyText() : std::string("Pod::Block")) + ".new(";
    for (const char* k : {"name", "type", "meta", "level", "caption", "headers", "term", "config", "contents"}) {
        auto it = h.find(k);
        if (it == h.end() && std::strcmp(k, "config") != 0) continue;   // (a block's config is {} when it has none)
        if (o.back() != '(') o += ", ";
        o += std::string(k) + " => " + (it == h.end() ? std::string("{}") : podRaku(it->second));
    }
    return o + ")";
}

// `Uni.encode` is a Buf whatever the encoding (#251): Rakudo's Uni answers
// `Buf` where Str.encode answers utf8, Blob[uint8] or utf16, so
// `$s.NFD.encode ~~ Buf` and a `--> Buf` return check hold. The codepoints
// are encoded as they are: an NFD stays decomposed.
//
// `Unicode` (#252) says which Unicode version the engine's tables come from —
// 18.0, the UCD the generators in tools/ read — and whether strings are NFG,
// which they are. Both are class methods and instance accessors, as in Rakudo.
std::optional<Value> Interpreter::unicodeMethod(const Value& inv, const std::string& m, const ValueList& args) {
    if (inv.t == VT::Array && m == "encode" &&
        (inv.s == "Uni" || inv.s == "NFC" || inv.s == "NFD" || inv.s == "NFKC" || inv.s == "NFKD")) {
        std::string s;
        if (inv.arr()) for (auto& x : *inv.arr()) s += cpToUtf8((uint32_t)x.toInt());
        Value b = methodCall(Value::str(s), "encode", ValueList(args), nullptr);
        if (b.t == VT::Str && b.hashKind == "Blob") {
            b.hashKind = "Buf"; b.setEnumName(""); identify(b);
            if (b.ofType() == "uint8") b.ofTypeM() = "";   // utf16le is a plain Buf, not Buf[uint8]
        }
        return b;
    }
    const bool type = inv.t == VT::Type && inv.s == "Unicode" && inv.hashKind.empty() && !classes_.count("Unicode");
    if (!type && !(inv.t == VT::Hash && inv.hashKind == "Unicode" && inv.hash())) return std::nullopt;
    auto field = [&](const char* k) -> Value {
        if (!type) { auto it = inv.hash()->find(k); if (it != inv.hash()->end()) return it->second; }
        if (k[0] == 'N') return Value::boolean(true);
        Value v = Value::str("18.0"); v.hashKind = "Version"; return v;
    };
    if (m == "version" || m == "NFG") return field(m == "NFG" ? "NFG" : "version");
    if (type && m == "new") {
        Value u = Value::makeHash(); u.hashKind = "Unicode";
        (*u.hash())["version"] = field("version"); (*u.hash())["NFG"] = field("NFG");
        for (auto& a : args)
            if (a.t == VT::Pair && (a.s == "version" || a.s == "NFG") && a.pairVal()) (*u.hash())[a.s.str()] = *a.pairVal();
        return u;
    }
    if (!type && (m == "raku" || m == "gist")) return Value::str(inv.gist());
    return std::nullopt;
}


// An object's LIST VIEW is its own `.list`.
//
// Rakudo's Any writes its list methods over `self.list` — `.elems` is
// `self.list.elems`, `.Slip` is `self.list.Slip`, `.hash` stores `self.list` —
// and the contextualizers call those methods: `@$x` is `$x.cache`, `|$x` is
// `$x.Slip`, `%$x` is `$x.hash`. A class that writes `method list` has
// thereby said what each of them answers. Here every built-in arm took the
// object for the one-element list a scalar is, so Math::Matrix's `|$matrix`
// was one item and not its cells (#320).
//
// Holds for a defined object of a user class whose class writes a real `list`
// and neither the method asked for nor a delegation of it. One that is a
// built-in underneath (`class V is Array`) is that built-in to these methods —
// its `.elems` is the Array's — except for `.cache`, which List writes over
// `self.list` as Any does.

static bool realMethod(ClassInfo* ci, const char* n) {
    Value* um = ci->findMethod(n);
    return um && um->t == VT::Code && um->code() && !um->code()->ci().isStub;
}
// The class of such an object, when Any's `m` would go through its `list`; else nullptr.
static ClassInfo* listsItself(const Value& v, const std::string& m) {
    if (v.t != VT::Object || !v.obj() || !v.obj()->cls) return nullptr;
    if (v.obj()->hasBoxed && m != "cache") return nullptr;
    ClassInfo* ci = v.obj()->cls.get();
    return realMethod(ci, "list") ? ci : nullptr;
}

// Any's methods that Rakudo writes over `self.list`, each one checked against
// it (t/siblings/families/object-list-view.txt). Not here, because they are
// not: `.Str`, `.gist`, `.raku`, `.Bool`, `.Numeric`, `.Capture`, `.tree`,
// `.item`, `.reduce`, `.produce`, `.toggle`.
static bool anyListMethod(const std::string& m) {
    static const std::unordered_set<std::string> k = {
        "elems", "end", "List", "Array", "Slip", "Seq", "cache", "flat", "eager", "iterator",
        "hash", "Hash", "keys", "values", "kv", "pairs", "antipairs", "invert", "pairup",
        "sum", "min", "max", "minmax", "join", "reverse", "head", "tail", "skip", "first",
        "map", "flatmap", "grep", "sort", "collate", "unique", "squish", "repeated",
        "rotor", "batch", "combinations", "permutations", "classify", "categorize",
        "pick", "roll", "are", "duckmap", "deepmap", "nodemap", "Supply",
        "Set", "SetHash", "Bag", "BagHash", "Mix", "MixHash"};
    return k.count(m) != 0;
}

// `$obj.elems`, when the class has no `elems` of its own: `$obj.list.elems`.
// (A `list` that answers the object itself has nothing more to say, and the
// built-in arm takes it as before.)
std::optional<Value> methodViaOwnList(Interpreter& I, const Value& inv, const std::string& m, ValueList& args,
                                      const std::vector<ExprPtr>* rwArgs) {
    if (!anyListMethod(m)) return std::nullopt;
    // (`.Hash` is the Hash of `.hash`, which the class may write itself)
    const bool viaHash = m == "Hash" && inv.t == VT::Object && inv.obj() && inv.obj()->cls &&
                         !inv.obj()->hasBoxed && realMethod(inv.obj()->cls.get(), "hash");
    ClassInfo* ci = viaHash ? inv.obj()->cls.get() : listsItself(inv, m);
    if (!ci || ci->delegatedNames.count(m)) return std::nullopt;
    Value l = I.methodCall(inv, viaHash ? "hash" : "list", ValueList{});
    if (l.t == VT::Object) return std::nullopt;
    if (m == "values" && l.t == VT::Array) return l;   // Any.values IS the list, not a Seq over it
    return I.methodCall(l, m, std::move(args), rwArgs);
}

// `@$obj`, `|$obj`, `%$obj`: the object's `cache`, `Slip` or `hash` — its own
// method of that name, or Any's over its `list` (above). nullopt for an object
// that writes neither, which is what it always was: the one item, or the
// built-in it is underneath.
std::optional<Value> objectInContext(Interpreter& I, const Value& v, const char* how) {
    if (v.t != VT::Object || !v.obj() || !v.obj()->cls) return std::nullopt;
    if (!realMethod(v.obj()->cls.get(), how) && !listsItself(v, how)) return std::nullopt;
    Value r = I.methodCall(v, how, ValueList{});
    if (r.t == VT::Object && r.obj() == v.obj()) return std::nullopt;
    return r;
}

// `self!name` is resolved in the package it is WRITTEN in, as Rakudo resolves
// it: in a class's method, that class's own `!name`, even when the object is
// a mixin or a subclass with one of its own; in a role's method, the class
// the role was composed into — the nearest one up the object's chain. So
// `(Puppy.new but Violinist) but Diva` bows as a Puppy in `greet`, as a
// Violinist in `fiddle` and as a Diva in `captivate` (rakudo#2663). Null
// leaves the ordinary lookup, as outside a class and for `!Pkg::name`.
Value* privateInCallerPackage(Interpreter& I, const Value& inv, std::string_view name) {
    if (inv.t != VT::Object || !inv.obj() || !inv.obj()->cls || name.find("::") != std::string_view::npos) return nullptr;
    // Every private call walks here, so the walk takes no atomics until it has
    // to: a scope with no extras has no pkgType, an empty weak_ptr is told by
    // its control block, and the common answer — the package IS the object's
    // class — by comparing control blocks (owner_before), all without lock().
    // privmeth was 6% slower than v5.8.0 with a lock() a frame.
    static const std::weak_ptr<ClassInfo> kNone;
    const std::shared_ptr<ClassInfo>& own = inv.obj()->cls;
    // One class in the object's chain (no parent, no mixin, no extra parent):
    // whatever package the call is written in, the method it reaches is that
    // class's `!name`, which the ordinary lookup finds — skip the walk.
    if (!own->parent && own->extraParents.empty()) return nullptr;
    for (Env* e = Interpreter::tctx().cur.get(); e; e = e->parent.get()) {
        if (!e->ex) continue;
        const std::weak_ptr<ClassInfo>& w = e->ex->pkgType;
        if (!w.owner_before(kNone) && !kNone.owner_before(w)) continue;   // never set
        if (!w.owner_before(own) && !own.owner_before(w)) return nullptr;  // the object's own class
        auto t = w.lock();
        if (!t) continue;
        if (t->isRole) {
            for (ClassInfo* c = inv.obj()->cls.get(); c; c = c->parent.get())
                if (c->doneRoles.count(t->name)) return c->findMethod("!" + std::string(name));   // (a mixin's role too)
            return nullptr;
        }
        if (t.get() == inv.obj()->cls.get()) return nullptr;
        std::function<bool(const ClassInfo*)> isa = [&](const ClassInfo* c) {
            if (!c) return false;
            if (c == t.get()) return true;
            for (auto& x : c->extraParents) if (isa(x.get())) return true;
            return isa(c->parent.get());
        };
        if (!isa(inv.obj()->cls.get())) return nullptr;
        return t->findMethod("!" + std::string(name));
    }
    return nullptr;
}

// A private call's own resolution, ahead of methodCall's ordinary lookup: a
// plain `self!name` in its package (above); `!Pkg::name` the private method OF
// THAT PACKAGE — what compiled code calls for `$o!Pkg::name`, and for a plain
// `self!name` in a class's method, which names its class (Codegen). An object
// that is no Pkg, or a Pkg without one, gets the ordinary lookup of `!name`.
// A TYPE OBJECT of a class is that class's invocant as an instance is (`C.pub`
// whose `self!priv` compiled names `!C::priv`). Empty: carry on with
// methodCall's ordinary lookup of `m`.
std::optional<Value> privateCallFirst(Interpreter& I, const Value& inv, const std::string& m, ValueList& args,
                                      const std::vector<ExprPtr>* rwArgs) {
    const size_t q = m.rfind("::");
    const bool typeObj = inv.t == VT::Type;
    if (q == std::string::npos) {
        if (typeObj) return std::nullopt;
        if (Value* um = privateInCallerPackage(I, inv, std::string_view(m).substr(1))) return I.invokeMethod(*um, inv, std::move(args), rwArgs);
        return std::nullopt;
    }
    const std::string bare = "!" + m.substr(q + 2);
    auto ci = I.classes_.find(m.substr(1, q - 1));
    ClassInfo* own = nullptr;
    if (typeObj) { auto oi = I.classes_.find(inv.typeName()); if (oi == I.classes_.end()) return std::nullopt; own = oi->second.get(); }
    else own = inv.obj()->cls.get();
    if (ci != I.classes_.end() && ci->second) {
        bool isa = false;
        for (ClassInfo* c = own; c && !isa; c = c->parent.get()) isa = c == ci->second.get();
        if (isa) if (Value* um = ci->second->findMethod(bare)) return I.invokeMethod(*um, inv, std::move(args), rwArgs);
    }
    return I.methodCall(inv, bare, std::move(args), rwArgs);
}

} // namespace rakupp
