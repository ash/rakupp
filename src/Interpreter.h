#pragma once
#include "Ast.h"
#include "Token.h"   // TokenXform — P1-L10N's `.AST($lang)` seam
#include "Value.h"
#include "StrMap.h"  // classes_: a string-keyed table looked up by a view
#include "Cycle.h"   // the backup cycle collector: Env notes what a scope exit drops
#include "IntOps.h"
#include "ConstInit.h"  // RAKUPP_CONSTINIT on the thread_local declarations below
#include "RaceDetector.h"  // --race: the sync edges (RaceDone, RaceCv, the fork in BigStackThread)
#include "Pristine.h"      // what a shortcut asks before it answers ahead of the general code
#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <condition_variable>
#include <deque>
#include <exception>
#include <functional>
#if !defined(_WIN32)
#include <pthread.h>
#endif
#include <memory>
#include <optional>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <chrono>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// A branch that is almost never taken. MSVC has no __builtin_expect, so there
// it is only the condition — and this header reaches the MSVC build (the
// inline rtSinkStmt below), which a bare __builtin_expect broke.
#ifndef RAKUPP_UNLIKELY
#if defined(__GNUC__) || defined(__clang__)
#define RAKUPP_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#define RAKUPP_UNLIKELY(x) (x)
#endif
#endif

namespace rakupp {

// A string against a literal spelling: the length first, then a memcmp of a
// length the compiler knows. `s == "lit"` means the same, but its cost depends
// on whether Clang inlines std::operator== at that site; outlined, every
// compare pays a strlen and a call, and in a function holding a hundred of
// them that decision moves with every edit anywhere in the function (it cost
// fib 6% once, and method dispatch 6% of the objects benchmark). This
// spelling costs the same wherever it lands.
template <std::size_t N>
[[gnu::always_inline]] inline bool opEq(const std::string& s, const char (&lit)[N]) {
    return s.size() == N - 1 && std::memcmp(s.data(), lit, N - 1) == 0;
}

// From Regex.h, which this header does not need in full: the subrule resolver
// a compiled pattern calls for `<NAME>`, and the match-time callbacks into the
// interpreter. (An identical alias in both headers is one type, not two.)
struct RxMatch;
struct GrammarHooks;
struct ParseNode;
class Regex;
struct RxCursorCall;
struct RxPlan;   // RegexPlan.cpp: what every match of one regex has in common, worked out once
// …and the one src/Regex.h declares for a lexical token's compiled pattern
using LexRegexLookup = std::function<std::shared_ptr<const Regex>(const std::string& name)>;
using SubResolver = std::function<bool(const std::string& name, const std::string& subj,
                                       long pos, RxMatch& out)>;

// How a type-check failure renders the offending value (Rakudo: `.raku`, elided
// past 23 chars). Shared by the five message builders across Interpreter/Builtins.
std::string typeCheckRepr(const Value& v);
// …and the whole message a hand-built X::TypeCheck renders from its attributes
// (InterpreterBinding.cpp); "" for any other type
std::string typeCheckMessageFor(const std::string& type, const ValueList& namedArgs);
bool failureOwnMethod(const std::string& name);   // a method Failure itself declares (InterpreterBinding.cpp)
// The value half of a typed container's `ofType` — the ELEMENT type it
// constrains its slots to, "" when it constrains nothing (untyped, Any/Mu, or
// one of the NATIVE lowercase types, which have their own narrower checks).
// A Hash's ofType is "valueType,keyType"; an Array's is the element type.
std::string elemTypeOfSpec(const std::string& ofType);
// How an element-check message names the container written to: a variable's own
// spelling, or an accessor's private-attribute spelling (`self.data` → `@!data`).
std::string containerNameOf(const Expr* e, char sigil);

double randDouble(); // uniform random in [0,1)
// The thread's generator (erand48's 48 bits) for a loop kernel to draw from on
// its own: `next()` is what randDouble() would have answered
struct RandState {
    uint64_t x = 0;
    double next() {
        x = (x * 0x5DEECE66DULL + 0xB) & ((1ULL << 48) - 1);
        return (double)x * (1.0 / 281474976710656.0);
    }
};
RandState randTake();   // (seeds it first, as randDouble does)
void randGive(const RandState& s);
// Bareword value constants (pi/e/i/tau/now/time/rand) — true when `n` is one,
// with the freshly computed value in `out`. Shared by the interpreter's
// NameTerm eval and the codegen's rtNameTerm so the two cannot drift.
bool nameTermConstant(const std::string& n, Value& out, bool sixE = false); // sixE: `nano` exists
// CORE's enum MEMBERS by name, bare (`Less`) or qualified (`Order::Less`):
// True/False, Order, PromiseStatus, Signal, Endian, SeekType, ProtocolType.
// Shared for the same reason, by three readers — NameTerm eval, rtNameTerm and
// the MAIN command-line reader, which turns an argument that names an enum
// value into that value.
bool coreEnumValue(const std::string& n, Value& out);
// …the same member as one Value per name that lives as long as the program
// (null for a name that is none), for a NameTerm to keep (see coreVal)
const Value* coreEnumValueRef(const std::string& n);
const Value* coreEnumMemberByValue(std::string_view type, long long value, bool& known);   // `Order(1)`
// A core enum's table, as a declared enum's type object holds it — the tagged
// list of `key => Int` pairs — and its members, both in declaration order.
// Null for any other type.
const Value* coreEnumTable(std::string_view type);
const std::vector<const Value*>* coreEnumList(std::string_view type);
bool isCoreEnumMemberName(const std::string& n);   // …is there one by this name (cheaply)
// What an array composer's rule asks of the way an item is WRITTEN (Interpreter::
// composeArrayItem): its node kind, a variable's sigil, a hyper method call, and
// for a prefix one of `@` (ctx@), `%` (ctx%), `d` (decont), `|` (a slip), else 0.
struct ComposerItem { NK kind; char sigil; bool hyper; char unary; };
bool isKnownTypeName(std::string_view n); // core type-name set (Int, Str, …)
bool isWordInfixName(std::string_view n);    // `eq`, `x`, `and`, `div`, … (InterpreterCalls.cpp)
bool wordInfixIsRoutine(std::string_view n); // …and the three the setting has as routines too: min, max, minmax
bool settingTypeName(std::string_view n);   // …and the ones a user class may take and be its own type (MethodCallEntry.cpp)
// Which of them some scope has BOUND (a class, a constant, an enum value, a subset, an import of that
// name): a bit a name, so every thread may ask and arm without a lock. Clear means the name is the
// setting's everywhere, and nothing asks the scope about it.
extern std::atomic<uint64_t> g_takenSettingNames;   // (MethodCallEntry.cpp)
int settingTypeIndex(std::string_view n);            // its bit, or -1 for a name that is no setting type
void noteSettingNameTaken(std::string_view n);       // arms it, and Touch::CoreName
inline bool settingNameTaken(std::string_view n) {
    const uint64_t m = g_takenSettingNames.load(std::memory_order_relaxed);
    if (!m) return false;
    const int i = settingTypeIndex(n);
    return i >= 0 && ((m >> i) & 1);
}
bool kernelTypeNameTaken();   // …one of those the integer kernel and the lean call read as the core type
bool isSettingMetamodelName(std::string_view n); // `Metamodel::ClassHOW` and the rest of the setting's
// A channel's send wakes one parallel-mode reader waiting for it, its close
// or failure all of them (BuiltinsSupply.cpp). A reader declares a ChanWait,
// arms it under the channel's stripe when its look found nothing, and parks
// once the stripe is let go.
void chanWake(const void* chan, bool all = false);
struct ChanWait {
    const void* chan; ChanWait* next = nullptr;
    bool armed = false, linked = false;   // (armed: the owner's own; linked: under the list's lock)
    std::atomic<bool> woken{false};
    std::condition_variable cv;
    explicit ChanWait(const void* c) : chan(c) {}
    ~ChanWait() { disarm(); }
    void arm();
    // returns at a wake, or after ms; a wait that was not armed returns at
    // once. `spin` watches for the wake for a moment before it sleeps.
    void park(int ms, bool spin = false);
    void disarm();
};
// what a channel's `.close` waits on: its `.Supply` readers going away
inline const void* chanReadersKey(const void* chan) { return (const char*)chan + 1; }
const std::set<std::string>& coreTypeNames(); // …the set itself, for "Did you mean" ranking
std::vector<std::string> suggestNames(const std::string& name, const std::vector<std::string>& cands);
std::vector<std::string> variableSuggestions(const std::string& name, const std::vector<std::string>& cands);   // (DeclCheck.h too)
std::string undeclaredVariableMessage(const std::string& name, const std::vector<std::string>& sug);
const std::vector<std::string>& coreRoutineNames();   // (DeclCheck.cpp)
std::string didYouMean(const std::vector<std::string>& sug); // ". Did you mean 'X'?" or ""
std::string unknownParentMessage(const std::string& child, const std::string& parent,
                                 const std::vector<std::string>& sug);   // X::Inheritance::UnknownParent's
// A custom Real (a `does Real` class with `.Bridge`) numifies through the object
// itself — `toNum()` answers 0 for one. Defined in BuiltinsSupply.cpp.
double numValueOf(Interpreter& I, const Value& v);
// The NATIVE lowercase type names (int, num, str, int64, …). Deliberately
// separate from isKnownTypeName, which lists the boxed types.
bool isNativeTypeName(const std::string& n);
// What a native PARAMETER unboxes its argument to, as Rakudo's binder names
// it: the signed ints (`atomicint` is one), the unsigned ones (`byte` is a
// uint8), num and str. NativeCall's C spellings are ints too (`long`, `bool`;
// `size_t` unsigned); `array` and `void` are None.
enum class NatKind : unsigned char { None, Int, UInt, Num, Str };
NatKind nativeKindOf(const std::string& type);
Value makeCollation();   // a fresh `Collation` (every level on)
// `&trait_mod:<is>` when no user multi of that name is in scope: the engine's
// own traits as an inspectable group (see its definition)
const Value& builtinTraitIsGroup();
// Installation-repository prefixes, in resolution order.
const std::vector<std::string>& rakuRepoPrefixes();
// the store every user of this rakupp shares: $RAKUPP_SITE, else
// <prefix>/share/rakupp/site (it may not exist yet)
std::string rakuppSiteStore();
// the stores a search path names (`inst#…` entries), then the default repositories
std::vector<std::string> repoPrefixesForPath(const std::vector<std::string>& searchPath);
int signalNumberOfName(const std::string& n); // Signal-enum name → OS number ("SIGINT"→2), -1 if unknown
std::vector<std::pair<std::string, int>> signalNamesAndNumbers(); // every Signal name this build knows
void srandSeed(long long s); // reseed the RNG (srand)
void rakuppSetSeed(long long s); // --seed=N: what every thread's FIRST rand() seeds from, instead of time+pid
void rakuppSetTrace(bool on);    // --trace: print every statement to stderr as it runs
// The size a big-stack thread asks for: 1 GiB, or whatever --stack-size set.
size_t rakuppStackBytes();
// --stagestats: the module loads inside a run, in the order they began, with
// nesting depth and inclusive wall time (a `use` inside a module is deeper).
struct StageModuleLoad { std::string name; int depth; double ms; };
void stageStatsEnable(bool on);
bool stageStatsOn();
std::vector<StageModuleLoad> stageModuleLoads();

#if defined(_WIN32)
// Big-stack worker threads on Windows (_beginthreadex with a reserved stack).
// Defined in Runtime.cpp so <windows.h> stays out of this widely-included header.
std::uintptr_t bigStackCreate(void (*entry)(void*), void* arg, std::size_t stackBytes); // 0 on failure
void           bigStackJoin(std::uintptr_t h);
void           bigStackClose(std::uintptr_t h);
#endif

// The canonical identity of a value (what `.WHICH` answers) and the LOOKUP key a
// quanthash uses for it — see Builtins.cpp. A plain Str keys on its own content;
// everything else on its identity, so `42`, `"42"` and `<42>` are three elements.
std::string whichOf(const Value& v);
std::string baggyKeyStr(const Value& v);
std::string strElemKey(std::string s);      // …for a plain Str's text
std::string pairElemKey(const Value& p);    // …for the key of a Pair
std::shared_ptr<Value> quantElem(const ValueHash& h, const std::string& key, const Value& weight); // the element back
const char* quantValueType(const std::string& kind);   // (BuiltinsShared.h)
ValueHash quantAsPlain(const Value& q);      // …and its entries as a plain Hash has them, by what the elements say
// What one answers for an element it does not hold, whatever type its elements
// are declared (the `ofType` of one is its KEY type)
inline Value quantMissing(const Value& q) { return q.hashKind[0] == 'S' ? Value::boolean(false) : Value::integer(0); }
bool quantAccepts(const Value& q, const Value& topic);   // `$topic ~~ $q`
Value quantTotal(const Value& q);           // the number of a Set, Bag or Mix: its weights added up, exactly
Value quantWeight(Value w, bool mix);       // what a Bag or a Mix makes of a weight; refuses what is none
bool quantPut(ValueHash& h, const std::string& kind, const std::string& key,   // one weight into a *Hash kind
              const std::shared_ptr<Value>& elem, const Value& weight);
Value emptyQuantSingleton(const std::string& kind);   // the one empty Set/Bag/Mix
Value makeBaggy(const ValueList& items, const std::string& kind,
                bool pairsAsElements = false); // Set/Bag/Mix builder (Builtins.cpp)

// Numify a string with Raku-correct result type (Int/Rat/Num), BigInt-aware
// (defined in Interpreter.cpp). Non-numeric input yields an undefined value.
Value numifyStr(std::string_view in);
std::string asciiDecimalDigits(std::string_view s);   // "٢٠١٠" → "2010": any Nd digit as its ASCII one
long long temporalField(const Value& v, const char* what);   // a Date/DateTime field, a Str refused as Rakudo's (Interpreter.cpp)
Value temporalSecond(const Value& v);                       // …and a second (refused, or kept as given)
std::string smileyGot(const Value& got, char sm);   // "Int (Int) (perhaps Nil was assigned …)" (InterpreterOperators.cpp)
char ofTypeSmiley(const std::string& ofType);       // 'D' of an `Int:D` element type, 'U' of `Int:U`, else 0 (InterpreterBinding.cpp)
// numifyStr, but a string that isn't a number THROWS X::Str::Numeric the way
// Rakudo does in numeric context (`"a" + 1`), instead of silently reading as 0.
Value numifyStrOrThrow(std::string_view in);
// The quiet form: a non-numeric string becomes an unthrown Failure (Rakudo's `+"a"`).
Value numifyStrFailure(std::string_view in);
// An ARMED Failure: payload type + diagnostic, throwing the moment it is used.
// A negative subscript is out of range (see the definitions in InterpreterBinding.cpp).
Value negIndexFailure(long long i);            // reads: the armed X::OutOfRange Failure
// a native element type (`int`, `uint8`, `num32`, `str`, …) — a natively typed array has no containers
inline bool isNativeElemType(const std::string& ot) {
    for (const char* p : {"int", "uint", "num", "str", "byte", "atomicint"})
        if (ot.compare(0, strlen(p), p) == 0) return true;
    return false;
}
long long writeIndexInt(const Value& k); // a WRITE index: Inf/NaN throw instead of growing to LLONG_MAX
[[noreturn]] void negIndexThrow(long long i);   // writes: throw it
// `Empty` is a SINGLETON empty Slip: `Empty === Empty` and `slip() === Empty`
// are both True, and `===` on a list compares storage, so every mention must
// hand back the same one (sheet LA-06). Its buffer stays empty — nothing can
// push into an Empty, and the Slip that `slip(1, 2)` builds is a fresh value.
inline const Value& emptySlipSingleton() {
    static const Value kEmpty = [] {
        Value e = Value::array(); e.isList = true; e.s = "Slip"; return e;
    }();
    return kEmpty;
}
// The bare Failure TYPE OBJECT is never the right return for a refusal — it
// slid through arithmetic as 0 where Rakudo's Failure detonates.
bool isPlatformHash(const Value& v); // $*DISTRO / $*KERNEL / $*VM
// A list ELEMENT that stringifies only through the interpreter (strOf): an
// object (its own .Str), a Proxy container (its FETCH), or a nested list
// holding one — `@d.push: ($x, 6)` keeps $x's container in the inner list.
bool strNeedsElementRead(const Value& e);
inline Value armedFailure(const char* type, const std::string& msg) {
    Value f = Value::makeHash(); f.hashKind = "Failure";
    (*f.hash())["exception"] = Value::typeObj(type);
    (*f.hash())["message"] = Value::str(msg);
    return f;
}
// A subscript that REFUSED: `$str<k>` on a non-Associative never reached a slot,
// so the Failure standing in for it is NOT in a container and sinking the
// statement detonates it. Rakudo draws the line at where the value came from
// rather than what it is — `$s<k>;` throws, while the same Failure STORED in a
// slot and read back (`my @a = $f,; @a[0];`) stays quiet — so this is counted per
// evaluation instead of flagged on the value: the sink site compares the count
// across its own expression, and a later read of a stored Failure raises none.
// (Thread-local because the count is only ever read on the thread that bumped it.)
RAKUPP_CONSTINIT extern thread_local unsigned long long g_subscriptRefusals;
inline Value refusedSubscript(const char* type, const std::string& msg) {
    ++g_subscriptRefusals;
    return armedFailure(type, msg);
}
// `val()`: a fully-numeric string becomes the matching allomorph (IntStr/RatStr/
// NumStr/ComplexStr — the number AND its source spelling); anything else passes
// through unchanged. Shared by the `val` builtin, prompt(), and MAIN's argv.
Value valAllomorph(const Value& v);
// The C3 method resolution order over a class's user-class ancestry (MethodCallPart2.cpp)
std::vector<ClassInfo*> c3ClassMro(ClassInfo* c);
// $TMPDIR, then TEMP, then TMP — Rakudo's order, and the only one that answers
// on Windows, which sets the latter two and never the first.
std::string tmpDirPath();
// Build a shaped array (`my @a[2;3]` / `Array.new(:shape(2;3))`): a fixed row-major
// structure, optionally filled from a flat list, tagged with its dimensions.
Value makeShapedContainer(const std::vector<long long>& dims, const std::string& declType,
                          const ValueList* fill = nullptr);
extern std::atomic<bool> g_anyShaped;   // has any shaped array been made? (gates the dimension checks)
// DEPS-PLAN. With `rakupp --auto`, a `use` that finds nothing asks
// `g_depsExe install --auto` for it (g_depsFetch). Without it, the error lists
// every module the program is missing and the two commands that install them
// (g_depsHints, spelled with the name the engine was invoked by, g_depsCmd).
// Both are off unless main() turns them on for an interpreter run, so a
// compiled binary, an embedding host and Raku.js never fetch or advise.
extern bool g_depsFetch;
extern bool g_depsHints;
extern std::string g_depsExe;
extern std::string g_depsCmd;
extern std::string g_depsProgram;   // what a compile mode is compiling, for the installed lines
// The fetch itself, shared by the loader and the compile modes: true when the
// installer put something in the store; else `reason` is what it said.
bool depsAsk(const std::string& name, const std::string& verReq, const std::string& auth,
             const std::string& label, std::string& reason);
// A program named by a URL (`rakupp https://…`): programUrl says the argument
// is one, fetchProgramUrl gets its text with curl — or says in `why` why not.
bool programUrl(const std::string& arg);
bool fetchProgramUrl(const std::string& url, std::string& src, std::string& why);
// NFC-normalise a UTF-8 string (Raku's NFG storage); ASCII passes through. (Builtins.cpp)
std::string nfcNormalize(std::string in);
// Text decoded from outside — a file, $*IN, a pipe — is NFC, as Rakudo's
// decoders and our own Buf.decode make it. Whatever composes or reorders is
// U+0300 or above, whose UTF-8 leads with a byte >= 0xCC, so text without one
// (ASCII above all) costs one scan and is left as it is. (NfcJoin.cpp)
void nfcDecodeInPlace(std::string& text);
inline std::string nfcDecoded(std::string text) { nfcDecodeInPlace(text); return text; }
// Is this text NFC — would nfcNormalize leave it as it is? A Str caches the
// answer on its body; nfcKnown(v) is 1/0 for a plain Str, -1 for anything
// else, whose string form has to be checked. (Builtins.cpp)
bool isNfcText(const char* s, size_t n);
inline bool isNfcText(std::string_view s) { return isNfcText(s.data(), s.size()); }
bool cowIsNfc(const CowStr& s);
int nfcKnown(const Value& v);
// `a ~ b`: exactly nfcNormalize(a + b), but when a is NFC the text is
// renormalized only where the two meet, at the cost of b and not of a. aNfc
// and bNfc say what is known of each side: 1 NFC, 0 not, -1 check it here.
std::string nfcConcat(std::string_view a, std::string_view b, int aNfc = -1, int bNfc = -1);
Value nfcConcatStr(const CowStr& a, const CowStr& b);   // …two Strs, into a Str known to be NFC
// dst ~= v, the same way. `chars` is dst's grapheme count, -1 for unknown, and
// is kept up to date across the join; `dstNfc` is what is known of dst (1, 0,
// -1), and is kept too — without one, dst is checked every time.
void nfcAppend(std::string& dst, std::string_view v, long long* chars = nullptr, signed char* dstNfc = nullptr);
// dst ~= v on a Str's own storage: in place wherever appendText would be,
// with the body's grapheme count and NFC flag carried across. And x ~ dst.
void nfcAppendCow(CowStr& dst, const char* v, size_t nv, int vNfc = -1);
inline void nfcAppendCow(CowStr& dst, std::string_view v) { nfcAppendCow(dst, v.data(), v.size()); }
inline void nfcAppendCow(CowStr& dst, const CowStr& v) { nfcAppendCow(dst, v.bytes(), v.size(), cowIsNfc(v) ? 1 : 0); }
void nfcPrependCow(CowStr& dst, const char* x, size_t nx);
// One part of a join or an interpolation onto `out`, which only these build,
// as `~` would join it. Linear in the parts, where normalizing the joined text
// afterwards made `$s = "$s…"` re-read all of $s. `partNfc` as above; an ASCII
// part (most of them: every `"literal"` is interpolated) is NFC and joins as
// it is, so the second form asks value `v` whether it is NFC only otherwise.
void nfcAppendPartSlow(std::string& out, std::string_view part, int partNfc);
inline bool nfcAsciiPart(std::string_view part) {
    for (unsigned char c : part) if (c >= 0x80) return false;
    return true;
}
inline void nfcAppendPart(std::string& out, std::string_view part, int partNfc = -1) {
    if (nfcAsciiPart(part)) out += part;
    else nfcAppendPartSlow(out, part, partNfc);
}
inline void nfcAppendPart(std::string& out, std::string_view part, const Value& v) {
    if (nfcAsciiPart(part)) out += part;
    else nfcAppendPartSlow(out, part, nfcKnown(v));
}

// Split a package-qualified symbol name into the package and the key a Stash
// holds it under. A sigilled symbol has TWO spellings and one slot: `&A::foo`
// (what `our sub foo` publishes, and what `A::<&foo>` parses to) and Rakudo's
// stash key `&foo` under package `A` — the sigil travels with the KEY, never
// with the package. Sigil-less names (`A::B`, `EXPORTHOW::class`) split at the
// last `::` as before. False when the name is not qualified at all.
inline bool splitPkgSymbol(const std::string& nm, std::string& pkg, std::string& key) {
    size_t off = !nm.empty() && (nm[0] == '$' || nm[0] == '@' || nm[0] == '%' || nm[0] == '&') ? 1 : 0;
    size_t sep = nm.rfind("::");
    if (sep == std::string::npos || sep < off) return false;
    pkg = nm.substr(off, sep - off);
    key = nm.substr(0, off) + nm.substr(sep + 2);
    return true;
}

// What `$*RAKU.compiler.version` answers, in Rakudo's YEAR.MONTH scheme: the
// era of the Rakudo this tree is VERIFIED against (the conformance oracle and
// the battery's comparison engine). Bump when the oracle bumps and the gates
// have been re-run against it — never because the calendar advanced: the value
// is a verification claim, not a date. Ecosystem modules gate on it
// (`$*RAKU.compiler.version < v2023.12`), which is why it is not rakupp's own
// release number; that stays visible in .release/.id.
//
// One definition. It used to be spelled twice — kOracleEra in Builtins.cpp and
// a bare "2026.07" literal in Interpreter.cpp's raku-object builder — which is
// exactly the drift a future bump would have tripped over.
inline constexpr const char* kOracleEra = "2026.12";

// The one lock every runtime write to a stream or an open handle's buffer
// takes. Coarse on purpose: output is not a bottleneck, and one lock is far
// easier to reason about than a hierarchy — and than the two bugs it replaces,
// a data race on std::cout's state and a lost-update on a FileHandle's buffer.
// NEVER hold it across a call back into Raku (a user `print` method may print).
std::mutex& rtOutMutex();

// IO::Handle.out-buffer — the byte budget a write handle may hold back before
// it must reach the file (0 = none, write through). $*OUT and $*ERR have no
// persistent container of their own (every read of the dynamic synthesizes a
// fresh handle), so THEIR setting lives in a process-wide slot instead, one per
// stream — the same place the std::ostream it controls lives.
long long& rtStdOutBuffer(bool err);
void rtInstallStdoutCounter();     // wrap std::cout once, so $*OUT.tell can count on a pipe (Builtins.cpp)
long long rtStdoutBytesWritten();  // …and the bytes it has counted
// The block a FILE handle holds back when nobody said otherwise. The standard
// handles do not use it: they default to 0 (unbuffered), as Rakudo's do — see
// rtStdOutBuffer. A file handle keeps a block because rakupp has no persistent
// fd behind one, so writing through would cost an open/write/close per print.
inline constexpr long long kDefaultOutBuffer = 8192;
// Rakudo's coercion for the setter: False means none, True means "the default
// size", and anything else is the size itself. Negative sizes clamp to 0.
long long outBufferSize(const Value& v);

// The eight containers below are empty in the overwhelming majority of scopes —
// they exist for `is rw` write-through, `temp`/`let` restoration, `is default`
// and `is dynamic`. An Env is built for every routine call AND every block, so
// constructing and destroying eight containers per scope is pure overhead for
// the ordinary case. They live behind one lazily-allocated pointer instead.
// Split a search-path environment variable (RAKULIB) into directories. BOTH ','
// and ':' separate; a ':' right after a lone leading drive letter is part of the
// path (`C:\proj\lib`), not a separator. Shared so the PARSER's copy of the
// search path — which is what finds a `use`d module's operator declarations
// while the importing file is still being parsed — cannot drift from the
// interpreter's. It did: the interpreter learned ',' and the parser did not, so
// `RAKULIB=a,b` silently stopped importing operators.
std::vector<std::string> splitSearchPath(const std::string& spec);

// Modules EMBEDDED in a compiled binary. `--exe`/`--aot` resolve the `use` graph
// at build time and register each module's serialized AST here before the
// program runs; loadModule consults this before it looks at the disk, so the
// binary carries its dependencies and needs neither their sources nor a warm
// precomp cache to start. Registration is additive and happens once, at startup.
void rakuppRegisterModule(const std::string& name, const char* blob, size_t blobLen,
                          const std::string& finish);

// A module's DISTRIBUTION travels with it (MODULES-PLAN B3). The AST alone was
// not enough: `%?RESOURCES` and `$?DISTRIBUTION` are bound from the dist a
// module was loaded from, and an embedded module is loaded from no dist at all,
// so both arrived EMPTY in every compiled binary — `%?RESOURCES<x>` answered
// Any and the program died with "No such method 'slurp' for invocant of type
// 'Any'", a message that never mentions resources. The build side reads the
// dist's META6 and the resource files themselves; these carry them in.
//
// Resources are materialized to real FILES at run time rather than served from
// memory, because `is native(%?RESOURCES<libraries/x>)` hands the value to
// dlopen — an in-memory blob could never satisfy that.
void rakuppRegisterModuleDist(const std::string& module, const std::string& distKey);
// An embedded module's export tags, as scanExportTags read them from its source
// at compile time (the binary carries no source): X::Import::NoSuchTag needs them.
void rakuppRegisterModuleTags(const std::string& module, const std::string& spaceSeparated);
// …and that it is a slang (rakuppIsSlangSource), which the binary cannot read without the source either
void rakuppRegisterSlangModule(const std::string& module);
std::optional<std::set<std::string>> scanExportTags(const std::string& src);   // (InterpreterModules.cpp)
void rakuppRegisterDistResource(const std::string& distKey, const std::string& key,
                                const std::string& rel, const char* bytes, size_t len);
void rakuppRegisterDistMeta(const std::string& distKey, const char* meta, size_t len);

// One resource file of a distribution, ready to embed. `key` is the name the
// module asks for (`%?RESOURCES<key>`); `rel` is the path under `resources/`
// that actually holds it, which differs for the `libraries/` form — META6 says
// `libraries/sha1` and the file is `libraries/libsha1.dylib`. Keeping both means
// the materialized file wears the name the platform expects.
struct BundledResource { std::string key, rel, bytes; };

// One module resolved and parsed ahead of time, ready to embed. `distKey`
// identifies the distribution it came from; `resources` and `distMeta` are
// filled on the FIRST module of each distribution only, so a dist that provides
// twelve modules still carries one copy of its resources.
struct BundledModule {
    std::string name, blob, finish, src;
    std::string distKey, distMeta;
    std::vector<BundledResource> resources;
    // Carried for a builtin's rare fallback rather than `use`d by the program
    // (JSON::Native::Raku behind the json codecs): it travels as its AST, and
    // the compile modes leave its routines interpreted — natively compiled,
    // that one module is 333 KB of binary for calls almost no program makes.
    bool interpretOnly = false;
};

// Resolve `prog`'s TRANSITIVE `use` graph against `searchPath` and return each
// module's serialized AST, dependencies first. Used by --exe/--aot to make a
// binary self-sufficient: it carries its modules and needs neither their sources
// nor a warm precomp cache on the machine that runs it.
//
// A module that cannot be found, parsed, or serialized is simply left out rather
// than failing the build — the binary falls back to loading it from disk, which
// is also what has to happen for anything only a running program can name
// (`require ::($x)`, a computed `use lib`). Pragmas are skipped.
//
// `exportsOut`, when given, collects the `is export` sub names of every module
// in the graph — including ones left out of the returned table. Codegen needs
// them: a compiled call is resolved by name at compile time, so it has to know
// which names a module is about to take over (see collectExportedSubNames).
//
// `evalUses`: the modules a literal `EVAL 'use M'` names travel too, when they
// are found. Not for the JS backend, nor for a graph made only to list names.
//
// `engineAnsweredOut`, when given, collects the modules left to the ENGINE
// (Data::Native and its siblings): neither embedded nor skipped, because the
// binary answers them from its own builtins. The --slim scan reads it to tell
// them from a module that will be loaded from disk (issue #166).
//
// A module the graph could NOT embed, and why — the compile modes report
// these (MODULES-PLAN B1) and --standalone turns them into build errors (B2).
// `name` is "<dynamic require>" for a runtime-computed `require ::($n)`,
// whose target cannot be known at compile time.
struct ModuleSkip {
    std::string name;
    std::string reason;
};

void collectEvalUseNames(const Program&, const std::vector<std::string>& searchPath, std::vector<std::string>& out);   // EvalUses.cpp
std::vector<BundledModule> collectModuleGraph(const Program& prog,
                                              const std::vector<std::string>& searchPath,
                                              std::set<std::string>* exportsOut = nullptr,
                                              std::vector<ModuleSkip>* skipsOut = nullptr,
                                              std::set<std::string>* nativeLibsOut = nullptr,
                                              std::set<std::string>* usedOut = nullptr,
                                              std::set<std::string>* engineAnsweredOut = nullptr,
                                              bool evalUses = true);

// The `is export` sub names declared by `stmts` (recursing into braced
// module/package bodies). This is the scan that decides whether a module sub may
// shadow a built-in for its importer: an exported one wins, a plain one stays
// module-private. loadModule uses it to publish, codegen to emit the call.
void collectExportedSubNames(const std::vector<StmtPtr>& stmts, std::set<std::string>& out);

// Whether a variable name may be used with no `my` behind it: the twigil forms
// ($*dyn $?FILE $.attr $!attr $^ph $:named), $_ $/ $! $0…, @_ %_, $a/$b, every
// `&`-sigil name, and anything package-qualified. This is the predicate the
// interpreter's X::Undeclared check consults, exported so DeclCheck's
// before-the-run pass exempts exactly the same set (Interpreter.cpp).
bool isSpecialVar(const std::string& n);

// The two independent caching switches, both OFF unless turned on. `modules`
// caches the parse of every module a program `use`s; `files` caches the main
// program's own parse. Persisted in the config file (precompConfigPath), which
// `precompSetSetting` rewrites a key at a time; RAKUPP_PRECOMP_MODULES /
// RAKUPP_PRECOMP_FILES override for one invocation, RAKUPP_NO_PRECOMP=1 forces
// both off. The *Source functions say where the answer came from, for reporting.
bool precompModulesOn();
bool precompFilesOn();
std::string precompModulesSource();
std::string precompFilesSource();
std::string precompConfigPath();
bool precompSetSetting(const std::string& key, bool on);
// `rakupp --rat-roundtrip=on` (config key rat-roundtrip, RAKUPP_RAT_ROUNDTRIP
// for one run): Num.Rat's default epsilon becomes 0 rather than Rakudo's 1e-6.
bool ratRoundtripEnabled();

// Where the precompiled-AST cache lives (see loadModule), "" when disabled.
std::string precompCacheDir();

// The same cache, for the MAIN program — Python never caches __main__, but our
// entries live in a central content-validated directory rather than beside the
// source, so the objection does not apply and a big script gets the same saving
// its modules do. `searchPath` is folded into the key because it decides which
// file a `use` resolves to for operator scanning: the same source under a
// different -I can legitimately parse differently.
// Both are no-ops (false / nothing stored) when the cache is disabled or the
// source has no file behind it, as with -e.
bool precompLoadProgram(const std::string& srcPath, const std::string& src,
                        const std::vector<std::string>& searchPath,
                        Program& out, std::string& finishOut);
void precompStoreProgram(const std::string& srcPath, const std::string& src,
                         const std::vector<std::string>& searchPath,
                         const Program& prog, const std::string& finish,
                         const std::vector<std::pair<std::string, std::string>>& deps);
// Every cached entry: the SOURCE it was built from, its size on disk, and
// whether this rakupp can still use it (a build from another rakupp, or one
// whose source has since changed, is listed as stale). Sorted by source.
// `orphan` = the source file is gone, so this entry can never be reused OR
// rewritten; it is the only cache state that is pure garbage rather than a
// miss waiting to happen.
struct PrecompEntry { std::string source; unsigned long long bytes; bool usable; bool orphan; };
std::vector<PrecompEntry> precompCacheList();

// Delete every cached entry. Returns how many files went and how many bytes they
// held. Always safe: entries are derived data, rebuilt on the next run.
std::pair<size_t, unsigned long long> precompCacheClear();

struct EnvExtras {
    // `given @a` / `with @a`: `$_` IS the Array (or the Hash, `given %h`), not
    // a Scalar holding it, so a store to the topic fills it (`with @a { .=uc }`,
    // inplace.t)
    bool topicBindsArray = false;
    // `$_ := EXPR` was run where this scope's own `$_` is a loop's or a
    // `given`'s topic: the topic no longer stands for the element or the
    // variable it was taken from. What goes back to that is what the topic
    // held when it was rebound (topicBefore), not what it holds after.
    bool topicRebound = false;
    Value topicBefore;
    // A ROUTINE scope's own routine, when a block made in it mentions
    // `&?ROUTINE` or `samewith` and may run after it returns or on another
    // thread (recordLexicalRoutine / lexicalRoutineVal)
    Value lexRoutine;
    // The class whose code this scope's `self` was bound for, when its chain
    // declares an attribute name twice (Interpreter::noteSelfOwner)
    std::string selfOwner;
    // rw-param write-through: paramName → (caller's argument expr, caller env).
    // An assignment to the param writes through the caller's lvalue IMMEDIATELY
    // (so the caller sees it mid-call); rwSynced records the last value pushed
    // through, letting the copy-out backstop skip unchanged/already-synced params
    // (a late copy-out would re-apply stale values after the callee's own edits).
    std::map<std::string, std::pair<Expr*, std::shared_ptr<Env>>> rwLinks;
    std::map<std::string, Value> rwSynced;
    // The ORIGINAL container behind a CHAIN of `is rw` parameters. `outer($x is
    // rw)` handing $x on to `inner($y is rw)` links $y ONE hop, to outer's `$x`
    // (rwLinks), and here to whatever `$x` itself was bound to — resolved once,
    // at bind time, from the owning frame's own entry. Present only when the two
    // differ. A write goes to both: the hop keeps the intermediate frame reading
    // fresh values while it is live (`c2($ip); $ip++` must see c2's increment),
    // the root reaches the caller once the frames have returned (a closure over
    // the parameter, IO::Capture::Simple's captured `$*OUT`).
    std::map<std::string, std::pair<Expr*, std::shared_ptr<Env>>> rwRoots;
    // hyper element write-through: paramName → the caller's container slot
    // directly (no expr to re-evaluate); rwDead marks a raw/rw param bound to
    // an immutable (literal) — assigning it dies like Rakudo's X::Assignment::RO.
    std::map<std::string, Value*> rwDirect;
    std::set<std::string> rwDead;
    // rw/raw parameters bound straight to the caller's CELL (Value::isCell):
    // the parameter and the argument are one container, so there is no link to
    // write through and nothing to copy out on return.
    std::set<std::string> rwCelled;
    // …and the caller's variable such a parameter IS, for the messages that
    // name a container: `sub f($x is rw) { "$x" }; f($v)` warns about `$v`
    std::map<std::string, std::string> rwOrigin;
    // …and the caller's element slots given a container for this call, so a
    // parameter could bind one (FlatRw: `f(|@a)`): made plain again on return
    std::vector<std::function<void()>> rwUnflatten;
    std::vector<std::function<void()>> tempRestores; // `temp $x` value restorations, run when this scope leaves
    std::vector<std::function<void()>> letRestores;  // `let $x` restorations, run ONLY on unsuccessful (exception) exit
    // container reset values: `is default(v)` stores v; a typed `my Int $x`
    // stores (Int). `$x = Nil` and .VAR.default read it. Empty for most scopes.
    std::map<std::string, Value> varDefault;
    // …of those, the ones whose default is a TYPE OBJECT given by `is default`
    // on an UNTYPED variable: a reset value, not a constraint
    // (`my $a is default(Int) = "foo"` lives — advent2013-day20.t)
    std::set<std::string> varDefaultUntyped;
    // …and the declared TYPE of a typed scalar whose `is default(v)` took its
    // varDefault entry: `my Int $x is default(5); $x = "s"` still refuses
    std::map<std::string, Value> varDefaultType;
    // Variables declared with a COERCION type (`my Int() $x`). The declaration
    // site carries it on the VarExpr, but a later `$x = "7"` is a different
    // VarExpr with nothing on it, so the coercion has to live with the variable
    // or the assignment type-check refuses what the declaration would have
    // converted. Git::Blame::File's porcelain walk turns on exactly that.
    std::map<std::string, std::string> varCoerce;
    std::set<std::string> varDynamic;   // names declared `is dynamic` in this scope
    std::map<std::string, char> varSmiley; // `my Int:D $x` — 'D' / 'U': what assignments must satisfy
    std::map<std::string, const struct Expr*> varWhere; // `my $x where Int|Num` — checked on every assignment
    std::map<std::string, Value> keptAliases;   // a typed variable's alias Proxy (scalarAliasOf), while it holds that cell
    std::set<std::string> varConstant;  // `$`-sigiled constants: a VALUE, not a container (`for $c` iterates)
    // the type whose body this scope is: a class body, or the scope a role's
    // methods were re-closed in for one parameterization (weak: the type's
    // methods close over this scope)
    std::weak_ptr<ClassInfo> pkgType;
    // a package body's own prefix (`C::`, `Outer::Inner::`): the package an
    // `our` in a routine closed over this scope belongs to, wherever it is
    // called from (Interpreter::ourPkgPrefix)
    std::string pkgPrefix;
    // `$x := <value>`: these `$` names hold a VALUE bound straight in, not a
    // container of their own — `=:=` between two of them compares the values
    std::set<std::string> varValueBound;
    // A `state` frame's names made BEFORE the block's first run (a phaser taken
    // out with callable_for_phaser can run first, and Rakudo's pad has them
    // from compile time): the first `state $s = 0` still initialises them.
    std::set<std::string> statePreseeded;
    // What a `use` standing in this scope brought in (Interpreter::importSymbol):
    // the scope's own to read, and never a module's to publish on
    std::set<std::string> imported;
};

// The hash and the key compare of a scope's variable map (and of a pad
// layout's name table, which every plain parameter's bind consults). A variable name is
// short — `$_`, `$i`, `@items` — and the standard ones spend more on being
// general than on the name: std::hash<std::string> runs the out-of-line
// murmur loop and the compare calls memcmp through a stub, and a loop body
// that reads `$_` paid both on every iteration (~6% of loopsum). These read
// a name of up to 16 bytes as two overlapping words, with no call at all.
namespace varname {
inline uint64_t load32(const char* p) { uint32_t w; std::memcpy(&w, p, 4); return w; }
inline uint64_t load64(const char* p) { uint64_t w; std::memcpy(&w, p, 8); return w; }
}
struct VarNameHash {
    size_t operator()(const std::string& s) const noexcept {
        const char* p = s.data();
        const size_t n = s.size();
        uint64_t a, b;
        if (n >= 8)      { a = varname::load64(p); b = varname::load64(p + n - 8); }
        else if (n >= 4) { a = varname::load32(p); b = varname::load32(p + n - 4); }
        else if (n > 0)  { a = (uint64_t)(unsigned char)p[0] << 16 | (uint64_t)(unsigned char)p[n >> 1] << 8 |
                               (unsigned char)p[n - 1]; b = 0; }
        else             { a = b = 0; }
        // a name longer than 16 bytes has a middle the two words above do not
        // cover: fold it in, 8 bytes at a time
        if (n > 16)
            for (size_t i = 8; i + 8 < n; i += 8) a ^= varname::load64(p + i) * 0x9E3779B97F4A7C15ull;
        uint64_t h = (a * 0x9E3779B97F4A7C15ull) ^ ((b ^ n) * 0xC2B2AE3D27D4EB4Full);
        h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 32;
        return (size_t)h;
    }
};
struct VarNameEq {
    bool operator()(const std::string& x, const std::string& y) const noexcept {
        const size_t n = x.size();
        if (n != y.size()) return false;
        const char* p = x.data(); const char* q = y.data();
        if (n >= 8 && n <= 16)
            return varname::load64(p) == varname::load64(q) && varname::load64(p + n - 8) == varname::load64(q + n - 8);
        if (n >= 4 && n < 8)
            return varname::load32(p) == varname::load32(q) && varname::load32(p + n - 4) == varname::load32(q + n - 4);
        if (n < 4) {
            for (size_t i = 0; i < n; i++) if (p[i] != q[i]) return false;
            return true;
        }
        return std::memcmp(p, q, n) == 0;
    }
};
// The nodes (120 bytes: the name and the Value) and the small bucket arrays
// come from the thread's slab (SlabPool.h), not malloc: a name defined on
// every call — a bare block's `$_` when the block may write it, and every
// block's before 2026-12-14 (one that only reads its topic has a pad slot for
// it now: resolvePads) — took a malloc and a free per call, a fifth of a
// `.map({ $_ * 2 })` element's time (system free reads the clock).
using VarMap = std::unordered_map<std::string, Value, VarNameHash, VarNameEq,
                                  SlabAlloc<std::pair<const std::string, Value>>>;

// The `$*x` lookup memo (DynStack, findDynamicSlot) answers a read from deep in
// a call chain without walking it again — valid only while nothing the walk
// passed could now answer the name earlier. g_dynEpoch is what such a change
// bumps; a memo filled at an older epoch is ignored. Only a scope the walk has
// actually passed is marked (EnvVars::walked), so a `:my $*x` in a fresh
// frame (every rule of a grammar) leaves the memos alone.
extern std::atomic<uint64_t> g_dynEpoch;
inline void bumpDynEpoch() { g_dynEpoch.fetch_add(1, std::memory_order_acq_rel); }
inline bool isDynName(const std::string& n) { return n.size() > 1 && n[1] == '*'; }

// Two lookups that can be skipped while NOTHING has bound a certain name, and
// the flags that say whether something has. Every way a name enters a scope
// goes through EnvVars' inserts or PadLayout::add, and both call
// noteNameBound — so while a flag is clear, Env::find cannot answer that name
// in any scope, and walking the chain to ask is wasted.
//
// g_coreEnumNameBound: some scope bound a name a CORE enum member answers to
// (coreEnumValue) — `constant Less = 42`, `my \Same`, a user `enum <More>`, an
// import. Until one has, a bare `Less` is Order::Less, and its NameTerm
// answers without the scope walk it otherwise made on every mention.
//
// g_boundInfixMask: which `&infix:<op>` spellings some scope bound, as a
// 64-bit filter over lexShadowSlot, its hits confirmed against the spellings
// recorded, as g_lexShadowMask's are (`tops` shares `>`'s bit). An enum or
// object operand asks its scope for a user `&infix:<op>` before the built-in
// operator gets it; with the spelling unrecorded there is none. (It is the
// wider of the two filters: g_lexShadowMask records only ANONYMOUS bindings.)
//
// Never cleared: a program that binds such a name once keeps the walk.
extern std::atomic<bool> g_coreEnumNameBound;
extern std::atomic<bool> g_soNotBound;   // …and whether one bound `&so` or `&not` (soNotLane)
// …and g_boundTypeMask: which core type names some scope bound, alone or
// after `&` (`my \WhateverCode`, `sub DateTime`), as the same filter over
// lexShadowSlot, its hits confirmed against the spellings recorded. A bare
// type name no scope has bound, which answered its type object, keeps
// answering it (NameTerm::typeMemo). The setting binds a few (`Cursor`).
extern std::atomic<uint64_t> g_boundTypeMask;
extern std::atomic<uint64_t> g_boundInfixMask;
void noteNameBoundSlow(const std::string& k);
// Every user operator's name bound so far (`&infix:<plus>`), in order; -1: more of them than are listed.
int userOpCount();
const std::string& userOpName(int i);
// A name of 2+ characters starting A–Z (every core enum member's spelling, and since
// GENERALISE-PLAN phase 3b the short setting types too: `Int`, `Str`, `Mu`;
// qualified or not, is one) or `&i` (`&infix:<…>`) goes out of line; a
// sigilled variable stops at one compare, a type capture's `T` at two.
inline void noteNameBound(const std::string& k) {
    const unsigned c = k.empty() ? 0u : (unsigned char)k[0];
    if ((c - 'A' < 26u && k.size() >= 2) ||
        (c == '&' && ((k.size() > 9 && (k[1] == 'i' || k[1] == 'p' || k[1] == 'c')) || k.size() <= 4 || (k.size() >= 5 && (unsigned char)k[1] - 'A' < 26u))))
        noteNameBoundSlow(k);
}

// Env::vars: a VarMap whose every way to ADD a name is seen, so a `$*x`
// appearing in a scope a memoized walk passed invalidates the memos. Removal
// needs nothing — a memo is re-probed where it found the name, and a name
// gone from a scope it skipped cannot make that scope answer.
class EnvVars : private VarMap {
    std::atomic<bool> walked_{false};
    void added(const std::string& k) const {
        if (isDynName(k) && walked_.load(std::memory_order_relaxed)) bumpDynEpoch();
        noteNameBound(k);
    }
    void addedAll() const {
        if (!walked_.load(std::memory_order_relaxed)) return;
        for (auto& kv : *this) if (isDynName(kv.first)) { bumpDynEpoch(); return; }
    }
public:
    using VarMap::iterator;
    using VarMap::const_iterator;
    using VarMap::value_type;
    using VarMap::key_type;
    using VarMap::mapped_type;
    using VarMap::size_type;
    using VarMap::begin;
    using VarMap::end;
    using VarMap::find;
    using VarMap::count;
    using VarMap::size;
    using VarMap::empty;
    using VarMap::erase;
    using VarMap::clear;
    using VarMap::reserve;
    using VarMap::at;
    EnvVars() = default;
    // (walked-ness belongs to the scope, not to its contents: never copied)
    EnvVars(const EnvVars& o) : VarMap(o) {}
    // (no noteNameBound pass here: these names were added to an EnvVars first —
    // the one VarMap source is a grammar's snapshot of a scope's own vars)
    EnvVars& operator=(const EnvVars& o) { VarMap::operator=(o); addedAll(); return *this; }
    EnvVars& operator=(const VarMap& o) { VarMap::operator=(o); addedAll(); return *this; }
    const VarMap& map() const { return *this; }
    Value& operator[](const std::string& k) {
        auto r = VarMap::try_emplace(k);
        if (r.second) added(k);
        return r.first->second;
    }
    template <class... A> std::pair<iterator, bool> emplace(A&&... a) {
        auto r = VarMap::emplace(std::forward<A>(a)...);
        if (r.second) added(r.first->first);
        return r;
    }
    template <class... A> std::pair<iterator, bool> try_emplace(const std::string& k, A&&... a) {
        auto r = VarMap::try_emplace(k, std::forward<A>(a)...);
        if (r.second) added(k);
        return r;
    }
    bool walked() const { return walked_.load(std::memory_order_relaxed); }
    void markWalked() { if (!walked_.load(std::memory_order_relaxed)) walked_.store(true, std::memory_order_relaxed); }
    void resetWalked() { walked_.store(false, std::memory_order_relaxed); }
};

// Env::parent: re-pointing a scope that HAS a parent at a different one may
// put a `$*x` on a walk that a memo skipped, so it bumps g_dynEpoch. Giving a
// fresh scope its first parent, or dropping one, cannot (RAKUPP_DYNCACHE_CHECK
// verifies the memo against a full walk).
struct EnvParent {
    std::shared_ptr<Env> p;
    EnvParent() = default;
    EnvParent(const EnvParent&) = delete;
    EnvParent& operator=(const EnvParent& o) { set(o.p); return *this; }
    EnvParent& operator=(const std::shared_ptr<Env>& n) { set(n); return *this; }
    EnvParent& operator=(std::shared_ptr<Env>&& n) {
        if (p && n && p != n) bumpDynEpoch();
        p = std::move(n);
        return *this;
    }
    EnvParent& operator=(std::nullptr_t) { p.reset(); return *this; }
    void set(const std::shared_ptr<Env>& n) {
        if (p && n && p != n) bumpDynEpoch();
        p = n;
    }
    void reset() { p.reset(); }
    Env* get() const { return p.get(); }
    Env* operator->() const { return p.get(); }
    Env& operator*() const { return *p; }
    explicit operator bool() const { return (bool)p; }
    operator const std::shared_ptr<Env>&() const { return p; }
    const std::shared_ptr<Env>& sp() const { return p; }
    long use_count() const { return p.use_count(); }
};
inline bool operator==(const EnvParent& a, const std::shared_ptr<Env>& b) { return a.p == b; }
inline bool operator!=(const EnvParent& a, const std::shared_ptr<Env>& b) { return a.p != b; }
inline bool operator==(const EnvParent& a, std::nullptr_t) { return !a.p; }
inline bool operator!=(const EnvParent& a, std::nullptr_t) { return (bool)a.p; }

// The pad slot table for one pad OWNER — the main program's mainline, or a
// Callable body (PADS-PLAN.md). Built once per BODY (two Callables sharing a
// body — .assuming wrappers — must agree on slot numbers, because the slot
// annotations live on the shared AST nodes) and shared by every frame that
// body ever runs in. Slot i of a frame's pad holds the variable names[i];
// byName answers the slow-path lookups (EVAL, CALLER::, temp) that reach a
// pad variable through Env::find rather than through an annotated site.
struct PadLayout {
    std::vector<std::string> names;
    // TARG lever A (TARG-PLAN.md): 1 = this slot was declared UNTYPED and
    // unconstrained (or is a param — assignment to a param is not
    // type-enforced today), so the simple-assign lane may store into it
    // without the typed-container ceremony. Parallel to `names`.
    std::vector<uint8_t> simple;
    // Declared `my T $x` and nothing more (no `where`, smiley, default,
    // coercion or trait), T one of five core types: 1 Int, 2 Str, 3 Num,
    // 4 Rat, 5 Bool. The assignment lane may store a plain value of that type
    // there, which no check could refuse (Interpreter::typedStore). 6 is a name
    // that may be a class's, kept in typedName: an instance of it is one too.
    std::vector<uint8_t> typed;
    std::vector<std::string> typedName;   // (as long as the last 6 needs)
    std::unordered_map<std::string, int, VarNameHash, VarNameEq> byName;
    // An inline block's own pad (an `if`/`given`/loop/bare block body that
    // declares plain `my`s), not a routine's or the mainline's. It sits on that
    // block's scope, between a reference and its owner's frame, so the frame
    // lookup steps past it (see padPtrIn); a routine layout ends the walk.
    bool inlineBlock = false;
    // PARALLEL-SCALING-PLAN P1: bit i set = another thread may reach slot i —
    // a closure, a curried `*`, a `hyper for` body, … mentions it, or the
    // owner reaches names at run time (EVAL, a computed symbolic name). Set
    // by resolvePads, under padMu_, before any frame of the body runs, and
    // never cleared. A slot whose bit is clear, and whose frame has not
    // escaped it at run time either (Env::padEscaped), is read and written
    // without the stripe while workers are live (Interpreter::slotPrivate).
    // `sharedWhy` holds the first reason, for RAKUPP_SLOT_TRACE.
    uint64_t sharedMask = 0;
    std::vector<std::string> sharedWhy;
    // a `$*x` among the names: without one, a dynamic lookup passing this
    // frame need not probe its pad (dynInFrame)
    bool holdsDynamic = false;
    // `$_`'s slot, or -1: a bare block's or a loop body's own topic. What
    // binds a topic in a scope for a moment (`~~`) asks here, with no name to
    // hash (Env::localTopic).
    int topicAt = -1;
    void markShared(int s, const std::string& why) {
        if ((sharedMask >> s) & 1) return;
        sharedMask |= (uint64_t)1 << s;
        if (sharedWhy.size() < names.size()) sharedWhy.resize(names.size());
        sharedWhy[s] = why;
    }
    int add(const std::string& n, bool simpleSlot = false, int typedSlot = 0, const std::string& cls = {}) {
        auto it = byName.find(n);
        if (it != byName.end()) {
            // a redeclaration in the same owner keeps the STRICTER verdict
            if (!simpleSlot) simple[it->second] = 0;
            if (typed[it->second] != typedSlot || (typedSlot == 6 && typedName[it->second] != cls)) typed[it->second] = 0;
            return it->second;
        }
        int s = (int)names.size();
        names.push_back(n);
        simple.push_back(simpleSlot ? 1 : 0);
        typed.push_back((uint8_t)typedSlot);
        if (typedSlot == 6) { typedName.resize(s + 1); typedName[s] = cls; }
        byName.emplace(n, s);
        noteNameBound(n);   // (before the slot can ever be live: see g_coreEnumNameBound)
        if (n.size() > 1 && n[1] == '*') holdsDynamic = true;
        if (n.size() == 2 && n[0] == '$' && n[1] == '_') topicAt = s;
        return s;
    }
};

// Which operator SPELLINGS some scope has shadowed with an anonymous
// `&infix:<op>` binding — `my &infix:<cmp> = {…}`, or a parameter named
// `&infix:<cmp>`, which is how BinaryHeap takes a custom comparator. Such a
// binding shadows the built-in operator it spells, but the built-in ran first
// and only a THROW fell through to the lexical lookup, so an override of a
// WORKING built-in never got a turn.
//
// A DECLARED `sub infix:<op>` is deliberately excluded: that is a multi-dispatch
// participant, and the candidate machinery already consults it with a
// no-candidate fallback to the built-in. Routing it through the shadow path
// instead made `12 gcd 18` re-enter Math::NumberTheory's Complex/Rat-only
// `infix:<gcd>` proto until the stack ran out.
//
// A 64-bit BLOOM FILTER over the spelling, not a name set: one relaxed load and
// a bit test per operator, no allocation, and a fetch_or to arm, so a worker
// thread can arm it without a race. It was a plain bool, which meant that once
// ANY program armed it every `+` in that program built a lookup key and walked
// the scope chain — 2.4x on a plain arithmetic loop, and Graph arms it, so Graph
// paid it everywhere.
//
// A false positive was NOT cheap, though: it sends the operator around
// evalBinary's fast shape and walks the scope chain. The hash puts `tops` with
// `>` and `precedes` with `*`, and BinaryHeap 2's role parameter is
// `&infix:<tops>`, so every `>` in such a program paid it. A filter hit is
// therefore confirmed against the exact spellings armed (lexShadowArm records
// them; arming is rare, a hit costs a short scan), and only a confirmed one
// takes the slow path.
extern std::atomic<uint64_t> g_lexShadowMask;
// A plain (non-multi) `sub prefix:<op>` was declared somewhere: it replaces the
// built-in prefix for EVERY operand in its scope (`my sub prefix:<->($x)` then
// `-"fish"`), so evalUnary has to look it up — this keeps that lookup off every
// other program's unary operators.
extern std::atomic<bool> g_userPrefixShadow;
bool userPrefixBound(const std::string& op);   // whether any scope has bound `&prefix:<op>`: while none has, no find of it answers
// `&prefix:<->`: a built-in prefix's name (InterpreterOperators.cpp's kCorePrefixOps)
bool corePrefixName(const std::string& amperName);
inline unsigned lexShadowSlot(const char* p, size_t n) {
    return (unsigned)((p[0] * 31u + p[n - 1] * 7u + n) & 63u);
}
// (g_boundTypeMask: the core type names some scope bound)
bool boundTypeArmed(const char* p, size_t n);   // (Interpreter.cpp)
inline bool typeNameBoundPossible(const std::string& n) {
    const uint64_t m = g_boundTypeMask.load(std::memory_order_acquire);
    return m && !n.empty() && ((m >> lexShadowSlot(n.data(), n.size())) & 1) && boundTypeArmed(n.data(), n.size());
}
extern std::atomic<uint64_t> g_symbolGen;   // (Interpreter.cpp)
inline std::atomic<bool> g_anyWrap{false};   // a .wrap has run (builtinWrapped)
inline bool nameTypeMemoHit(const NameTerm* nt) {
    const uint64_t m = nt->typeMemo;
    return m && m == g_symbolGen.load(std::memory_order_relaxed) + 1 && !typeNameBoundPossible(nt->name);
}
Value typeObjNoted(const NameTerm* nt, const std::string& rn, uint64_t gen);   // …and where it is kept (Interpreter.cpp)
// …and a core type's name with a smiley or type arguments, every one of them a
// core type's or a native's: `Int:D`, `CArray[num64]`. NameTerm::coreType 2 under
// the same generation, answered by coreTerm while nothing took a core type's name.
void coreTermNoted(const NameTerm* nt, uint64_t gen);
Value coreTerm(const NameTerm* nt);
// The one way to arm the filter: sets the spelling's bit and records it.
void lexShadowArm(const char* p, size_t n);
// …for as long as a holder keeps it (Interpreter::reviewUserInfixPending).
void lexShadowArmProvisional(const char* p, size_t n);
void lexShadowRelease(const char* p, size_t n);
// Whether exactly this spelling was armed (Interpreter.cpp).
bool lexShadowArmed(const char* p, size_t n);
inline bool lexShadowPossible(const char* p, size_t n) {
    if (!n) return false;
    uint64_t m = g_lexShadowMask.load(std::memory_order_acquire);
    return m && ((m >> lexShadowSlot(p, n)) & 1) && lexShadowArmed(p, n);
}
inline bool lexShadowPossible(const std::string& op) { return lexShadowPossible(op.data(), op.size()); }
// Whether some scope may hold a `&infix:<op>` for exactly this spelling (see
// g_boundInfixMask): false means Env::find("&infix:<op>") answers null.
bool boundInfixArmed(const char* p, size_t n);
inline bool boundInfixPossible(const std::string& op) {
    const uint64_t m = g_boundInfixMask.load(std::memory_order_acquire);
    return m && !op.empty() && ((m >> lexShadowSlot(op.data(), op.size())) & 1) &&
           boundInfixArmed(op.data(), op.size());
}
// (`×` and `*` are told apart by the name a node was written with, never by
// asking for one when the other finds nothing: see uniOpWritten in Ast.h.)

void hideProgramOperator(const std::string& name);   // (InterpreterModules.cpp)
uint16_t threadTagHere();   // this OS thread's number, from 1 (Interpreter.cpp)
struct Env {
    EnvVars vars;
    EnvParent parent;
    bool routineFrame = false; // a ROUTINE activation ($/ scopes here, like Rakudo's per-routine $/)
    bool staticSeeded = false; // a scope whose first run took its lexicals from a BEGIN-time static env
    // A bare block's scope (`{ … }` as a statement), which `.backtrace.list`
    // reports as a Block frame of its own, starting at btLine; and a callable
    // ACTIVATION's own scope (a sub's, a method's, a pointy block's), where
    // the walk for one frame's blocks stops (see btCaptureNow). In the padding
    // after the two flags above: sizeof(Env) is unchanged.
    bool btBlock = false;
    bool callEnv = false;
    // …and a btBlock that is a block CALLED, not inlined, in Rakudo's frames —
    // a `try`, `do` or `quietly` block run in place (runBlockInPlace): a
    // printed frame of its own, "in block", as the closure it stands in for was.
    bool btCalled = false;
    bool btThunk = false;   // …and one that is a `try EXPR`'s thunk: Rakudo's `code`, not a block
    uint16_t madeBy = 0;    // the thread whose call made this activation (threadTagHere; 0: not said). In the padding too
    int btLine = 0;
    bool ownMagic = false;  // a routine's `$/` and `$!` live here: a compiled one's scope (RtMagicScope), and an
                            // interpreted one's while its parameters bind. In the padding after btLine
    uint64_t routineFrameId = 0; // …and its frame number, what a lexical `return` targets
    // A `strict` pragma ran HERE: 1 = `no strict` (undeclared variables
    // auto-vivify in this scope and the ones inside it), -1 = `use strict`
    // (they do not, whatever the scopes outside say), 0 = neither, ask outwards.
    signed char strictPragma = 0;
    // `use fatal` ran here (1), or `no fatal` (-1): a Failure a call in this
    // scope returns is thrown on the spot (see Interpreter::fatalHere)
    signed char fatalPragma = 0;
    bool unitFrame = false;    // a loaded module's FILE scope: what `UNIT::` names inside it
    bool programRoot = false;  // the main program's top scope (global_, once it runs): an operator
                               // defined here is the program's own (hideProgramOperator)
    bool packageFrame = false; // a class/role/module BODY scope: the home a `no strict`
                               // auto-vivification inside it belongs to (see laxVarRef)
    bool evalFrame = false;    // a user-level EVAL's own scope (evalOwnScope): lexical, so
                               // `my`/`sub` stay inside — but a package-scoped type the
                               // EVAL declares belongs to the scope around it
    bool stateFrame = false;   // a routine's or block's own `state` frame, spliced
                               // between its call scope and the scope it was made in
                               // — no scope of the program's (OUTER:: steps over it)
    bool loopFrame = false;    // a loop-statement `state` frame: plain `my` declares
                               // (e.g. in a while COND) skip past it to the enclosing
                               // scope, so they stay visible after the loop
    // The statements of the block this scope runs, when it is a block's: what
    // the scope DECLARES, all of it, as the compiler would know it — so an EVAL
    // can see a `my` further down that has not run yet (it exists, undefined).
    const void* declStmts = nullptr;   // really `const std::vector<StmtPtr>*`

    // `x()` materialises the extras (use for WRITES); `xr()` returns a shared
    // empty instance when there are none (use for READS, so a lookup never
    // allocates). Checking `ex` directly is fine too where the fast path matters.
    std::unique_ptr<EnvExtras> ex;
    EnvExtras& x() { if (!ex) ex = std::make_unique<EnvExtras>(); return *ex; }
    const EnvExtras& xr() const {
        static const EnvExtras kEmpty;
        return ex ? *ex : kEmpty;
    }

    // The pad (PADS-PLAN.md) — only on pad-owning frames: routine call frames
    // and the mainline global. `pad` is sized once at frame setup and NEVER
    // grows (lvalue() hands out Value* into it — the ValueHash stability
    // contract). A slot answers lookups only after its declaration executed
    // (the padLive bit), which keeps the outer variable visible before an
    // inner `my` of the same name runs. The layout is NOT owned: a frame
    // captured by a closure can outlive the Callable it came from, but never
    // its layout, which lives as long as the program — an owner's in the
    // interpreter's padLayouts_ cache, which resolvePads fills and nothing
    // empties, an inline block's on its Block, in an AST that is kept. A raw
    // pointer keeps Env at 160 bytes with padEscaped below (one more word
    // measured 3% on an interpreted loop) and saves two atomic reference-count
    // updates per call frame.
    const PadLayout* layout = nullptr;
    ValueList pad;
    // ATOMIC, because a frame can be SHARED under RAKUPP_PARALLEL (two start
    // blocks closing over the mainline both reach global_'s layout) and the
    // bit is a PUBLICATION: define() writes the slot's Value first, then
    // release-stores the bit, and readers acquire it — a reader that sees the
    // bit sees the Value. The Linux TSan CI leg caught the plain uint64_t
    // (channel-pipeline/parallel): a |= RMW racing the liveness reads, with
    // the bit set BEFORE the value write on top. Under the GIL the ordering
    // is free; under parallel it is the contract.
    std::atomic<uint64_t> padLive{0};
    // PARALLEL-SCALING-PLAN P2: slots this frame has exposed at run time —
    // promoted to a shared cell, bound rw, linked, handed out by a Proxy or a
    // pseudo-stash. Set on the frame's own thread before the alias can reach
    // another one (relaxed: the owner sees its own write), never cleared while
    // the frame lives; a reused frame starts clean (FramePool::release).
    std::atomic<uint64_t> padEscaped{0};

    // What a scope exit is about to drop, for the cycle collector (Cycle.h):
    // a container the drop leaves held may now be held only by its own group.
    // Only the pad slots whose declaration ran: a pad is sized for its whole
    // owner, and touching every slot of it on every block exit cost a mapped
    // block call ~100 instructions.
    template <class F>
    void forEachLiveSlot(F&& f) {
        for (auto& kv : vars) f(kv.second);
        const size_t n = pad.size();
        if (!n) return;
        for (uint64_t live = padLive.load(std::memory_order_relaxed); live; live &= live - 1) {
            size_t i = (size_t)ctzll(live);
            if (i < n) f(pad[i]);
        }
        for (size_t i = 64; i < n; i++) f(pad[i]);
    }
    // (every death and every reuse of a frame passes here first: --race forgets its slots then)
    void cycleNoteSlots() { if (RAKUPP_RACE_ON()) raceForgetEnv(this); forEachLiveSlot([](const Value& v) { cycleNote(v); }); }
    // …and a scope let go of while a routine made in it keeps it (Cycle.h)
    void cycleNoteKeptSlots() { forEachLiveSlot([](const Value& v) { cycleNoteKept(v); }); }
    ~Env() { cycleNoteSlots(); }
    Env() = default;
    Env(const Env&) = delete;
    Env& operator=(const Env&) = delete;

    // A loop's iteration scope, reused for the next iteration (only when
    // nothing else holds it): drop every binding, keep the buckets and the
    // pad's storage. A block pad's slots go dark again until their `my` runs.
    void clearBindings() {
        cycleNoteSlots();
        vars.clear();
        if (ex) ex->topicRebound = false;
        if (layout) {
            padLive.store(0, std::memory_order_relaxed);
            padEscaped.store(0, std::memory_order_relaxed);
            for (auto& v : pad) v = Value();
        }
        cycleMaybeCollect();
    }
    // clearBindings for a loop scope about to define the same loop variables
    // again: when they are all the map holds, their nodes stay (each value
    // reset) and the next iteration's define reuses them instead of
    // allocating. Anything else in the map, and it is cleared as before.
    void clearBindingsKeeping(const std::string* names, size_t n) {
        cycleNoteSlots();
        bool keep = vars.size() == n;
        for (size_t k = 0; keep && k < n; k++) keep = vars.count(names[k]) == 1;
        if (keep) for (auto& kv : vars) kv.second = Value();
        else vars.clear();
        if (ex) ex->topicRebound = false;   // (the next iteration's topic stands for its element again)
        if (layout) {
            padLive.store(0, std::memory_order_relaxed);
            padEscaped.store(0, std::memory_order_relaxed);
            for (auto& v : pad) v = Value();
        }
        cycleMaybeCollect();
    }
    // Drop one binding from THIS scope (map or pad slot); outer bindings show through again.
    void undefine(const std::string& name) {
        if (!vars.empty()) vars.erase(name);
        if (layout) {
            auto it = layout->byName.find(name);
            if (it != layout->byName.end()) {
                padLive.fetch_and(~((uint64_t)1 << it->second), std::memory_order_release);
                pad[it->second] = Value();
            }
        }
    }
    Value* padFind(const std::string& name) {
        auto it = layout->byName.find(name);
        return it != layout->byName.end() ? padSlotIfLive(it->second) : nullptr;
    }
    // padFind with the layout's index for the name already in hand (-1: the
    // layout has no such name)
    Value* padSlotIfLive(int i) {
        if (i >= 0 && ((padLive.load(std::memory_order_acquire) >> i) & 1)) return &pad[i];
        return nullptr;
    }
    // THIS scope only — map or live pad slot, no parent walk (the declare
    // paths' "already exists in this scope" checks). A shared container
    // (Value::isCell) answers with the Value inside it, as find() does: a
    // read or an assignment through either name reaches the one container.
    Value* local(const std::string& name) {
        Value* p = localRaw(name);
        return p ? p->deref() : nullptr;
    }
    // …and the STORAGE slot itself, cell holder and all: for the binders,
    // which replace or share the container rather than write into it.
    Value* localRaw(const std::string& name) {
        auto it = vars.find(name);
        if (it != vars.end()) return &it->second;
        return layout ? padFind(name) : nullptr;
    }
    // `self` reached by POINTER, not by name. Every attribute access — `$!x`,
    // `@.y`, in every method body — began with find("self"), which hashes the
    // string and probes a map at each level of the chain; Graph's sift-down does
    // about ten of those per call and 38k calls per diameter, which put the env
    // hash table near the top of its profile. define() records the slot when the
    // name is "self", so this walk is a null test per level and no hashing at all.
    Value* selfSlot = nullptr;
    Value* findSelf() {
        for (Env* e = this; e; e = e->parent.get())
            if (e->selfSlot) return e->selfSlot;
        return nullptr;
    }
    // `$/` or `$!` as a read sees it: the routine's own, out to its frame and
    // no further (nullptr: it has none yet, so Nil). What goes on past a frame
    // with no number is what is no routine: a worker's own scope, a regex's.
    Value* findMagical(const std::string& name) {
        for (Env* e = this; e; e = e->parent.get()) {
            if (Value* p = e->local(name)) return p;
            if (e->routineFrameId || e->ownMagic) break;
        }
        return nullptr;
    }
    // A scope a `where` is tried in, or a signature binds in: a match made here stays here
    void holdMagic(uint16_t thread) { ownMagic = true; madeBy = thread; }
    Value* find(const std::string& name) {
        // Map FIRST: a slotted name never lives in the map (define redirects
        // and erases), so this order only costs the rare slow-path lookup of
        // a pad variable a second hash — and spares every builtin/special
        // lookup that walks THROUGH a layout frame from paying one.
        for (Env* e = this; e; e = e->parent.get()) {
            auto it = e->vars.find(name);
            if (it != e->vars.end()) return it->second.deref();
            if (e->layout)
                if (Value* p = e->padFind(name)) return p->deref();
        }
        return nullptr;
    }
    // find() without the cell step (see localRaw), plus the frame that owns it.
    Value* findRaw(const std::string& name, Env** owner = nullptr) {
        for (Env* e = this; e; e = e->parent.get()) {
            auto it = e->vars.find(name);
            if (it != e->vars.end()) { if (owner) *owner = e; return &it->second; }
            if (e->layout)
                if (Value* p = e->padFind(name)) { if (owner) *owner = e; return p; }
        }
        return nullptr;
    }
    // Returns the slot: a caller that needs the address of what it just defined
    // was hashing the name a second time to get it (`define(n, v); &vars[n]`).
    // Layout names land in the pad; the map-twin erase covers a lenient-mode
    // write that happened before the declaration executed.
    Value& define(const std::string& name, Value v) {
        if (RAKUPP_UNLIKELY(programRoot) && name.size() > 4 && name[0] == '&') hideProgramOperator(name);
        // `&infix:<op>` entering a scope arms the filter for THAT spelling, and
        // only for an anonymous binding — see g_lexShadowMask. Gated on the first
        // two characters, so every other define pays two loads.
        if (name.size() > 9 && name[0] == '&' && name[1] == 'i' &&
            name.compare(0, 8, "&infix:<") == 0 && name.back() == '>' &&
            // (a plain, non-multi `sub infix:<×>` shadows the built-in too)
            !(v.t == VT::Code && v.code() && !v.code()->ci().name.empty() &&
              (v.code()->ci().isMultiDispatcher || v.code()->ci().isMultiCandidate || v.code()->ci().isProto)))
            lexShadowArm(name.data() + 8, name.size() - 9);
        // (…and a multi on a BUILT-IN prefix's name, whose candidates evalUnary tries first)
        if (name.size() > 10 && name[0] == '&' && name[1] == 'p' &&
            name.compare(0, 9, "&prefix:<") == 0 &&
            (v.t != VT::Code || !v.code() || (!v.code()->ci().isMultiCandidate && !v.code()->ci().isProto &&
            !v.code()->ci().builtin && (!v.code()->ci().isMultiDispatcher || corePrefixName(name)))))
            g_userPrefixShadow.store(true, std::memory_order_relaxed);
        if (layout) {
            auto it = layout->byName.find(name);
            if (it != layout->byName.end()) {
                // publication order: the Value lands BEFORE the bit that makes
                // it findable, and the map twin is erased after — a concurrent
                // reader sees the old map entry, or the published slot, never
                // a half-made one.
                Value& slotv = pad[it->second];
                slotv = std::move(v);
                if (name.size() == 4 && name[0] == 's' && name == "self") selfSlot = &slotv;
                padLive.fetch_or((uint64_t)1 << it->second, std::memory_order_release);
                if (isDynName(name) && vars.walked()) bumpDynEpoch();   // (see EnvVars)
                if (!vars.empty()) vars.erase(name);
                return slotv;
            }
        }
        Value& slot = vars[name] = std::move(v);
        if (name.size() == 4 && name[0] == 's' && name == "self") selfSlot = &slot;
        return slot;
    }
    // local(), define() and undefine() for `$_`, which `~~` does around every
    // match: the layout says where its slot is (PadLayout::topicAt), so a scope
    // that has a pad for other names is not asked for `$_` by name three times.
    Value* localTopic() {
        if (!vars.empty()) { auto it = vars.find(kTopic()); if (it != vars.end()) return it->second.deref(); }
        Value* p = layout ? padSlotIfLive(layout->topicAt) : nullptr;
        return p ? p->deref() : nullptr;
    }
    void defineTopic(Value v) {
        const int at = layout ? layout->topicAt : -1;
        if (at < 0) { vars[kTopic()] = std::move(v); return; }
        pad[at] = std::move(v);
        padLive.fetch_or((uint64_t)1 << at, std::memory_order_release);
        if (!vars.empty()) vars.erase(kTopic());
    }
    void undefineTopic() {
        if (!vars.empty()) vars.erase(kTopic());
        const int at = layout ? layout->topicAt : -1;
        if (at < 0) return;
        padLive.fetch_and(~((uint64_t)1 << at), std::memory_order_release);
        pad[at] = Value();
    }
    static const std::string& kTopic() { static const std::string k = "$_"; return k; }
    // Iteration that sees BOTH stores — for the introspection walkers
    // (breakSelfClosures, replNames, the __stash__ dump).
    template <typename F>
    void forEachVar(F&& f) {
        for (auto& kv : vars) f(kv.first, *kv.second.deref());
        if (layout) {
            uint64_t live = padLive.load(std::memory_order_acquire);
            for (size_t i = 0; i < pad.size(); i++)
                if ((live >> i) & 1) f(layout->names[i], *pad[i].deref());
        }
    }
};

// `$_` held in a scope for one call made from it (a replacement block's,
// a matcher's), and what the scope had put back after: its own `$_`, in its
// name map or its pad slot, or none, so that the outer one shows again.
struct TopicHold {
    Env& sc; bool had; Value saved;
    TopicHold(Env& sc, const Value& v) : sc(sc) {
        Value* p = sc.local("$_");
        if ((had = p != nullptr)) saved = *p;
        sc.define("$_", v);
    }
    ~TopicHold() {
        if (!had) sc.undefine("$_");
        else if (Value* p = sc.local("$_")) *p = saved;
    }
};

// control-flow signals
// Is this value DEFINED? Nil, Any, a type object — and a Failure, which is a
// Hash tagged "Failure". Exported because the --exe backend emits calls to it:
// codegen used to inline `t==VT::Nil||t==VT::Any||t==VT::Type` with a comment
// claiming Failure was covered, so `fail` under `--exe` did not answer to `//`.
bool rtIsDefined(const Value& v);
// What a `:D` / `:U` smiley and `.DEFINITE` ask: an instance rather than a type
// object. The same as rtIsDefined but for an EMPTY Slip, whose `.defined` is
// False (Rakudo) while it is still an instance — `--> Slip:D` takes `Empty`.
inline bool rtIsDefinite(const Value& v) {
    return rtIsDefined(v) || (v.t == VT::Array && v.s == "Slip" && v.enumType().empty());
}
// Does an ARRAY SLOT exist? All but a hole do (Value::isHole): an undefined value
// that was stored (`@a[0] = $u`, `my @a = 42, Any, 23`) is an element like any other.
inline bool rtSlotExists(const Value& v) { return !v.isHole(); }

// Native extension modules (include/rakupp/rakupp_ext.h): dlopen `path`, check
// its ABI against RAKUPP_EXT_ABI, and hand back the subs it declares. On
// failure the message lands in errOut and the return value is undefined.
// ExtApi.cpp. An extension loads as an ordinary distribution (JSON::Native is
// the reference); the engine answers no module name itself, so a dist's tests
// exercise the code it ships — docs/guide/EXTENSIONS.md. The JSON::Fast fast
// path is separate machinery: wrapJsonFastExports (InterpreterModules.cpp) wraps the
// loaded module's own subs and falls back to them when a call is uncovered.
Value extLoadModule(const std::string& path, std::string& errOut,
                    std::vector<std::pair<std::string, Value>>& subsOut);

// "Cannot modify an immutable Set (Set(1 2))" — ONE sentence and ONE class for
// every immutable-container write. The `:delete` path threw X::Immutable where
// assignment threw X::Assignment::RO, so `CATCH { when X::Assignment::RO }`
// caught one and missed the other. Rakudo uses RO for both.
[[noreturn]] void throwImmutable(const Value& v);

// A hash store handed an odd number of plain items, or a lone Callable. Both
// refusals are Rakudo's, attributes included (sheet HM-01); shared so that the
// list store, `.Hash`/`.Map` and the `hash()` sub all raise the same thing.
// `stored` is how many keys the hash holds when the odd item turns up; Rakudo
// reports twice that plus one as `.found`, whatever the list looked like.
[[noreturn]] void throwHashOddNumber(long long stored, const Value& last);
[[noreturn]] void throwHashCallableStore();

// Dividing by zero yields a FAILURE carrying X::Numeric::DivideByZero — not a
// bare `Failure` type object, which has no exception to detonate and leaves `$!`
// unset. Three verbatim copies of the check inside one `if` block each returned
// the bare type object, and all three hard-coded `infix:<%%>` in the one message
// they did build.
Value divideByZero(const Value& lhs, const char* opName);          // the Failure form
[[noreturn]] void throwDivideByZero(const Value& lhs, const char* opName);
Value divZeroResult(const Value& lhs, const std::string& op);      // whichever the op wants

// The PUBLIC attributes of a class, in the order the default renderer shows them:
// the class's OWN first, then its parents' (Rakudo prints `Q.new(q => 2, p => 1)`
// for `class Q is P`). One walk, because `.gist` and `.raku` of a hookless object
// are the same string and were computing this two different ways.
void collectPubAttrs(ClassInfo* c, std::vector<const ClassAttr*>& out);

// `target` is the routine frame the `return` LEXICALLY belongs to (0 = the
// nearest one): a block passed down into other subs returns from the routine
// that wrote it, not from whichever sub happens to call it.
enum class Named : unsigned char { None, Unknown, Found };   // Interpreter::namedContainer
// The positions of an array a reader walks: `@a[^2]`'s and `@a.head(2)`'s,
// found at once, or grep's, found as the reader asks for the next one, so the
// matcher runs on an element when the walk reaches it, as Rakudo's lazy grep
// does (`for @a.grep({…}) { last }` runs it once). first: the array; second:
// the positions found so far; more: finds one more, empty once all are found.
struct ArrayView {
    PRef<ValueList> first;
    std::vector<size_t> second;
    std::function<bool(ArrayView&)> more;
    bool has(size_t k) { while (k >= second.size() && more) if (!more(*this)) more = nullptr; return k < second.size(); }
    std::vector<size_t>& all() { while (more) if (!more(*this)) more = nullptr; return second; }
};
struct ReturnEx { Value v; uint64_t target = 0; };
// `exit` unwinds without running any block's LEAVE, as Rakudo's does (it runs
// the END phasers and ends): the flag is raised by the exception and dropped
// when the ENDs start (runEnds), and both engines' LEAVE runners ask it
extern std::atomic<bool> g_exitUnwinding;
inline bool rtExitUnwinding() { return g_exitUnwinding.load(std::memory_order_relaxed); }
struct ExitEx { int code = 0; ExitEx(int c = 0) : code(c) { g_exitUnwinding.store(true, std::memory_order_relaxed); } };
// From 6.e, `next $v` / `last $v` supply a value for the iteration they end:
// `(1,2,3).map({ $_ == 2 ?? next(42) !! $_ })` is (1 42 3). hasVal separates
// "supplied Nil" from "supplied nothing"; before 6.e nothing ever sets it.
struct LastEx { std::string label; Value val; bool hasVal = false; };
struct NextEx { std::string label; Value val; bool hasVal = false; };
struct RedoEx { std::string label; };
struct DoneEx {}; // `done` control flow: exits the enclosing whenever block / supply body / react body
struct BreakGivenEx { Value v; bool hasVal = false; }; // `when`/`succeed` exits the enclosing given/loop, carrying its value
struct LeaveEx { Value v; bool hasVal = false; };       // `leave` exits the enclosing block (loop bodies skip NEXT)
struct ResumeEx {}; // `.resume` inside a CATCH — resume execution after the throw point
// A CONTROL phaser HANDLED a warning (a `when`/`default` matched) and did not
// `.resume`: the block that declared the phaser is left, as a CATCH leaves it.
// Thrown by runControlWarn; the block executor whose CONTROL this is returns.
struct ControlHandledEx { Block* handler; };
struct StopGatherEx {}; // a lazy gather has produced enough — unwind the (possibly infinite) block
// A BUILD or TWEAK answered a Failure: the construction ends and `.new` / `.bless`
// answers that Failure (Rakudo) — thrown from the hook runner, caught in methodCall
struct BuildFailureEx { Value failure; };
struct ProceedEx {};    // `proceed` leaves a `when` block but keeps matching later ones
// ONE frame of a throw-time call chain: the routine that was running and the
// line executing in that activation (the innermost's current line; an outer
// one's call-site line). `code` is null for the mainline frame. It is an
// OWNING pointer, not the borrowed `const Value*` that ExecContext::callFrames
// holds, because the record has to outlive the C++ unwind that destroys the
// live stack — CFGuard pops callFrames on the way out, so by the time any
// `catch` runs there is nothing left to walk.
// kind 0 is an activation (a routine, a pointy block, the mainline) and the
// only kind the printed backtrace shows; 1 is a bare block inside the
// activation after it, 2 and 3 the setting's `throw` and `die` (Rakudo lists
// them with is-setting) — all three reach `.backtrace.list` only.
struct BtFrame { PRef<Callable> code; int line = 0; unsigned char kind = 0; };

// A captured chain plus the file its routine-less frames belong to, in ONE
// shared allocation. Failures are made in bulk — every failed coercion is one —
// so the record is what they carry, in the Value's own spare handle rather than
// as an extra map entry (measured: the entry alone cost ~6% of making a
// Failure). `originFile` is empty when it is simply the program being run.
struct BtRecord { std::vector<BtFrame> frames; std::string originFile; };
// The live call chain, captured as a RakuError captures it — for a position an
// error may be reported against later (a `react` block: see B["react"]).
std::shared_ptr<BtRecord> btCaptureHere();
// Set by `die` (2: die, then throw) and `.throw` (1) just before they raise:
// the capture that raising makes lists that many setting frames first, and
// clears it. Zero everywhere else.
RAKUPP_CONSTINIT extern thread_local int g_btSettingFrames;

// A Failure hash that REMEMBERS where it was made. A Failure is created in one
// place and detonates in another, often far away, and until it carries the
// first position the error can only report the second — which is the line that
// merely USED the value. (Rakudo prints both, under "Actually thrown at:".)
Value rakuppNewFailure();
bool isEnumTypeObject(const Value& v);   // an enum's type object (InterpreterCalls.cpp)

// The interpreter's Raku-level throw. Constructing one CAPTURES the live call
// chain (issue #67): every `throw RakuError{payload, message}` in the tree —
// `die`, and some 320 sites in the builtins — records where it happened, at
// the cost of one refcount increment per frame and NOTHING on the path that
// does not throw. The frames reach user code as `$!.backtrace` and the
// uncaught-error printer (Interpreter::exceptionFor attaches them).
struct CatchOutcome;
struct SupplyTapCtx;
struct RakuError {
    Value payload; std::string message;
    std::shared_ptr<BtRecord> bt;                 // innermost first; null = not captured
    // A SECOND position some errors have, printed under a label of its own:
    // a `fail` is created in one place and detonates in another, and a `start`
    // block dies in a worker that some later `await` reports. `frames` is
    // always where the error came FROM; alt is the other end.
    std::shared_ptr<BtRecord> altBt;
    std::string altLabel;
    // Where the error stands with the CATCH handlers of the context `dispCtx`
    // (ExecContext::ctxId; another context's marks mean nothing here): every
    // handler whose serial is `seenTo` or above has run for it, and `takenBy`
    // is the one that handled it — run before the blocks in between were left,
    // which is when Rakudo runs a handler (see dispatchBeforeUnwind).
    // `outcome` is how that handler left, for its own block to act on.
    uint64_t dispCtx = 0, seenTo = ~uint64_t(0), takenBy = 0;
    std::shared_ptr<CatchOutcome> outcome;
    // The supply activation whose `emit` this came out of: its TAPPER's
    // callback died. That supply does not quit for it — the error goes on to
    // whoever delivered the value, as in Rakudo (see the emit builtin).
    const SupplyTapCtx* fromTapperOf = nullptr;
    RakuError() = default;
    RakuError(Value p, std::string m);            // captures (defined in InterpreterBinding.cpp)
    // …and the form that does NOT: a RakuError built only to be converted
    // (failureException -> exceptionFor) never becomes a throw, so walking the
    // stack for it would be pure waste.
    struct NoCapture {};
    RakuError(Value p, std::string m, NoCapture)
        : payload(std::move(p)), message(std::move(m)) {}
};
// "No candidate took these arguments", in either shape it is raised: a bare
// type, or an instance carrying `.dispatcher` and `.capture`. The callers that
// fall back to a built-in on it ask here.
inline bool isMultiNoMatch(const RakuError& e) {
    return (e.payload.t == VT::Type ? e.payload.s.copyText() : e.payload.typeName()) == "X::Multi::NoMatch";
}

// The `self` of a rule's code, and of a grammar method reached through a
// `<.method>` subrule call (#64, #317): a Match positioned where the rule or
// the method was called — `.pos`, `.target`, `.orig` — that also answers the
// grammar's rules and methods as method calls. `call` is the engine's re-entry
// point and lives only as long as the code it was made for; afterwards a rule
// called on the cursor is a subparse of its own at that position.
struct GrammarCursor {
    ClassInfo* grammar = nullptr;
    // The re-entry point sits in a slot SHARED by every Match this cursor
    // hands out (`self.b` returns a cursor too), and the hook empties the one
    // slot when the call ends — so a Match the method kept cannot reach a
    // matcher that has since returned.
    std::shared_ptr<RxCursorCall*> live;
    RxCursorCall* call() const { return live ? *live : nullptr; }
    std::shared_ptr<std::string> input; // the whole subject, shared with `.orig`
    std::string rule;                   // the rule this cursor is the match OF (empty: the bare cursor)
};
// X::Feature::NotBuilt from a SLIM stub (FeatureGate.cpp). Its own C++ type so
// the LENIENT catch sites — regex code-block parse/exec, the regex ctor —
// can rethrow exactly this and keep swallowing ordinary errors: "this binary
// lacks the feature" must never degrade into a silent no-op or no-match.
struct FeatureNotBuilt : RakuError {};
// An exception on its way out of a block, handed to the block that ran it
// rather than raised (see execBlock's `handOff`). `raised` is the C++
// exception it arrived as, when it was one: propagating it further rethrows
// that very object, so a FeatureNotBuilt stays one.
struct HandedError {
    RakuError err;
    std::exception_ptr raised;
};
// How a CATCH that ran ahead of the unwinding (dispatchBeforeUnwind) left: its
// block, reached later, finishes what the handler started as though it had
// run there. `resume` is a `.resume` nobody nearer could carry on from; `ctl`
// a control exception the handler raised (`next` behind a call, `return`…);
// `loopCtl`/`returning` the cooperative ones it set.
struct CatchOutcome {
    bool resume = false;
    std::exception_ptr ctl;
    int loopCtl = 0;
    bool returning = false;
    Value returnV;
};
// Thrown at an interpreter safe point to unwind a background worker thread whose
// result is no longer wanted (the mainline has finished). NOT a Raku-visible
// exception — user CATCH handles RakuError, never this.
struct WorkerAbortEx {};
RAKUPP_CONSTINIT extern thread_local bool t_holdsGil;     // this thread holds gil_ (parallel-mode event workers serialize on it)
extern thread_local Value t_threadSelf;   // the Thread instance running this worker (empty on main)
// What every loop iteration asks of its thread (safePoint, gatherProbePoint),
// in ONE thread_local: each thread_local a function names is a call on macOS,
// so the four as separate variables cost a loop body up to four calls where
// one struct costs one.
struct LoopPoll {
    bool isWorker = false;       // true only on `start`/async worker threads
    unsigned safePtCtr = 0;      // loop iterations since this worker last yielded the GIL
    // Loop iterations since the running gather probe last read the clock. The
    // probe's budget is checked once per N of them (see gatherProbePoint);
    // approximate is fine, so one counter for all loops on the thread.
    unsigned gatherTickCtr = 0;
    // …and the deadline itself, mirrored out of tctx().gatherDeadlines.back() (0
    // when no gather on this thread is probing). The mirror is what the
    // per-iteration check reads: when the context was a thread_local of
    // NON-TRIVIAL type, every access to it carried an initialization check, and
    // putting one at the top of runLoopBody cost ~3% on loopsum. pushGatherFrame / popGatherFrame
    // (and saveCtx/loadCtx, which move the stack between threads' parked
    // contexts) are the only writers, so it cannot drift from the stack.
    long long gatherDeadline = 0;
    // How many loop BODIES are running on this thread (runLoopBody): a `last`
    // inside `lives-ok { … }` escapes to such a loop instead of failing the
    // test. Here, not a thread_local of its own, because runLoopBody counts it
    // up and down every iteration: as a separate non-constinit thread_local
    // each touch was a call to its TLS wrapper.
    int loopNest = 0;
    // How many matched `when`/`default` bodies are running on this thread:
    // `proceed` is theirs, and with none (and no CONTROL) it is the
    // X::ControlFlow Rakudo throws where it runs, which a `try` catches
    int whenNest = 0;
    // How many blocks that take a `succeed` are running on this thread: a
    // block with a `when` or `default` of its own, whatever kind of block it is
    // (a `given`'s, a loop's, a routine's, an `if`'s, the mainline). With none,
    // `succeed` is the X::ControlFlow Rakudo throws where it runs (throwSucceed).
    int succeedNest = 0;
    // The body a loop is running, whose FIRST the loop drives itself, so its
    // execBlock must not run it again. Only THAT body: a block nested in it,
    // or one it calls, is not the loop's and keeps its own FIRST. Set and
    // restored by runLoopBody each iteration, so it rides in the same struct.
    const std::vector<StmtPtr>* firstBody = nullptr;
};
struct ExecContext;
// …and LoopPoll shares its thread_local with the pointer through which
// Interpreter::tctx() reaches the thread's ExecContext: runLoopBody names
// both every iteration, and on Darwin each thread_local a function names is
// its own _tlv_get_addr call.
struct ThreadHot {
    LoopPoll poll;
    ExecContext* ctx = nullptr;   // see Interpreter::tctx()
    RaceThread* race = nullptr;   // the race detector's record of this thread (RaceDetector.cpp)
    // where a compiled routine's frame is refused on the stack this thread is
    // on (rtStackGuard): all ones until learned, and again after a switch to
    // another stack (a gather's coroutine)
    std::uintptr_t stackFloor = UINTPTR_MAX;
};
RAKUPP_CONSTINIT extern thread_local ThreadHot t_hot;
// A block that a `succeed` ends (one with a `when` of its own) running, for as
// long as this lives: a routine's body, or a compiled `given` (Codegen's
// succeedHomeOpen). With none, `succeed` is X::ControlFlow (throwSucceed).
struct SucceedHome {
    bool on;
    explicit SucceedHome(bool o) : on(o) { if (on) t_hot.poll.succeedNest++; }
    ~SucceedHome() { if (on) t_hot.poll.succeedNest--; }
    SucceedHome(const SucceedHome&) = delete;
    SucceedHome& operator=(const SucceedHome&) = delete;
};
// Workers parked in a call nothing can wake (a native routine, a read of stdin):
// workerAbort_ cannot reach them, so drainWorkers stops waiting once every live
// worker is one, where it sat out its whole 2 s grace before abandoning them
// all the same (#229). One count for the process, as stdin is. Guards sit at
// the blocking calls themselves, so they do not nest.
extern std::atomic<int> g_unwakeableWorkers;
struct UnwakeableCall {
    bool on;
    UnwakeableCall() : on(t_hot.poll.isWorker) { if (on) g_unwakeableWorkers.fetch_add(1, std::memory_order_relaxed); }
    void end() { if (on) g_unwakeableWorkers.fetch_sub(1, std::memory_order_relaxed); on = false; }
    ~UnwakeableCall() { end(); }
    UnwakeableCall(const UnwakeableCall&) = delete;
    UnwakeableCall& operator=(const UnwakeableCall&) = delete;
};
// A worker thread's count in liveWorkers_, given back when the thread has let
// go of everything (Interpreter::workerFinished)
// RAKUPP_WORKER_EXIT_DELAY=MS holds every worker thread that long at its exit,
// still counted: a test's stand-in for a slow teardown, which is when a check
// reading liveWorkers_ instead of runningBodies_ answers wrong
// (t/regression/worker-teardown-is-not-a-running-body.raku).
extern int g_workerExitDelayMs;
struct WorkerExit {
    std::atomic<int>* count = nullptr;
    int n = 0;
    bool onWorker = false;
    ~WorkerExit() {
        if (!count || !n) return;
        if (g_workerExitDelayMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(g_workerExitDelayMs));
        count->fetch_sub(n, std::memory_order_release);
    }
};
extern thread_local WorkerExit t_workerExit;
// The line of the statement now executing (test diagnostics, callframe, the line
// a call frame records for its caller). One process-wide value while only the
// mainline runs Raku code — a plain relaxed store per statement, which is what
// the hot path can afford; see RelaxedLine. The moment a worker thread exists
// that sharing is a LIE: two threads write the same slot, and a `callframe(1)`
// taken on the mainline can read the worker's line. Log::Async stamps every
// message with `callframe(1)`, and its t/14-frame failed 7 runs in 20 that way.
// So creating a worker latches g_stmtLineThreaded on for the rest of the run and
// every thread keeps its own line from then on — the TLV cost per statement
// (+6% on loopsum, which is why this is not simply a thread_local) is paid only
// by programs that actually spawn threads.
extern std::atomic<int> g_stmtLine;          // the shared line, single-threaded runs
extern std::atomic<bool> g_stmtLineThreaded; // …until a worker exists
RAKUPP_CONSTINIT extern thread_local int t_stmtLine;          // …and then, one per thread
// The line the current thread is executing — the read side of RelaxedLine,
// reachable without an Interpreter instance (RakuError's constructor is a free
// function as far as the class is concerned).
inline int currentStmtLine() {
    return g_stmtLineThreaded.load(std::memory_order_relaxed)
               ? t_stmtLine : g_stmtLine.load(std::memory_order_relaxed);
}
inline void stmtLinesGoThreaded() {
    if (!g_stmtLineThreaded.load(std::memory_order_relaxed)) {
        // the spawning thread keeps the line it is on: it is the only writer so far
        t_stmtLine = g_stmtLine.load(std::memory_order_relaxed);
        g_stmtLineThreaded.store(true, std::memory_order_relaxed);
    }
}

// A real (wired) tap of an on-demand `supply {…}` block. `closers` tear down
// inner taps / listening sockets; `closePhasers` are the block's CLOSE blocks.
// Shared by the Tap value (Value::ext) and every inner-tap wrapper.
struct TapHandle {
    std::mutex m;
    bool closed = false;
    std::atomic<bool> closeRan{false};   // …and its closers and CLOSE phasers have run to the end
    std::vector<std::function<void()>> closers;
    ValueList closePhasers;
};
// One activation of an on-demand supply block (pushed on tctx().tapStack while
// the block or one of its whenever-blocks runs). `emit` routes to emitCb — or
// appends to `collect` in eager-drain mode (the legacy synchronous semantics).
struct SupplyTapCtx {
    Value emitCb, doneCb, quitCb;   // downstream callbacks (may be empty)
    ValueList* collect = nullptr;   // eager drain: emits append here instead
    std::shared_ptr<TapHandle> tap;
    // (these four are read and set by every thread a source delivers on, some
    // outside the activation: atomic, and doneFired is claimed by exchange)
    std::atomic<bool> done{false};       // explicit `done` ran
    // implicit completion: the supply is done when its block has returned AND
    // every inner whenever-tap has signalled done (a listener's tap never does,
    // keeping that supply live)
    std::atomic<int> pending{0};         // inner taps not yet done
    std::atomic<bool> blockDone{false};  // the supply block returned
    std::atomic<bool> doneFired{false};  // downstream done already delivered
    bool closeRebound = false;      // CLOSE phasers now close over the running body (see emit)
    ValueList closers;              // Supply.on-close callbacks for THIS activation
    // S-53: a `whenever` subscribes the instant its statement runs, but the
    // events its source delivers WHILE the block body — or an enclosing
    // whenever body — is still running are queued here and handed over when
    // that body returns. `running` counts the bodies on the stack (0 = nothing
    // is running, so the queue may be drained); each entry carries the id of
    // the subscription it came from, so `last` can drop that subscription's
    // backlog without disturbing the others.
    struct Deferred { long long sub; std::function<void()> run; };
    std::vector<Deferred> queue;
    std::set<long long> closedSubs; // whenevers whose source is finished or `last`-ed
    long long subSeq = 0;           // ids for this activation's subscriptions
    int running = 0;
    std::thread::id runner;         // …the thread that took it (set with running 0 -> 1)
    // `queue`, `running` and `closedSubs` are shared by every thread that
    // delivers into this activation — a `start` block emitting into a
    // Supplier runs the whenever on ITS thread — so they change under `m`
    // only. Whoever holds the activation (running > 0) releases it only when
    // it finds the queue empty, in the same critical section: a delivery that
    // queued behind it cannot be left behind. Never held around Raku code.
    std::mutex m;
    // --race: taking the activation acquires and handing it back releases, so
    // the bodies it runs are ordered; a queued delivery carries a snapshot
    RaceSlot race;
    void closeSub(long long id) { std::lock_guard<std::mutex> lk(m); closedSubs.insert(id); }
    void clearQueue() { std::lock_guard<std::mutex> lk(m); queue.clear(); }
    // >0 while a value is being handed to the DOWNSTREAM tap. `done` called
    // from inside a tapper's own callback ends the supply without invoking that
    // tapper's done callback (S-64).
    int emitting = 0;
    // …and true only while the BLOCK BODY itself is running, which is what
    // separates S-63 (`done` from a tapper's callback while the body emits: a
    // run-time error) from S-64 (the same call during a whenever's delivery:
    // the supply ends, quietly).
    bool inBody = false;
    // `whenever Promise.in(…)` timers due at the same moment fire in the order
    // they were made, as Rakudo's scheduler queue runs them: each is a thread
    // of its own, and the GIL alone would let them overtake one another
    // (`Supply.from-list(7, 8).delayed(0.1)` came out 8 7). (deadline, seq)
    std::mutex timerM;
    std::set<std::pair<double, long long>> timerOrder;
    long long timerSeq = 0;
    // …and a `whenever $promise` kept later delivers in the order the
    // promises were kept, as Rakudo's pool queue cues their `.then`s: the keep
    // hands each a turn, and its pooled worker waits until every earlier one
    // has placed its delivery (Interpreter::supplyPromiseInTurn)
    std::mutex promM;
    std::condition_variable promCv;
    long long promNext = 0, promTurn = 0;
    void promPlaced(long long turn) {   // that turn's delivery is queued or running
        if (turn < 0) return;
        { std::lock_guard<std::mutex> lk(promM); if (promTurn <= turn) promTurn = turn + 1; }
        promCv.notify_all();
    }
};

// Per-thread execution "registers": the state that belongs to a single thread
// of Raku execution — its current lexical scope, the dynamic-variable ($*foo)
// caller chain, recursion depth, and the gather/supply/make collectors that are
// active on its call stack. The interpreter keeps ONE live copy of these as
// members. When a real thread parks (e.g. inside `await`) or another thread is
// scheduled onto the interpreter, saveCtx/loadCtx swap the live registers with
// the parked thread's stash. Because only one thread runs interpreter code at a
// time (guarded by the GIL), the live members always reflect the running thread.
// This is the Stage-1 foundation for real concurrency; nothing swaps yet.
struct GatherCoro;   // a gather's block running as a coroutine (InterpreterOperators.cpp)
// A WhateverCode builtin's argument write-back (Interpreter::ArgWriter).
using CallArgWriter = std::function<void(size_t, const Value&)>;
// The dynamic chain: each caller's scope, innermost last. Next to every entry,
// a serial unique to the push that put it there — a pair (thread tag, count),
// so it never repeats, whichever thread a parked chain resumes on. While the
// serial at index i is unchanged, entries 0..i are the same pushes: nothing
// below an entry changes without popping it first, and insert/erase renumber
// everything they shift.
//
// `memo` caches, per entry, where a `$*x` walk STARTING there found its name
// (findDynamicSlot): a read from deep in a recursion — a grammar's rules, the
// #156 benchmark — answers from the nearest memo instead of passing every
// frame. A memo is used only when its entry's serial and g_dynEpoch are both
// what they were when it was made, and is re-probed at the index it names.
struct DynSerial {
    uint64_t tag = 0, n = 0;
    bool operator==(const DynSerial& o) const { return n == o.n && tag == o.tag; }
    bool operator!=(const DynSerial& o) const { return !(*this == o); }
};
class DynStack {
public:
    struct Memo {
        DynSerial owner;      // the push it belongs to
        uint64_t epoch = 0;
        std::string name;
        size_t found = 0;     // index whose scope chain holds the name
    };
    struct Slot { Memo m[2]; unsigned char next = 0; };
    static constexpr size_t NONE = ~(size_t)0;   // Memo::found of a walk that found nothing
private:
    std::vector<Env*> v_;
    std::vector<DynSerial> s_;
    std::vector<Slot> memo_;   // grown on demand, never shrunk; stale by serial
    static DynSerial nextSerial() {
        static std::atomic<uint64_t> tags{0};
        thread_local DynSerial cur{tags.fetch_add(1, std::memory_order_relaxed) + 1, 0};
        cur.n++;
        return cur;
    }
    void renumber(size_t from) { for (size_t i = from; i < s_.size(); i++) s_[i] = nextSerial(); }
public:
    using const_iterator = std::vector<Env*>::const_iterator;
    using const_reverse_iterator = std::vector<Env*>::const_reverse_iterator;
    void push_back(Env* e) { v_.push_back(e); s_.push_back(nextSerial()); }
    void pop_back() { v_.pop_back(); s_.pop_back(); }
    void resize(size_t n) {   // shrink only (the restore guards)
        if (n < v_.size()) { v_.resize(n); s_.resize(n); }
    }
    Env* back() const { return v_.back(); }
    Env* operator[](size_t i) const { return v_[i]; }
    size_t size() const { return v_.size(); }
    bool empty() const { return v_.empty(); }
    const_iterator begin() const { return v_.begin(); }
    const_iterator end() const { return v_.end(); }
    const_reverse_iterator rbegin() const { return v_.rbegin(); }
    const_reverse_iterator rend() const { return v_.rend(); }
    void insert(const_iterator pos, const_iterator first, const_iterator last) {
        size_t at = (size_t)(pos - v_.begin());
        std::vector<Env*> add(first, last);   // (the range may be our own)
        v_.insert(v_.begin() + at, add.begin(), add.end());
        s_.insert(s_.begin() + at, add.size(), DynSerial{});
        renumber(at);
    }
    void insert(const_iterator pos, Env* e) {
        size_t at = (size_t)(pos - v_.begin());
        v_.insert(v_.begin() + at, e);
        s_.insert(s_.begin() + at, DynSerial{});
        renumber(at);
    }
    void erase(const_iterator first, const_iterator last) {
        size_t a = (size_t)(first - v_.begin()), b = (size_t)(last - v_.begin());
        v_.erase(v_.begin() + a, v_.begin() + b);
        s_.erase(s_.begin() + a, s_.begin() + b);
        renumber(a);
    }
    // The memo a walk from index i may use for `name`, or null.
    const Memo* memo(size_t i, const std::string& name, uint64_t epoch) const {
        if (i >= memo_.size()) return nullptr;
        for (const Memo& m : memo_[i].m)
            if (m.owner == s_[i] && m.epoch == epoch && m.name == name) return &m;
        return nullptr;
    }
    void setMemo(size_t i, const std::string& name, uint64_t epoch, size_t found) {
        if (memo_.size() <= i) memo_.resize(v_.size());
        Slot& sl = memo_[i];
        Memo* m = nullptr;
        for (Memo& c : sl.m)   // its own entry for the name, else a dead one
            if (c.owner == s_[i] && c.name == name) { m = &c; break; }
        if (!m) for (Memo& c : sl.m) if (c.owner != s_[i] || c.epoch != epoch) { m = &c; break; }
        if (!m) { m = &sl.m[sl.next]; sl.next ^= 1; }
        m->owner = s_[i]; m->epoch = epoch; m->name = name; m->found = found;
    }
};

struct ExecContext {
    std::shared_ptr<Env> cur;
    // compiled `try` blocks running on this thread (RtTryScope): a `fail` in a
    // compiled routine called under one dies, as the interpreter's does under
    // the `use fatal` a `try` puts its callee in (rtFailRoutine)
    int compiledTry = 0;
    // The signature bindParams is binding now, so a binding error can carry
    // its Parameter object (`$!.parameter`) — built only when one is thrown.
    const std::vector<Param>* bindingParams = nullptr;
    // What an "uninitialized value" warning names: the container the value
    // came from (`$u`, `@a[2]`, `%h{'k'}`), `element` for an operand of infix
    // `~`, or nothing. Set by the site that converts a value it can name
    // (UninitNameScope), read where the warning is made.
    std::string uninitName;
    // The one-shot registers the NEXT call consumes (callCallableRaw reads and
    // clears each on entry). They were static thread_locals of the
    // interpreter, which cost every call a thread-local lookup apiece; here
    // they ride the context the call path already holds, and a gather's
    // switch swaps them with the rest of it.
    //   topicWriteback    a paramless block's mutated implicit $_ is copied
    //                     back here after the call (`@a.grep({ $_++; True })`)
    //   pendingRwSlots    hyper element slots for rw parameters (setupRwSlots)
    //   pendingArgWriter  a composed curry's argument writer, re-indexed
    //   noAutothread      do NOT autothread junction args (Junction.THREAD)
    //   loopPhaserCtl     FIRST/NEXT/LAST control from an iterating driver
    //   blockLoopCtl      the block is a loop body to its `next` and `last`,
    //                     which come back in loopCtl (see BlockLoopCtl)
    //   forceRoutineFrame a worker's starting block owns its `$/`, as a routine;
    //                     2: and is no routine to `return` from (a `start` made
    //                     outside every routine: `await start { return }`)
    Value* topicWriteback = nullptr;
    const std::vector<Value*>* pendingRwSlots = nullptr;
    const CallArgWriter* pendingArgWriter = nullptr;
    bool noAutothread = false;
    char forceRoutineFrame = 0;
    bool blockLoopCtl = false;
    uint16_t threadTag = threadTagHere();   // what its calls write in Env::madeBy (the OS thread's: never swapped)
    int loopPhaserCtl = 0;
    int subSigBind = 0; // > 0 while a sub-signature destructures (bindParams' lax-overflow rule is off)
    // The invocant EXPRESSION of the method call currently being set up, for a
    // candidate whose invocant is declared `is rw` (`multi method push(::?CLASS:U
    // $_ is rw: …)` — how BinaryHeap autovivifies `my BinaryHeap::MinHeap $h`
    // on first push). rwArgs carries the ARGUMENT expressions, and the invocant
    // consumes no argument slot, so it needs its own channel to reach
    // setupRwLinks. Consumed and cleared the moment a matching parameter uses
    // it, so a nested call cannot inherit it.
    Expr* rwInvocantExpr = nullptr;
    // Where this thread stands in the END-ordering tree (see EndPhaser::key):
    // the key prefix of the unit it is running, that unit's per-statement END
    // counts, and which of its statements is executing — all read when the
    // statement loads a unit of its own. Per-thread because a `{ … }` block in a
    // regex is an EVAL, and thirty workers can be reparsing one at once.
    std::vector<int> endUnitKey;
    std::unordered_map<const Stmt*, int> endsBeforeStmt;
    const Stmt* endCurTopStmt = nullptr;
    DynStack dynStack;
    int callDepth = 0;
    // Reusable argument buffers for evalNqpOp, one per nesting depth. Every nqp
    // op used to build a fresh ValueList, so an nqp-heavy program (a tokenizer
    // written in Raku — JSON::Fast is 1.5M ops on a 278 KB document) paid a
    // malloc and a free per op for a vector of one to four Values. Keeping the
    // buffers keeps their capacity; the contents are still cleared on the way
    // out, so argument lifetimes are exactly what they were.
    //
    // A DEQUE, not a vector: an argument's own evaluation can re-enter
    // evalNqpOp, and growing a vector would reallocate under the outer frame's
    // live reference. deque never moves the elements it already holds.
    // Per-thread because ExecContext is (tctx() is the thread's own).
    std::deque<ValueList> nqpArgs;
    size_t nqpDepth = 0;
    // The thread's pool of reusable call frames (PooledFrame in
    // InterpreterCore.cpp). Here rather than in a thread_local of its own
    // because both call paths already hold this context: a separate
    // thread_local cost every call two guarded lookups. Scratch, like nqpArgs:
    // no swap or park moves it (any frame in it is as good as any other).
    std::vector<std::shared_ptr<Env>> framePool;
    Env* curStateEnv = nullptr;
    std::vector<PRef<ValueList>> gatherStack;
    std::vector<size_t> gatherLimits; // per-gather take cap (0 = unlimited); a take past it throws StopGatherEx
    // …and a per-gather TIME budget for the first probe, as a steady_clock
    // microsecond stamp (0 = none). 64 takes is a count, not a cost: a generator
    // whose takes get steadily more expensive must not be able to make merely
    // DECLARING it slow. A probe that runs out stops where it is, and the gather
    // becomes lazy — which is what a gather of more than 64 takes already is.
    std::vector<long long> gatherDeadlines;
    // Which ELEMENT SLOT the topic of each running rw for-loop aliases
    // ({scope,var} → (*arr)[idx], innermost last). The loop's aliasing is
    // copy-in/copy-out, severed the moment an iteration ends — `take-rw $_`
    // consults this to hand out a Proxy over the slot itself instead, so the
    // taken thing stays writable-through after the loop has moved on.
    // (a loop over a still-packed array has no list yet: packedSrc is the
    // array, and take-rw unpacks it to reach the slot — PACKED-ARRAY-PLAN)
    struct TopicAlias { Env* scope; const std::string* var; PRef<ValueList> arr; size_t idx;
                        const Value* packedSrc = nullptr; };
    std::vector<TopicAlias> topicAliases;
    std::vector<ValueList*> supplyStack;
    std::vector<std::shared_ptr<SupplyTapCtx>> tapStack; // active on-demand supply activations
    std::vector<Value*> makeTargets;
    // Dynamically-enclosing CONTROL { } handlers (block + its closure env),
    // innermost last. `warn` runs the innermost IN PLACE — no unwinding, so
    // `.resume` is resumable by construction. Pushed/popped by the block
    // runner; a handler is popped WHILE it runs so its own warns escape
    // outward instead of recursing.
    std::vector<std::pair<Block*, std::shared_ptr<Env>>> controlHandlers;
    // Dynamically-enclosing CATCH handlers, innermost last: what an error
    // leaving a block with exit work (LEAVE, UNDO, a `temp`) runs FIRST, as
    // Rakudo does — see dispatchBeforeUnwind. A frame records where its
    // handler stands (the callable depth, how many of those frames were plain
    // Raku calls, the routine/loop it belongs to); a `fence` is pushed while a
    // handler runs, and an error raised inside it skips down past the handler
    // at index `fenceTo`.
    struct CatchFrame {
        Block* catchBlk = nullptr;            // null: a `try`, which takes everything
        const std::vector<StmtPtr>* stmts = nullptr;
        std::shared_ptr<Env> env;
        uint64_t serial = 0, frameTop = 0, transp = 0, routineFrame = 0, loopFrame = 0;
        Env* routineEnv = nullptr;
        bool fence = false;
        size_t fenceTo = 0;
    };
    std::vector<CatchFrame> catchFrames;
    // How many of the callable frames now live were entered by a plain Raku
    // call (a sub or method called by name), which hands an error straight
    // back to its caller. Any other frame — a builtin's callback, a `try`
    // block — may keep the error to itself, so a handler beyond one is not run
    // ahead of time.
    uint64_t transpFrames = 0;
    uint64_t ctxId = 0;   // this context's identity for RakuError::dispCtx (0: not yet drawn)
    std::string pkgPrefix;
    // Cooperative `return`: when a return executes with NO callable boundary
    // between it and its enclosing routine (frameTop == curRoutineFrame), it
    // sets `returning` instead of throwing ReturnEx — native statement/loop
    // executors break out, and callCallableRaw consumes the flag at the
    // routine boundary. Anything crossing a closure/builtin callback still
    // throws (exact old semantics), so intermediate C++ loops stay correct.
    bool returning = false;
    Value returnV;
    // "No frame is armed" — a sentinel that cannot collide with a real frameTop.
    // This was 0, which is also the MAINLINE's own frame number, so every
    // mainline loop and given fell out of the cooperative paths below and threw
    // instead (~80 us per throw on macOS): NATIVE-MATH-PLAN §1.
    static constexpr uint64_t kNoFrame = ~uint64_t(0);
    uint64_t frameTop = 0;        // incremented per callCallableRaw activation
    size_t redispatchFloor = 0;   // frames below this index are another routine's (callsame/nextsame can't see them)
    uint64_t curRoutineFrame = 0; // frameTop at the nearest enclosing ROUTINE entry
    uint64_t evalRoutineFrame = 0; // …and the one an eval-lives-ok string runs as (evalAsRoutine): its top level's
    Env* curRoutineEnv = nullptr; // …and that activation's own scope (identity: frame numbers repeat)
    // The BUILT-IN standing behind the user method currently running, for
    // callsame/nextsame. A user method that overrides a built-in (`method clone
    // { … callsame … }` over Mu.clone) has no user candidate under it, so
    // invokeMethodChain pushes no redispatch frame — pushing one per method call
    // would cost EVERY call a pair of closures and a copy of its arguments, and
    // almost none of them redispatch. The activation leaves this breadcrumb
    // instead: three borrowed pointers into invokeMethodChain's own frame, which
    // outlives the call, read only when no visible frame answers. `frame` is the
    // activation it belongs to, so a nested routine's callsame cannot claim it.
    struct BuiltinFallback {
        const std::string* name = nullptr;
        const Value* self = nullptr;
        const ValueList* args = nullptr;
        uint64_t frame = 0;
    } builtinFallback;
    // Cooperative unlabelled next/last/redo: set when the statement executes in
    // the SAME callable frame as the innermost native loop (no closure between);
    // labelled or cross-frame control still throws NextEx/LastEx/RedoEx.
    int loopCtl = 0;              // 0 none, 1 next, 2 last, 3 redo
    bool ctorCatchSkip = false;   // methodCall's BuildFailureEx catch is already armed for this `.new`
    short ctorCatchDepth = 0;     // how many such catches are armed on this thread (0: none — throw as before)
    const Expr* curStmtExpr = nullptr; // the expression the current ExprStmt is evaluating — where ctlOnStmtPath starts (a call puts it back on return)
    // Did the value that just came out of a routine or block arrive in a
    // CONTAINER? Rakudo's sink does not descend a Scalar to sink its contents,
    // so a statement whose value is one is not sunk at all — see sinkValue.
    bool valContained = false;
    // Meta-method names currently being forwarded from a metaobject to
    // `type.^name`: the `^` ladder's .HOW fallback must not send them back.
    std::set<std::string> metaForwarding;
    Env* typeScope = nullptr;   // a signature's own scope while its parameters are checked (TypeScopeGuard, ownNamesake)
    uint64_t curLoopFrame = kNoFrame; // frameTop when the innermost native loop body runs
    // A cooperative LABELLED next/last (loopCtl 1/2): the label of the loop it
    // is for. Every loop it reaches first ends and leaves it set, and the loop
    // wearing the label takes it. Null for the unlabelled form — every setter
    // of that form clears it, so a stale one is never read.
    const std::string* loopCtlLabel = nullptr;
    // The labelled loops whose body is running on this thread, innermost last:
    // the label and the frame the body runs in. A marked last/next (Ast.h
    // LastStmt::coop) goes cooperative only when its loop is in this frame.
    std::vector<std::pair<const std::string*, uint64_t>> labelLoops;
    // Cooperative `when`/`default`/`succeed`: a match in the SAME callable frame
    // as its enclosing given (or loop) body sets givenCtl instead of throwing
    // BreakGivenEx — the block executors break out and the given/loop consumes
    // the flag. A when behind a closure/builtin boundary still throws. This is
    // the hot-path shape (`given $v { when Int {…} … }` per row): on macOS a
    // C++ throw walks dyld unwind info under a lock, ~tens of µs each.
    int givenCtl = 0;             // 0 none, 1 when matched (break the given)
    Value givenV;                 // the matched when-block's value
    uint64_t curGivenFrame = kNoFrame; // frameTop when a consuming given/loop body runs
    // current callable/routine for the &?BLOCK / &?ROUTINE magicals — raw pointers
    // into the live callCallableRaw frame (resolved lazily at lookup, zero per-call cost)
    const Value* curBlockVal = nullptr;
    const Value* curRoutineVal = nullptr;
    // One entry per live routine activation: the line its CALL was written on, and
    // the routine itself. `callframe(N)` walks it (Log::Async stamps every message
    // with `callframe(1)`). Pushed next to dynStack, which every call already pays.
    // …and the scope the call was MADE from, whose bare blocks are frames of
    // the caller's in `.backtrace.list` (btCaptureNow walks it outwards)
    // …and the call's argument expressions and its own frame, by which a
    // routine's `|c` capture forwarded on (`f(|c)`) finds its arguments' containers
    struct CallSite { int line; const Value* code; Env* callerEnv = nullptr;
                      const std::vector<ExprPtr>* args = nullptr; Env* calleeEnv = nullptr; };
    std::vector<CallSite> callFrames;
    // Lvalue-mode method invocation: `$obj[i] = v` on a class whose AT-POS is
    // `return-rw @!arr[$i]` must write the REAL element, not a returned copy.
    // The subscript-lvalue path sets wantLvalue to callFrames.size()+1 before
    // invoking AT-POS/AT-KEY; a `return-rw` executing at exactly that frame
    // depth fills lvalueOut with lvalue(operand) — its target lives in the
    // object's shared containers, so the pointer survives the frame.
    const Value* leaveResult = nullptr; // the routine's return value while its LEAVE-time phasers run (POST's $_)
    // a LEAVE that ran `return X` (`LEAVE return 1`): X replaces the value of a
    // routine leaving NORMALLY — set by runLeavePhasers, read right after it
    bool leaveReturned = false;
    Value leaveReturnV;
    const RakuError* leaveError = nullptr; // the exception a block is being left by, while its LEAVEs run ($!)
    const std::string* arityCallName = nullptr; // the name a checked call was WRITTEN with (see the arity check)
    int wantLvalue = 0;      // 0 off; else the callFrames depth being served
    // A BLOCK called at exactly this callFrames depth hands back the CONTAINER
    // its tail subscript names (a path Proxy, see makePathProxy) instead of the
    // element's value. `.reduce` sets it for a reducer whose accumulator is
    // `is raw`. 0 off. (Sits in the padding after wantLvalue.)
    int wantTailContainer = 0;
    // A `:=` whose right side is a BLOCK (`my $v := do with … { … } else { … }`)
    // binds whatever container the block's TAIL expression names. The tail nodes
    // are worked out from the source before the RHS runs and listed here, so a
    // `.value` read hands back the Pair's cell only when it IS the block's
    // value — never when it merely happens to run while the RHS is evaluating.
    const std::vector<const void*>* bindRawTails = nullptr;
    // …and the same list names `$` VARIABLES when a `for` modifier's one-item
    // list is a block (`.++ for do given 1 { when True { $a } }`): the tail
    // variable that actually ran records its slot here, and the loop aliases
    // `$_` to it, as it does for `.++ for $a, $b`.
    Value* tailVarSlot = nullptr;
    // Slots that must receive whatever is written through the lvalue a
    // `return-rw` just handed out: the rw-linked parameter copies the write
    // travelled PAST on its way to the caller's container. Filled by
    // lvalueThroughRw, applied and cleared by the assignment that consumes it.
    std::vector<Value*> rwMirror;
    // …and the frames those slots live in, held until the next return-rw: the
    // first hop's copy is in the routine that is returning, whose frame would
    // otherwise go back to the pool (its variables cleared) before the
    // assignment writes the mirror. Kept apart from rwMirror so the guard every
    // assignment builds stays a vector of plain pointers.
    std::vector<std::shared_ptr<Env>> rwMirrorFrames;
    // …and whether that lvalue resolved to a `%`/`@` VARIABLE. Writing straight
    // into the slot skips the sigil's de-itemize rule, so `%h` came back as an
    // itemized `${…}` and `@a` as `$( … )` rather than an Array.
    char rwMirrorSigil = 0;   // '%' or '@' when it did; 0 otherwise
    // The lvalue just resolved names an IMMUTABLE place — a Pair's value
    // reached through a subscript. The pointer is real (a bind must reach it),
    // but an assignment through it is X::Assignment::RO. Set by lvalue()'s Pair
    // arm and read by the assignment right after; a throw there instead is
    // swallowed by `return-rw`'s not-an-lvalue fallback.
    std::string lvalueImmutable;      // "" mutable; else the type name to report
    std::string lvalueImmutableGist;  // the value's gist, for the message's "(…)" tail
    Value lvalueImmutableVal;         // …and the value itself, the exception's `.value`
    // The list literal an assignment or a bind KEEPS (`my $m = ($a, 2)`, `$l := (…)`):
    // its evaluation ends in keepListContainers. Consumed there. (An argument,
    // `f(($a, 2))`, is kept where the routine binds it: setupRwLinks.)
    const struct Expr* keepListOf = nullptr;
    struct LoopView* loopView = nullptr;   // the source a `for` is finding the containers of (NamedContainers.cpp)
    // lvalue() resolved a CONTAINER element of a List: it takes `=`, but a bind
    // into the List refuses it (X::Bind). Cleared by the assignment before it asks.
    bool lvalueListSlot = false;
    // lvalueOut points into the frame that is ABOUT TO DIE — a `return-rw` of a
    // routine-local with nothing linking it to the caller. The caller must copy
    // the value out rather than hand the pointer on.
    bool lvalueOutLocal = false;
    // lvalue() answered a copy of what an object's AT-KEY or AT-POS returned:
    // a value, with no container behind it. Cleared by whoever asks.
    bool lvalueNoPlace = false;
    // The target of an assignment the program's own subscript operator has
    // passed on: lvalue() takes the class's own element, and a value there
    // refuses the assignment (userSubscriptStore).
    const struct Index* coreSubscriptOf = nullptr;
    Value* lvalueOut = nullptr;
    // …unless the local is a CELL (Value::isCell): then lvalueOut points into
    // the shared Value, which this keeps alive until the caller has written.
    PRef<Value> lvalueOutCell;
    // A `for` in VALUE context whose body ENDS on a variable declared outside
    // it (`(for 1..3 { $s += $_ })`): each iteration's value is that variable's
    // CONTAINER, so the loop collects the container (Rakudo's (6 6 6)). Keyed
    // to the body block, so a loop nested in it collects its own way.
    const void* collectTailBody = nullptr;
    const struct Expr* collectTail = nullptr;
    // A `for` statement whose value its block wants (its last statement):
    // its body is not sunk, nor kept (Rakudo answers Nil). Keyed to the body block,
    // so a loop nested in it sinks its own way (rakudo#1360: `{ Failure.new for ^5 }()`).
    const void* unsunkBody = nullptr;
    // …and the one CALLABLE whose last statement is sunk all the same: a gather's block,
    // whose value nobody reads (`gather for ^5 { Sinker.new }` takes five times)
    const void* sinkTailCallable = nullptr;
    // mirror of protoStack_.size(), kept here so the per-block-statement
    // "inside a proto body?" probe reads the ALREADY-LOADED tctx() instead of
    // paying a second TLS wrapper call + init guard for the stack itself
    // (REVIEW-3.7 batch 3 — every {…} statement ran that probe)
    int protoDepth = 0;
    // `$obj.attr = v` — the attribute's declared type, recorded by the
    // MethodCall lvalue arm so the assignment can enforce it (a role-typed
    // `has C $.x is rw` must reject 42/Mu; roast S14-roles/basic.t)
    std::string lastLvalueAttrType;
    const void* lastLvalueAttrWhere = nullptr; // the attr's `where {…}` Expr, checked beside the type
    const Expr* lastLvalueAttrDefault = nullptr; // the attr's `is default(…)`: what `.attr = Nil` resets to
    ClassInfo* lastLvalueAttrCls = nullptr;      // …and the object's class, whose role parameters it may name
    const ClassAttr* lastLvalueAttr = nullptr;    // …and the attribute itself: its name and `:D`/`:U` smiley
    // `@a[0] = v` / `%h<k> = v` — the ELEMENT type of the container the
    // subscript reached, recorded by the Index lvalue arm so the assignment can
    // enforce it (`my Int @a; @a[1] = $*ERR` throws; roast S02-types/array.t)
    std::string lastLvalueElemType;
    // …and when that container is a typed ARRAY, it and its size before the
    // store, which may grow it: a refused element takes the new slots back off
    // (checkElemTypeOrShrink). Null for anything else.
    Value* lastLvalueGrowBase = nullptr;
    long long lastLvalueElemIdx = 0;   // …and the index of the element it named (nativeElemStore's message)
    ValueList* lastLvalueElemArr = nullptr;   // …and the array that element is in: good only for an ElemHome::take right after
    size_t lastLvalueGrowSize = 0;
    // An element write through a list of an Array's elements (ElemView): the
    // array and the index there the write is mirrored to, set by lvalue() and
    // taken by the assignment, `op=` or `++` that asked (element targets only;
    // each clears it before its lvalue, so a write nobody took is never applied)
    PRef<ValueList> viewMirrorArr;
    size_t viewMirrorIdx = 0;

    // `$obj."$name"() = v` — the method name, computed ONCE. The assignment
    // resolves the target's sigil before it takes the lvalue, and both halves
    // need the name; an arbitrary expression must not be run twice for it.
    // Keyed by the MethodCall node so a stale value can never be picked up.
    const void* dynMethodNode = nullptr;
    std::string dynMethodName;
    // The gather whose block is running on this context, as a coroutine
    // (GatherCoro in InterpreterOperators.cpp): a `take` into its collector hands control
    // back to the consumer once it has what the consumer asked for. Null on the
    // mainline and on every context that is not a gather's block.
    GatherCoro* curGather = nullptr;
    // The map/grep link a `.first`/`.head` above it asked to stay LAZY (see
    // evalMethodCallExpr's lazy chain): only that node, while its invocant is
    // evaluated. Null everywhere else.
    // The assignment whose store is guarded while its right side runs, and the
    // frame it runs in: evalAssignInner's general path sets both and stores
    // nothing once a cooperative next/last/redo/return is up, so a control word
    // on that right side (`my $x = f() // next`) may go cooperative too
    // (ctlOnStmtPath). Null outside that window. (Last in the struct: put
    // beside curStmtExpr they moved every member after it, and the method-call
    // kernels ran 3-5% more cycles on the same instructions.)
    const Expr* coopAssign = nullptr;
    uint64_t coopAssignFrame = 0;
    // …and topicWriteback's slot with the element type a write to it answers
    // to (elemAliasGuard), honoured for that slot only. Last, as the two above.
    std::pair<const Value*, const Value*> topicWritebackGuard{};
    // The subscripts a bare block's argument was read with (`$f(@a[$i])`: $i
    // as the call began), by the block's frame, until its topic goes back to
    // that element (rawTopicArg, BindPlan.cpp).
    std::vector<std::pair<const Env*, Value>> topicKeys;
    // A declaration's call on its right side, already made (declCallLane) and
    // held for the full path, whose evaluation of that node takes it instead
    // of calling again (fatalCheckedMethodCall). Null but for that window.
    const Expr* heldCallOf = nullptr;
    Value heldCall;
    // An assignment's right side, already evaluated by a lane that could not
    // store it (typedStore) and held for the full path, which takes it where
    // it would evaluate that side (Interpreter::rhsOf). Null but for that window.
    const Assign* heldRhsFor = nullptr;
    const Assign* wholeOpFor = nullptr;   // the `C[k] op= v` elemOpLane has given back to the full path
    Value heldRhs;
};
// A list method that runs a block once an element (`.map`, `.grep`, `.first`)
// takes the block's `next` and `last` as a flag, where they were C++
// exceptions at 340,000 instructions each. The method decides once whether
// the block is one that can (blockTakesLoopCtl), arms each call, and asks
// after it what the block said. A `next` that could not be a flag — a
// labelled one, one with a value, one in a block or routine the block calls —
// is thrown as before, and the method's handlers stay for it.
bool blockTakesLoopCtl(const Value& fn);   // (InterpreterCore.cpp)
struct BlockLoopCtl {
    bool takes = false;
    BlockLoopCtl() = default;
    explicit BlockLoopCtl(const Value& fn) : takes(blockTakesLoopCtl(fn)) {}
    void arm(ExecContext& t) const { if (takes) t.blockLoopCtl = true; }
    // after the call: 0 nothing, 1 `next`, 2 `last`, 3 `redo`
    int said(ExecContext& t) const {
        if (!takes || !t.loopCtl) return 0;
        const int c = t.loopCtl;
        t.loopCtl = 0; t.loopCtlLabel = nullptr; t.givenCtl = 0;   // (as a loop consumes them: a `when { next }` sets both)
        return c;
    }
};

// While a signature or an attribute default evaluates for a call (a default, a
// `where`, as it binds or while a multi candidate is scored, or `has $.a = $*X`
// at construction) the CALLER's frame is on the dynamic chain, as it is for the
// body: `sub f(:$a = $*X)` reads the caller's `$*X` (#312). The call itself
// pushes that frame only once the bind is done.
struct CallerOnDynChain {
    ExecContext& t; size_t n;
    CallerOnDynChain(ExecContext& tc, Env* caller) : t(tc), n(tc.dynStack.size()) { t.dynStack.push_back(caller); }
    ~CallerOnDynChain() { if (t.dynStack.size() > n) t.dynStack.resize(n); }
};

// Backs a lazy list (an infinite `… … *` sequence, or `.map` over one). The Value
// holds the materialised prefix in its `arr`; `appendNext` computes one more element
// on demand (returns false when exhausted). Reached via Value::ext.
// State shared between a cued job's worker and its Cancellation value.
struct CueState { std::atomic<bool> cancelled{false}; };

// Mark `m` and every match inside it as an object of grammar `g` (#153):
// the result of `G.parse` is a G. InterpreterRegex.cpp.
void stampMatchGrammar(const Value& m, const std::string& g);

struct LazySeqState {
    std::function<bool(ValueList&)> appendNext;
    bool infinite = false; // a truly unbounded source (…..Inf): elems/pop/tail/[*-1] must die
    // A source whose next element may not exist YET: standard input, where
    // asking for one more line blocks until the writer at the other end of the
    // pipe produces it (or closes). Finite — it ends at EOF — but draining it
    // up front is a deadlock whenever the producer is waiting on US, so a `for`
    // walks it live, one pull per iteration, the way it walks an endless one.
    bool streaming = false;
    // A source that is FINITE and cheap to read to its end — a file handle's
    // `.lines`. A `for` still walks it live (so `last` leaves the rest on the
    // handle), but an eager context — list assignment, sinking — reads it all.
    bool finiteSource = false;
    // a `xx` repeat generated on demand: sinking it reads nothing, finite or not
    bool xxRepeat = false;
    // A `gather` block, which is not run until something pulls from it. Its
    // finiteness is therefore UNKNOWN until then, and `.is-lazy` — the one
    // question that inspects a sequence without consuming it — forces that
    // first pull so it can answer. `exhausted` records what the pull found.
    bool gatherSeq = false;
    bool diedProbe = false; // a gather whose first run DIED: pulling (or sinking) re-raises it
    bool declaredLazy = false; // `lazy gather {…}`: lazy by declaration, .is-lazy without a pull
    // `1, { …; last } ... *` — an endless SEQUENCE whose generator is user code:
    // it may yet end (a `last` in the generator), so sinking it runs it
    bool seqUserGen = false;
    // a `.map` that runs its block as it is read: sinking it runs the block too
    // (Rakudo iterates a sunk Seq), however the source is made
    bool mapView = false;
    bool mayEnd = false;   // endless, but its body can say `last` (Seq.from-loop): `.eager` runs it to there
    bool overEndless = false;   // a grep (or a view of one) over an endless source: it may end, or not
    // a LIST over a finished stream (`Supply.list`): read like a handle's lines,
    // but sinking a List reads nothing, so a sunk `.list` raises no quit error
    bool listView = false;
    // a map or grep (or a view of one) over a list that is all there: read as
    // it is asked for, but not lazy (`.is-lazy`), and read whole by whatever
    // wants a list (an assignment, a sink, a method that is no view)
    bool finiteChain = false;
    // The producer only appends: it never reads the buffer back, nor counts
    // by its size. A reader that ALONE holds the buffer may then drop what it
    // has read, as Rakudo's single-pass Seq keeps nothing (issue #263); the
    // other producers keep their whole buffer.
    bool dropsRead = false;
    // …keeping its last `keepTail` elements, which a sequence's generator steps
    // from; `dropped` counts what has gone, for a producer that counts by
    // position (`.kv`, `.keys`): its next index is dropped + the buffer's size
    size_t keepTail = 0, dropped = 0;
    size_t dropFront(ValueList& buf, size_t n) {   // drops up to n read elements; answers how many
        if (!dropsRead) return 0;
        n = std::min(n, buf.size() > keepTail ? buf.size() - keepTail : 0);
        buf.erase(buf.begin(), buf.begin() + (std::ptrdiff_t)n);
        dropped += n;
        return n;
    }
    bool exhausted = false;
    // May not end: endless, a view over one, lazy by declaration. Reading ALL
    // of one (kDrainAll) stops at a million; any other is read to its end (a
    // cap on EVERY read stopped `(gather …).elems` at 1,000,000 without a word)
    // What a `for` asks: is there a producer that has not said it is done? Then
    // the loop reads it as it goes, one pull an iteration, whatever built it
    // (an endless source, a stream, a gather, a map or grep nobody has read).
    bool walkedLive() const { return appendNext && !exhausted; }
    // What a view of `src` (null: a list that is all there) is, from what it
    // reads: endless, a gather, a stream, lazy (SeqViews.cpp says how)
    void viewOf(const LazySeqState* src, char kind);
    bool mayNotEnd() const { return infinite || mayEnd || overEndless || (declaredLazy && !exhausted); }
    // How many elements the NEXT appendNext call is wanted for, when the caller
    // knows (materializeLazy does); 0 means one. A gather's coroutine runs until
    // it has taken that many before it hands control back, so filling a buffer
    // costs one switch, not one per element. appendNext resets it.
    size_t pullHint = 0;
    bool forceProbed = false;   // forceLazy has already asked once whether it ends
    // a gather that grows by re-running its block (no coroutines: Raku.js) —
    // the gather itself, not a view of one, which copies gatherSeq
    bool reruns = false;
    // `42 xx 2**62`: a repeat whose length is KNOWN but far too large to build.
    // It generates on demand like an endless source (and is flagged `infinite`
    // so nothing tries to materialise it), but the iterator protocol can still
    // answer `.count-only` exactly, and sinking it costs nothing.
    bool hasCount = false;
    Value countVal;
    // `Seq.new($iterator)` over a user's Iterator object: pulled from on
    // demand, and asked `.count-only` / `.skip-one` directly when it has them
    // (a PredictiveIterator), which is how `.elems` and `.tail` avoid pulling.
    Value iterObj;
};

// Shared state behind a real (thread-backed) Promise. Copies of the Promise
// Value all reference the same PromiseState via Value::ext, so a worker thread
// keeping/breaking it is observed by every awaiter. `done`/`result`/`cause` are
// guarded by `m`; `cv` wakes threads blocked in awaitPromise.
struct PromiseState {
    std::mutex m;
    std::condition_variable cv;
    RaceDone done;       // a bool; under --race, a settle releases and a read that sees it acquires
    bool broken = false;
    Value result;        // the kept value
    Value cause;         // exception payload when broken
    std::string causeMsg; // exception message when broken
    // …and WHERE it broke. The worker's own call chain: without it, an
    // `await` can only report its own line, which is never where the error is.
    std::shared_ptr<BtRecord> causeBt;
    std::vector<std::function<void()>> thens; // `.then` continuations, fired once on settle
    bool fromStart = false;   // a `start`'s: sunk, its break is reported (sunkStartBroke)
};

// One active `react` block. `whenever` on a live Supplier registers a tap that
// enqueues events here; the react loop drains `queue` until every live source is
// done (or `done`/`last` closes it), releasing the GIL to wait for events pushed
// by other threads. from-list Supplies stay eager and never touch this.
struct ReactEvent { Value handler; Value value; bool isDone = false; };
struct ReactCtx {
    std::deque<ReactEvent> queue;
    int liveSources = 0;   // live taps not yet done
    // `done`/`last` called. Atomic: it is SET under m, but the timer and
    // interval workers poll it between sleeps and the emit fan-out checks it
    // after each handler, neither holding m (a data race TSan reports on every
    // run of react-done-and-timer.raku in parallel mode).
    std::atomic<bool> closed{false};
    bool aborted = false;  // drainWorkers wake-up: a parked WORKER react unwinds
    std::mutex m;
    RaceCv cv;             // a condition_variable; under --race a notify releases (runReactLoop acquires)
    // Its bodies running now, on any thread (each holds the react on its
    // reactStack_), and the bodies on workers of their own waiting until none is
    // (reactPushInTurn), on a mutex of their own: a pop never takes m
    std::atomic<int> running{0};
    std::atomic<int> turnWaiters{0};
    std::mutex turnM;
    std::condition_variable turnCv;
    // Externally-wired taps (e.g. OS-signal taps) whose teardown isn't driven by
    // supplyCloseStack_. When the react block ends they must be closed, or their
    // dispatcher keeps firing the handler after the block is gone (a second
    // Ctrl-C re-invoking `$server.stop` on an already-stopped service).
    std::vector<std::shared_ptr<TapHandle>> extTaps;
    // a whenever'd supply QUIT with no QUIT phaser: the react itself dies with
    // the cause once its loop unwinds (a refused connect fails the react)
    bool quitFlag = false;
    Value quitErr;
    ValueList closers; // Supply.on-close callbacks for THIS react (guard with m)
    // Deferred whenever activations (issue #18): Rakudo runs the react BODY
    // first and only then activates subscriptions — a `say` after a
    // `whenever <a b c>.Supply` prints before the first emitted value. The
    // synchronous drains queue here; B["react"] runs them after the body.
    std::vector<std::function<void()>> deferred;
};
// The reacts a thread is inside. Running a react's body, or one of its whenever
// bodies, pushes the react and pops it after; for --race that is a monitor
// the bodies run one at a time inside, so a push acquires the react's clock
// and a pop releases into it (runReactLoop acquires it once more at the end).
struct ReactStack : std::vector<std::shared_ptr<ReactCtx>> {
    void push_back(const std::shared_ptr<ReactCtx>& c) {
        std::vector<std::shared_ptr<ReactCtx>>::push_back(c);
        if (c) { c->running.fetch_add(1); raceAcquire(c->cv.race, RaceEdge::React); }
    }
    void pop_back() {
        std::shared_ptr<ReactCtx> c = !empty() ? back() : nullptr;
        if (c) raceRelease(c->cv.race, RaceEdge::React);
        std::vector<std::shared_ptr<ReactCtx>>::pop_back();
        if (c && c->running.fetch_sub(1) == 1 && c->turnWaiters.load() > 0) {
            std::lock_guard<std::mutex> lk(c->turnM);
            c->turnCv.notify_all();
        }
    }
    void clear() { while (!empty()) pop_back(); }   // (a pooled worker's next job)
};

long long nowMicros(); // steady_clock microseconds — the gather probe's budget clock

class Interpreter {
    friend struct RatNumHooks;   // RatNum.cpp: the recorder wraps evalAssign and evalBinary
public:
    Interpreter();
    int run(Program& prog);
    void setArgs(std::vector<std::string> a);   // …and binds @*ARGS, as a run does (InterpreterBinding.cpp)

    // evaluation
    Value eval(Expr* e);
    // `base[key]` / `base{key}` over two VALUES, adverbs included; a null key is the zen slice (SubscriptCurry.cpp)
    Value subscriptOn(const Value& base, const Value* key, bool hash, const std::string& adverb, bool asParameter = false, bool coreOnly = false);
    Value dimsGet(const Value& base, ValueList keys);              // compiled `@a[$i; $j]`
    Value dimsSet(Value& base, ValueList keys, const Value& rhs);  // …and `@a[$i; $j] = …`
    // the read a VarExpr of that name is, in the running scope (compiled `&Foo::bar`, `&CORE::say`);
    // `marks`: 1 pkgSymbol, 2 viaPseudoPkg, 4 processScoped, and the node's pseudoPkg
    Value varNamed(const std::string& name, unsigned marks = 0, const std::string& pseudoPkg = "");
    Value* lvalueOf(Expr* e) { return lvalue(e); }   // for native module bodies (AotModules.cpp)
    // `sink`: the statement's value is discarded (loop bodies etc.), so an
    // assignment need not materialize its (possibly large) result — skips the copy.
    Value exec(Stmt* s, bool sink = false); // returns last value (for implicit return)
    // The declaration kinds exec hands off, so their locals are not charged to
    // its frame — and through it to the depth of every Raku recursion. See the
    // definition in InterpreterModules.cpp for why noinline is load-bearing.
    [[gnu::noinline]] Value execDeclStmt(Stmt* s);
    // The same for eval's construction and lookup shapes — and eval is entered
    // twice per Raku call, so its frame counts double against recursion depth.
    [[gnu::noinline]] Value evalRareExpr(Expr* e);
    // `handOff`: an exception that leaves the block (after its CATCH, LEAVE
    // and the rest) is put there instead of raised — the caller, a block's
    // statement loop, takes it as though caught. See execStmtHanding.
    Value execBlock(Block* b, std::shared_ptr<Env> scope, bool sink = false,
                    std::unique_ptr<HandedError>* handOff = nullptr);
    // execBlock's two halves: a block with no entry or exit work of its own
    // (no phaser, CATCH, named sub or hoisted `my` — every plain loop body)
    // runs its statements on the lean path, everything else on the full one.
    Value execPlainBlock(Block* b, std::shared_ptr<Env> scope, bool sink);
    // execBlock without taking a `succeed`: a block whose OWN statements have a
    // `when` is where one ends (execWhenHome), unless its runner — a loop's,
    // which gives a when-match its own meaning — takes it itself
    Value execBlockBare(Block* b, std::shared_ptr<Env> scope, bool sink = false,
                        std::unique_ptr<HandedError>* handOff = nullptr);
    // …and execBlock for a block that holds state (blockHoldsState): the
    // state starts afresh with this entry
    bool blockHoldsState(Block* b);
    [[gnu::noinline]] Value execBlockOwnState(Block* b, std::shared_ptr<Env> scope, bool sink,
                                              std::unique_ptr<HandedError>* handOff);
    [[gnu::noinline]] Value execWhenHome(Block* b, std::shared_ptr<Env> scope, bool sink,
                                         std::unique_ptr<HandedError>* handOff);
    // exec's `for` arm, out of exec's frame (see the definition)
    [[gnu::noinline]] Value execForStmt(Stmt* s, bool sink);
    [[gnu::noinline]] Value execGivenStmt(Stmt* s, bool sink);   // …and its `given` arm
    // eval's MethodCall arm and its VarExpr arm past the common read, out of
    // eval's frame the same way
    [[gnu::noinline]] Value evalMethodCallExpr(Expr* e, Value* handedInv = nullptr);
    [[gnu::noinline]] Value evalVarExpr(Expr* e);
    // callCallableRaw's lean half, for a plain sub called plainly (see
    // plainSubShape and the entry test in callCallableRaw)
    Value callPlainSub(const Value& codeVal, Callable& c, ValueList& args, bool ownFrame, const std::vector<ExprPtr>* topicArgs = nullptr);
    // (BindPlan.cpp) a bare block's `$_` is its argument: which one, and what the block left in it put back
    Expr* rawTopicArg(const std::vector<ExprPtr>& argExprs, Value& topic, const Env& frame);
    bool callKeepsArgs(Env* from, const struct Call* call);   // …a sub a bare block calls writes none of its arguments
    Env* callsFrom(Callable& block) { return stateFrameOf(block).get(); }   // …looked up from here
    void rawTopicBack(Env& frame, Expr*& topicArg, const Value& was, const std::shared_ptr<Env>& caller, bool soft);
    void storeTopicBack(const Value& topic, Expr* ae, const std::shared_ptr<Env>& caller, bool soft, std::vector<Value>& keys);
    // (…left by a throw: not a lambda in callPlainSub, whose closure every call would then build)
    void rawTopicLeft(Env& frame, Expr*& topicArg, ValueList& args) { if (topicArg) rawTopicBack(frame, topicArg, args[0], tctx().cur, /*soft=*/true); }
    // (BindPlan.cpp) a parameter typed by a class: which, and whether a value is one;
    // the parameters of a plan that a call did not pass
    unsigned paramObjKind(const Param& p);
    bool paramObjAccepts(const Param& p, const Value& v);
    const struct ClassInfo* classOfTypeName(const std::string& t);   // …and the same of an element type's name
    bool planTakes(const struct BindPlan& bp, const ValueList& args);
    uint64_t bindByPlan(const struct BindPlan& bp, ValueList& args, std::shared_ptr<Env>& env);
    bool laneTakes(const struct BindPlan& bp, Callable& c, const ValueList& args, const std::vector<ExprPtr>* rwArgs, bool judged);
    bool laneTakesCall(const struct BindPlan& bp, Callable& c, const ValueList& args, const std::vector<ExprPtr>* rwArgs, bool judged);   // …not inline
    bool planJudged(const struct BindPlan& bp, const Callable& c, const ValueList& args, bool judged);   // (BindPlan.cpp)
    bool planTakesCall(const struct BindPlan& bp, const ValueList& args);   // the two, not inline: callPlainMethod's
    uint64_t bindByPlanCall(const struct BindPlan& bp, ValueList& args, std::shared_ptr<Env>& env);
    bool blockTakesAtArgs(Callable& c);             // does a called block get an `@_`?
    void fitRetType(const Callable& c, Value& v);   // (its `--> T`)
    bool callPlainMethod(const Value& codeVal, const Value& self, ValueList& args, const std::vector<ExprPtr>* rwArgs,   // invokeMethod's lean lane
                         bool ownFrame, bool whereVerified, ExecContext::BuiltinFallback* fallback, ExecContext& tcx, Value& out);
    // IntKernel.cpp: run a plain sub as an integer kernel; false = nothing ran, take the call path
    bool tryIntKernel(Callable& c, ValueList& args, int callDepth, Value& out);
    // …and a loop statement as a loop kernel (a `for` over lo..hi, a `while`,
    // a C-style `loop` past its init); false = nothing ran, run the loop
    bool loopKernelWaits(Stmt* loop);
    bool tryLoopKernel(Stmt* loop, const std::string& var, long long lo, long long hi, const struct ChainPlan* chain = nullptr);
    // SPEED-PLAN S3a: a `.map`/`.grep` chain over a Range, read whole, as one
    // loop kernel (ChainKernel.cpp); false: run it the ordinary way
    bool tryChainKernel(MethodCall* mc, void* plan, Value& out);
    Value chainOrCall(MethodCall* mc);   // …and the call eval makes of a node that may be one (out of line: eval's frame stays small)
    [[gnu::noinline]] Value execBlockFull(Block* b, std::shared_ptr<Env> scope, bool sink,
                                          std::unique_ptr<HandedError>* handOff);
    // A bare block written as a statement (exec's NK::Block); the rare
    // shapes — a phaser, an END, `{}`, `{*}` — out of its frame.
    [[gnu::noinline]] Value execBareBlock(Block* b, bool sink, std::unique_ptr<HandedError>* handOff = nullptr);
    [[gnu::noinline]] Value execBareBlockRare(Block* b, bool sink);
    // One statement of a block that takes its errors by hand: the error
    // lands in `err` rather than being raised, where that can be done.
    [[gnu::noinline]] Value execStmtHanding(Stmt* s, bool sink, std::unique_ptr<HandedError>& err);
    // A call of the BUILT-IN `die`, and evalCall's for one: its error raised in
    // a frame of its own (see the definition)
    bool plainDieCall(Call* c);
    [[gnu::noinline]] Value execDieStmt(Call* c);
    // A block's CATCH, run for one error (see the definition).
    [[gnu::noinline]] int runBlockCatch(Block* b, Block* catchBlk, RakuError& e);
    [[gnu::noinline]] int runBlockCatch(const std::vector<StmtPtr>& stmts, Block* catchBlk, RakuError& e);
    // Handlers run ahead of the unwinding (see the definitions).
    struct CatchReg;
    struct CatchFence;
    enum class CatchSeen { Fresh, Taken, Passed };
    CatchSeen catchSeen(uint64_t serial, RakuError& e);
    [[gnu::noinline]] int dispatchBeforeUnwind(RakuError& e, bool canResume);
    void markHandlerError(RakuError& e, uint64_t serial);
    [[gnu::noinline]] Value dieDispatching(ValueList& a);
    [[gnu::noinline]] int replayCatchOutcome(RakuError& e);
    [[noreturn]] static void raiseHanded(HandedError& h);
    // What the built-in `die` throws for these arguments.
    RakuError dieError(ValueList& a);
    bool runLoopBody(Block* b, const std::shared_ptr<Env>& scope, const std::string& label = "",
                     bool isFirst = true, bool isLast = true,
                     ValueList* collect = nullptr,
                     const std::function<void()>& rebind = nullptr); // handles redo/next/last + FIRST/LAST; false => last.
                                                    // collect!=null: append each iteration's value (value context)
    void runLoopLast(Block* body, const std::shared_ptr<Env>& scope); // LAST {…} at loop end, in the final iteration's scope
    void runBigRangeFor(ForStmt* fs, const Value& r, const std::string& var, bool ro, bool imm, ValueList* col); // over a BigInt end
    // `hyper for` / `race for`: run `n` iterations of `fs` over worker threads.
    // `bind` defines iteration i's loop variable in its fresh scope (false: no
    // such element any more, skip it); `writeBack`, when given, carries a write
    // through the variable back to the source afterwards.
    using HyperBind = std::function<bool(size_t, const std::shared_ptr<Env>&)>;
    void runHyperLoop(ForStmt* fs, const Value& source, size_t n, const HyperBind& bind, const HyperBind& writeBack,
                      ValueList* collect);
    // The scheduler under every parallel iteration — `hyper for` / `race for`
    // and the `.hyper` / `.race` methods. `n` iterations go out in batches of
    // `batch`, in order, to `degree` workers (0: as many as the machine has
    // cores less one), and this thread waits for them. `worker` runs once on
    // each worker thread and answers that worker's iteration runner:
    // `run(i, out)` runs iteration i, appends what it contributes to `out`
    // (null when nothing is collected) and answers false when a `last` ended
    // the loop there. Collected values come back in source order; a death ends
    // the run and reaches the caller doing X::HyperRace::Died.
    using ParIter = std::function<bool(size_t, ValueList*)>;
    void runParallel(size_t n, size_t batch, size_t degree,
                     const std::function<ParIter()>& worker, ValueList* collect);
    // `.map` / `.grep` on a HyperSeq or RaceSeq (what `.hyper` / `.race`
    // answer), over runParallel. False when the call has to stay serial — it
    // has then run nothing, and the caller takes the ordinary path.
    bool hyperSeqCall(const Value& inv, const std::string& m, ValueList& args,
                      const ValueList& items, Value& out);
    // The `:batch` / `:degree` a HyperSeq was given (-1 where it was not), and
    // the same given to a list that carries them on.
    std::pair<long long, long long> hyperCfgOf(const Value& v);
    void hyperCfgSet(Value& v, std::pair<long long, long long> cfg);
    // Native kernels for hyper operators over plain machine numbers, split
    // over threads when the operands are long (InterpreterRegex.cpp). Each
    // answers false, having changed nothing, for anything it cannot answer
    // exactly as the generic path would — which then runs.
    bool hyperNumericInfix(const std::string& op, const Value& l, const Value& r,
                           bool strictL, bool strictR, Value& out);
    bool hyperNumericMethod(const Value& inv, const std::string& m, const ValueList& args, Value& out);

    // calling
    // `whereVerified`: the multi dispatcher already evaluated this candidate's
    // `where` constraints in scoreCandidate and they passed, so bindParams must
    // not evaluate them a SECOND time. Only the two dispatch sites pass it; a
    // candidate invoked directly (`&f.candidates[0](-1)`) never went through
    // scoring, so it keeps the bind-time check that is its only guard.
    Value callCallable(const Value& codeVal, ValueList args, const std::vector<ExprPtr>* rwArgs = nullptr, bool ownFrame = false, bool arityCheck = false, bool whereVerified = false);
    bool fatalHere() const; // is the current scope under `use fatal`?
    Value* pkgRelativeRoutine(const std::string& name); // `Q::f` from inside package P: P::Q::f
    void checkUndeclaredCalls(const std::vector<StmtPtr>& stmts, bool unit = false); // `nope()` refused before running
    // `R.^candidates`: one type object per declaration of R's role group, each
    // carrying its declaration (RoleCandidateRef in ext) so `.WHY` can tell them apart
    Value roleCandidates(ClassInfo* ci);
    std::string docModeText(); // what `--doc` prints: $=pod through Pod::To::Text
    void checkReturnInDynamicScope(uint64_t lexicalFrame); // a return whose routine has already exited dies
    bool lexicalRoutineLive();                             // …that routine is still running (or there is none)
    bool routineEnvRunning(const Env* routineEnv);         // …this activation of a routine is (null: none)
    // what a program BOUND into the setting: `$CORE::_ := 50` (the `&` names
    // go to builtinRefs_, where `&none` finds them)
    std::unordered_map<std::string, Value> coreVars_;
    // loadModule hook: wrap JSON::Fast's &to-json/&from-json with the native
    // codec (fallback to the module's own subs for uncovered calls)
    void wrapJsonFastExports(Env& moduleEnv);
    // A routine by its sigilled name ("&foo"), resolved from the scope that is
    // executing right now and then outward — what rk_call needs so an extension
    // reaches the module that loaded it (ExtApi.cpp). Null when there is none.
    Value* extFindRoutine(const std::string& sigilName) {
        if (Value* v = tctx().cur ? tctx().cur->find(sigilName) : nullptr) return v;
        return global_ ? global_->find(sigilName) : nullptr;
    }
    // The one-shot CALL REGISTERS: set by a caller immediately before a call,
    // consumed at callCallableRaw's entry. `static thread_local`, like the
    // redispatch chain — as plain members they were written by EVERY call on
    // EVERY thread, which was ThreadSanitizer's top report (2,761 lines on a
    // zero-sharing program) when the t/stress/ suite first ran under TSan.
    // The set→consume window is contiguous within one thread, so thread-local
    // is exactly their semantics.
    //
    // The one-shot registers a CALL consumes (topicWriteback, pendingRwSlots,
    // pendingArgWriter, noAutothread, loopPhaserCtl, forceRoutineFrame) are
    // ExecContext members, for the same per-thread reason — see there.
    //
    // The consumed topicWriteback, re-exposed to a BUILTIN callable for the
    // duration of its run (builtins have no env for the $_ copy-back) — the
    // `++*` WhateverCode writes the driver's aliased element through it.
    RAKUPP_CONSTINIT static thread_local Value* builtinTopicWB_;
    // A WhateverCode builtin that steps or assigns its argument (`*++`,
    // `* += 2`) writes argument i back through this: set from the call's
    // argument EXPRESSIONS (`$c($x)` bumps $x), or handed down one-shot by a
    // composed curry (`*++ + *--`) as ExecContext::pendingArgWriter, re-indexed.
    using ArgWriter = CallArgWriter;
    RAKUPP_CONSTINIT static thread_local const ArgWriter* builtinArgWriter_;
    // one-shot: the next `gather` is the operand of `lazy` — it runs nothing
    // until pulled (no probe)
    RAKUPP_CONSTINIT static thread_local bool deferGather_;
    // one-shot: the next applyArith does NOT Whatever-curry. Currying is
    // SYNTACTIC on Rakudo — only a literal `*` written in the expression
    // composes — and a Whatever that arrives as a VALUE (a `when` topic, the
    // argument a `where` clause checks, an element a matcher tests, what a
    // variable holds) is an ordinary object that `Pair.ACCEPTS` simply declines.
    // applyArith sees values only, so the callers holding one raise this
    // through smartmatchValue() — and evalBinary raises it for ANY operator at a
    // site where no `*` is written, which is how `my $c = * > 100; $c eqv True`
    // answers False rather than composing one more time.
    RAKUPP_CONSTINIT static thread_local bool valueSmartmatch_;
    // A regex match run on the CALLER's behalf rather than by the caller: an
    // eigenstate of a junction that is collapsing to a Bool, or the pattern
    // `.grep`/`.first` was handed. Rakudo leaves `$/` untouched by those —
    // `'abc' ~~ any(/(a)/, /(b)/)` answers True and `$/` stays undefined, where
    // we used to leave whichever eigenstate ran last (or, since the collapse
    // short-circuits, ran first). setMatchVar honours this flag, so ONE guard at
    // the call site covers the dozen publication points inside regexMatch
    // instead of a save/restore around each.
    //
    // It must never wrap USER code: `.grep({ $_ ~~ /a/ and ~$/ })` is the
    // caller's own match inside its own block, and suppressing that would break
    // a `$/` read the program is entitled to. Guard the regexMatch call, not the
    // loop that may also invoke a Callable.
    // The names a `constant` declaration has bound. A constant's value is known
    // when the regex that interpolates it is compiled, so it takes part in the
    // longest-token match; an ordinary variable's does not (`/ a | b | $y /`
    // with `my $y = 'ab'` matches `a`, with `constant $y` it matches `ab`).
    std::unordered_set<std::string> constantNames_;
    RAKUPP_CONSTINIT static thread_local bool matchVarSuppressed_;
    struct MatchVarGuard {                 // nests and unwinds correctly
        bool saved;
        MatchVarGuard() : saved(matchVarSuppressed_) { matchVarSuppressed_ = true; }
        ~MatchVarGuard() { matchVarSuppressed_ = saved; }
    };
    Value smartmatchValue(const std::string& op, const Value& l, const Value& r);
    // `$x ~~ Int` / `when Pair` with a plain built-in value against a CORE type
    // object: the answer depends on the value's kind and the type's name alone,
    // so it is kept per symbol generation (MethodCallEntry.cpp). True when
    // `out` holds the answer; false leaves the match to the caller.
    bool typeMatchMemo(const std::string& op, const Value& l, const Value& r, Value& out);
    std::atomic<uint64_t> typeMatchMemo_[64][22] = {};
    // …and `.isa(Int)` on such a value, from methodCall's first arms (Builtins.cpp)
    // The same of a user class's instances, and what else their class answers
    // for them (ClassLanes.cpp)
    bool classMatchMemo(const std::string& op, const Value& l, const Value& r, Value& out);   // `$obj ~~ P`
    bool classIsaMemo(const Value& inv, const Value& type, Value& out);
    bool termNamesType(const NameTerm* nt);
    const Value* boundTypeTerm(const NameTerm* nt);   // …and the type object the scope has for it, where it lies
    // SPEED-PLAN S1: a sealed name's look-up (Call/NameTerm::sealedName). The first one
    // walks the scopes as Env::find does; when it found the name in the program's
    // root scope, the node keeps that slot and every later look-up reads it.
    Value sealedTypeTerm(NameTerm* nt);   // …a sealed type name as an expression (ClassLanes.cpp)
    Value* sealedLookup(PublishedOnce<Value*>& memo, const std::string& name) {
        if (Value* s = memo.get()) return s->deref();
        Env* owner = nullptr;
        Value* raw = tctx().cur->findRaw(name, &owner);
        if (!raw) return nullptr;
        if (owner == global_.get()) memo.publish(raw);
        return raw->deref();
    }
    static signed char metaAskShape(const MethodCall* mc);   // `.WHAT`, `.DEFINITE`, `.^name`: 2, else 0
    Value metaAskCall(MethodCall* mc);
    bool whatIsTypeShape(const Binary* b);   // `$obj.WHAT === P`
    Value whatIsType(Binary* b);
    // Built-in methods of a plain Str, Array or Hash, answered without the method chain (CoreLanes.cpp)
    static signed char leanWithLane(const MethodCall* mc);
    Value coreLane(unsigned id, const Value& inv, const Value* a0, size_t nargs, bool& taken);
    Value coreLaneCall(MethodCall* mc, const Value& inv, bool& taken);                                        // …from the call site
    int coreLaneSite(MethodCall* mc, Value& out);                                                             // …with the invocant read where it stands
    Value coreLaneNamed(unsigned id, const Value& inv, const std::string& m, const ValueList& args, bool& taken);   // …from methodCallEntry
    bool valueOrKey(const MethodCall* mc, const Value& inv, Value& out);   // …and an enum member's or a Pair's `.value`, `.key`
    std::optional<Value> methodCallEntry(const Value& inv, const std::string& m, ValueList& args,
                                         const std::vector<ExprPtr>* rwArgs);   // (MethodCallEntry.cpp)
    // `Uni.encode` and the `Unicode` class (#251, #252), from methodCallPart2 (MethodCallEntry.cpp)
    std::optional<Value> unicodeMethod(const Value& inv, const std::string& m, const ValueList& args);
    bool isaMemo(const Value& inv, const std::string& m, const ValueList& args,
                 const std::vector<ExprPtr>* rwArgs, Value& out);
    std::atomic<uint64_t> isaMemo_[64][22] = {};
    // The type a declaration is handing to its metaclass's `new_type` hook, if
    // one is running. That hook reaches its base with `callsame`, and the base
    // is `Metamodel::ClassHOW.new_type`, whose job is to CREATE the type — so
    // left to itself it hands the metaclass a fresh anonymous class instead of
    // the one being declared, and everything the hook then adds lands on a type
    // nothing else can see. While this is set, the built-in answers it.
    static thread_local std::string declaringType_;
    // depth of live CATCH handlers: .resume outside any handler dies catchably
    // (a bare ResumeEx with nothing to absorb it would reach std::terminate)
    int catchDepth_ = 0;
    // (supplyCloseStack_ is gone: on-close callbacks now live ON the owning
    // ReactCtx / SupplyTapCtx. As a plain member the stack was shared across
    // worker threads — two concurrent reacts corrupted it (the syntax.t
    // crash); as a thread_local it cost loopsum 6% by reshuffling macOS TLV
    // layout under the interpreter's hot thread-locals. The context object
    // travels with the block, is already thread-correct, and is free.)
    Value callCallableRaw(const Value& codeVal, ValueList args, const std::vector<ExprPtr>* rwArgs, bool ownFrame = false, bool arityCheck = false, bool whereVerified = false); // no wrap layer
    Value callNonCode(const Value& codeVal, ValueList args, const std::vector<ExprPtr>* rwArgs);   // its arm for an invoked non-Code
    // rwArgOff: how many leading `args` entries have no matching `rwArgs` expression
    // — 1 for a NativeCall METHOD, whose invocant is prepended as C's first argument.
    Value callNative(Callable& c, ValueList& args, const std::vector<ExprPtr>* rwArgs = nullptr,
                     size_t rwArgOff = 0); // `is native` C FFI
    // NativeCall pointer helpers: a live Pointer / CArray return holds a raw
    // address whose deref/element access reads native memory.
    Value ncMakePointer(const std::string& type, void* p);   // Pointer / Pointer[T]
    Value ncMakeLiveCArray(const std::string& type, void* p);// CArray[T] over native memory
    static int ncElemSize(const std::string& ofType); // byte width of a CArray element (pointers are 8)
    static bool ncIsPointerElem(const std::string& ofType); // element is itself a pointer (Pointer/Str/CArray)
    Value ncPtrElem(Value el, const std::string& of, const Value* arr = nullptr, long long index = 0);
    static Value ncReadElem(long long addr, const std::string& ofType, long long index); // read one native element
    static void ncWriteElem(long long addr, const std::string& ofType, long long index, const Value& val);
    // An element of a struct's own `has CArray[T]` member, at the address the
    // layout gives and without the handle `$m.values` makes (NativeCallFields.cpp)
    bool ncMemberArray(Expr* base, long long& addr, std::string& of);
    bool ncMemberElemAssign(Index* ix, Expr* value, Value& out);
    bool ncMemberElemRead(Index* idx, Value& out);
    Value ncElemNumber(const Value& val, bool sgn, bool isFlt);   // the number a number element stores for val, or its refusal
    // A CArray[Str] slot holds a char*, so the ARRAY has to own the string it
    // points at. Answers the address of an owned copy, retained on the array
    // Value's `ext` (shared by every copy of it, so it lives as long as the
    // array does). 0 for an undefined value — C's NULL.
    static long long ncOwnStrElem(Value& arr, const Value& v);
    // A CArray of a CStruct / CUnion / CPointer CLASS holds POINTERS to its
    // members, as Rakudo's does: `CArray[N-Error]` is C's `GError **`. The class
    // the element type names, or null for a native scalar, Str, Pointer, CArray.
    std::shared_ptr<ClassInfo> ncElemClass(const std::string& ofType);
    // `el` is what ncReadElem answered for slot `index` of a CArray of `ofType`
    // (`arr` is the byte-backed array, or null for a live one). A class element
    // comes back as a member of that class — NULL as its type object, the
    // object stored there as itself — and anything else as it was.
    Value ncClassElem(Value el, const Value* arr, const std::string& ofType, long long index);
    // Remember the object just stored at `index` (or forget it, for a type
    // object), on the array's `ext` beside ncOwnStrElem's strings.
    static void ncKeepClassElem(Value& arr, long long index, const Value& v);
    // An element of a CArray built here (its bytes are the Value's string), as
    // `$c[i]` and `.AT-POS(i)` read it: past the end, the element type's empty
    // value (0 for a number, the type object for a Str or a class). And the
    // store `$c[i] = v` and `.ASSIGN-POS(i, v)` make, growing the array.
    Value ncLocalAt(const Value& arr, long long index);
    void ncLocalAssign(Value& arr, long long index, const Value& v);
    // NativeCallElems.cpp: `$c[i]` read for a CArray of either kind; the
    // container `base[index]` names (a Proxy onto the element; null for any
    // other base), and `=` to that element; and what a CStruct's member names
    // (a Proxy onto a number field). ncCArrayKeepInit: the array's `ext`, made before a copy.
    Value ncElemAt(const Value& arr, long long index);
    Value* ncElemPlace(Value* base, Expr* index, bool reach);
    bool ncElemAssign(const Value& proxy, const Value& v);
    static bool ncIsPlace(const Value& v);   // is v the Proxy onto an element or a field
    void ncFieldWritable(const Value& obj, const std::string& name);   // a field without `is rw` refuses a store from outside
    Value* ncMemberPlace(const Value& obj, const std::string& name, bool reach, bool priv);
    static void ncCArrayKeepInit(Value& arr);
    static std::string ncResolveTypeAlias(ClassInfo* ci, const std::string& t); // `constant my_bool = int8` → "int8"
    void ncStoreStructField(Value& inv, const std::string& field, const std::string& type, long long off, const Value& rhs);
    // InterpreterCalls.cpp: an index counted from a CArray's end, a store by a list of indices, `op=`/`++` on a struct's number field
    long long ncLocalIndex(const Value& arr, const Value& key);
    bool ncKeyedAssign(Value& arr, const Value& key, const Value& v);
    bool ncFieldUpdate(const Expr* target, const std::string& op, const Expr* rhsE, bool postfix, Value& out);
    static std::string ncLibNameOf(const Value& r); // `is native(('cairo', v2))` → libcairo.2.dylib
    static bool isShadowedModule(const std::string& name); // rakulib/ names that beat an ecosystem copy
    // DATA-PLAN P6: `use Data::Native` and the `**::Native` names are answered
    // by the COMPILER, so a program on this engine loads nothing for them.
    // Returns true when it answered, false to let the module load normally.
    // Under `requireForm` the list names symbols, and a bare one imports nothing.
    bool dataNativeUse(const std::string& name, const std::vector<std::string>& importArgs,
                       bool doImport, const std::string& verReq, bool requireForm = false);
    Value evalRequire(Unary* u);   // `require` as an expression, or with a computed name
    std::string shadowLibDir_;                             // the binary-relative rakulib/, once found
    std::shared_ptr<ClassInfo> howRoleClsInfo_;            // Metamodel::ParametricRoleGroupHOW, shared by every role
    std::shared_ptr<ClassInfo> howParamRoleClsInfo_;       // Metamodel::ParametricRoleHOW: a role seen from its own body
    std::unordered_map<const void*, Value> roleOwnHows_;    // …one per role declaration, so a mixin into it sticks
    std::shared_ptr<ClassInfo> howCurriedClsInfo_, howConcreteClsInfo_;   // …CurriedRoleHOW (R[Int]), …ConcreteRoleHOW
    std::unordered_map<std::string, Value> typeHowCache_;   // a pun's / a concretization handle's .HOW, by type name
    std::unordered_map<std::string, ValueList> punArgs_;     // R[Int]'s arguments, by pun name (.^role_arguments)
    // `.^concretization` / `.^mro(:concretizations)`: one handle per (consumer, role as composed)
    std::map<std::pair<const ClassInfo*, const ClassInfo*>, std::shared_ptr<ClassInfo>> concHandles_;
    Value concretizationHandle(ClassInfo* consumer, ClassInfo* role);
    std::string resolveAttrTypeAlias(const std::string& t, const std::string& pkg = ""); // `has GType $.x` with `constant GType = uint64`
    std::string typeAliasIn(const std::string& t, Env* scope);   // `constant Alias = Foo::Bar` → "Foo::Bar", as `scope` sees it
    std::string retTypeAliased(const Callable& c);              // c's declared return type, an alias resolved in its closure
    Env* declScopeOf(const Callable& c);                         // the scope c's signature was written in (a compiled routine's: the running one)
    std::shared_ptr<ClassInfo> ncInlineClass(const std::string& type); // the struct a `HAS` member inlines
    // True once any class has declared a `HAS` member. The assignment path
    // consults it before looking for an inline-struct view, so a program with no
    // such member never pays the extra invocant evaluation that lookup needs.
    bool haveInlineAttrs_ = false;
    static long long ncFieldOffset(ClassInfo* ci, const std::string& field, std::string& type); // CStruct field byte offset
    // `$s.field` on a native-backed CStruct/CUnion with no method of that name:
    // the field's value, read from native memory; nothing when it is not one
    std::optional<Value> ncStructFieldGet(const Value& inv, const std::string& m, bool field = false);   // field: `$!m`, whatever methods there are
    Value ncAllocStruct(const std::shared_ptr<ClassInfo>& ci);   // a zeroed struct in native memory (NativeCallFields.cpp)
    bool ncAttrSet(Value& obj, const std::string& name, const Value& v);
    static long long ncStructSize(ClassInfo* ci);   // CStruct total padded size
    static long long ncStructAlign(ClassInfo* ci);  // …and the alignment it imposes on its container
    // Width + alignment one member contributes (a `HAS` member is the inner struct itself)
    static void ncMemberLayout(const ClassAttr& a, const std::string& at,
                               long long& w, long long& align);
    static long long ncRawAddr(const Value& v); // extract a raw pointer from a native value (0 if none)
    Value cglobal(const std::string& lib, const std::string& sym, const std::string& type); // C global variable
    std::string ncGuessLibraryName(const std::string& lib); // the file `is native(lib)` would dlopen
    // Machine words, not `long`: on Windows `long` is 32 bits, which truncated
    // every pointer argument a C library handed a Raku callback.
    long long runCallback(int slot, long long a0, long long a1, long long a2,
                          long long a3, long long a4, long long a5); // NativeCall callback dispatch
    void runFfiClosure(void* closure, void* ret, void** args); // NativeCall ffi_closure dispatch
    // False on a thread the interpreter never entered — i.e. one the C library
    // made for itself. Such a thread has no lexical scope to run Raku in.
    bool onRakuThread() const { return (bool)tctx().cur; }
    // Is `no strict` in force where we stand? The pragma is lexical, so the
    // answer is "some scope on the way out declared it" — and since this is
    // only ever asked about a name that has ALREADY failed to resolve, the walk
    // costs nothing on any path that works.
    bool noStrictHere() const {
        for (Env* e = tctx().cur.get(); e; e = e->parent.get())
            if (e->strictPragma) return e->strictPragma > 0;
        return false;
    }
    Value spawnTimerWhenever(double secs, Value blk, std::shared_ptr<ReactCtx> ctx); // `whenever Promise.in(N)` timer
    Value spawnIntervalWhenever(double interval, double delay, Value blk,
                                std::shared_ptr<ReactCtx> ctx,
                                std::shared_ptr<TapHandle> handle,
                                Value doneCb = Value()); // Supply.interval ticker
    Value spawnChannelWhenever(Value chan, Value blk, std::shared_ptr<ReactCtx> ctx); // `whenever $channel`
    Value spawnSupplyTimer(double secs, Value blk, std::shared_ptr<SupplyTapCtx> ctx); // same, inside a supply {} block
    void spawnDelayedNative(double secs, std::function<void()> fn); // run fn on a worker after a real delay (Promise.in(N).then)
    void startSocketWriter(std::shared_ptr<struct AsyncSockWriter> w); // send an async socket's queued writes on a worker
    // `whenever $channel { … }` inside a `supply {}` block. The REACT path has
    // had this for a while (spawnChannelWhenever); the supply path fell through
    // to tapSupply(), which cannot tap a Channel and so emitted the Channel
    // ITSELF, once. Log::Timeline's reactor is exactly this shape and printed a
    // stringified Channel onto its socket.
    Value spawnSupplyChannel(Value chan, Value blk, std::shared_ptr<SupplyTapCtx> ctx);
    // Run a whenever block's LAST phasers. A `done` INSIDE one closes the react:
    // it used to hit the catch-all beside these loops and vanish, so `LAST done`
    // ran and the react went on waiting for its other sources. Log::Timeline's
    // client sat out its ten-second timeout after the server hung up.
    // `died`, when given, stops at the first phaser that dies and holds its exception
    void runLastPhasers(const ValueList& lastP, std::shared_ptr<ReactCtx> rctx,
                        std::optional<Value>* died = nullptr);
    Value spawnSupplyInterval(double interval, double delay, Value blk,
                              std::shared_ptr<SupplyTapCtx> ctx); // Supply.interval inside a supply {} block
    // anonymous pun of a parameterized role with `[...]` args bound (P[%h].new / Q[Int].mk)
    Value makeRolePun(ClassInfo* role, const std::string& roleName, ValueList& argv);
    // bind a composed role's `[...]` params into `dest`, so the role's method bodies
    // see them; `argv` may be empty — a bare `does R`/`but R` still binds the DEFAULTS
    void bindRoleParamsInto(ClassInfo* dest, ClassInfo* role, ValueList& argv,
                            const std::shared_ptr<Env>& scope);
    // One parameterization of a parametric role (`does R[Int]`): a copy whose
    // methods close over the parameters' values. Answers `role` itself when
    // there is nothing to bind.
    std::shared_ptr<ClassInfo> concretizeRole(const std::shared_ptr<ClassInfo>& role, ValueList& argv,
                                              const std::shared_ptr<Env>& scope);
    // `bodyScope`: the role body's own scope, and `concScope` the scope one
    // parameterization's generic statements ran in — a method that closed over
    // the first closes over the second instead (see runGenericRoleBody)
    void recloseRoleMethods(const std::shared_ptr<ClassInfo>& conc, Env* bodyScope = nullptr,
                            const std::shared_ptr<Env>& concScope = nullptr);
    // A parametric role body's GENERIC statements — the ones that use a role
    // parameter, directly or through a name another generic statement declared —
    // run once per parameterization, with the parameters bound, in a scope of
    // their own (Rakudo runs the whole body per composition). Decided once per
    // declaration: `generic[i]` marks cd->body[i]; `names` is the tainted set
    // (the parameters and every name the generic statements declare).
    struct GenericRoleBody {
        std::vector<char> generic;
        std::set<std::string> names;
        std::set<std::string> groups;   // multi/proto/`my method` names declared again per parameterization
        std::set<std::string> lexicals; // the variables generic statements declare (pre-declared, unset, in the body)
        bool any = false;
    };
    std::map<const ClassDecl*, GenericRoleBody> genericRoleBodies_;
    // A role body's statements that act on the CONSUMING class (`::?CLASS.HOW
    // does M`, `::?CLASS.^add_method(…)`): Rakudo runs a role body per
    // composition, so these wait for each class that composes the role rather
    // than running once, at the declaration, on the role. `mask[i]` marks
    // cd->body[i] (see roleClassStatements / runRoleClassStatements).
    std::map<const ClassDecl*, std::vector<char>> roleClassStmts_;
    const std::vector<char>& roleClassStatements(const ClassDecl* cd);
    void runRoleClassStatements(ClassInfo* cls, const std::string& clsName);
    std::deque<Value> roleClassSelf_;   // the `self` each such run reads ::?CLASS from
    std::set<const ClassInfo*> rolePunsRun_; // roles constructed as their own pun, statements run
    const GenericRoleBody* genericRoleBody(const ClassDecl* cd);
    void scanRoleBody(const ClassDecl* cd, GenericRoleBody& g, bool byClass);
    void runRoleStatements(const std::shared_ptr<Env>& env, ClassInfo* role, const GenericRoleBody& g, ClassInfo& made);
    // The same for `::?CLASS`: a role body's declarations made per composing
    // class (RoleBodyPerClass.cpp)
    struct RolesForClass {
        std::map<const ClassInfo*, std::shared_ptr<ClassInfo>> roles;
        std::map<Env*, std::shared_ptr<Env>> scopes;
    };
    std::map<const ClassDecl*, GenericRoleBody> classRoleBodies_;
    const GenericRoleBody* classRoleBody(const ClassDecl* cd);
    std::shared_ptr<ClassInfo> roleForClass(const std::shared_ptr<ClassInfo>& role, RolesForClass& done);
    void recloseOver(ClassInfo* c, const std::map<Env*, std::shared_ptr<Env>>& scopes);
    void runRolesForClass(ClassInfo* cls, const std::string& clsName);
    // Runs `role`'s generic statements for the parameterization `conc`, whose
    // roleParamBindings are already bound. Makes conc->declEnv that scope.
    // Answers false when the role has none.
    bool runGenericRoleBody(const std::shared_ptr<ClassInfo>& conc, ClassInfo* role);
    // While a parameterization's generic statements run: the tainted names, so a
    // class declared there whose parent parameterization uses one is that
    // class's own instance (`class A is Array[T]` in R[Int] is R::G::A[Int]).
    // (per thread: parameterizations may run in parallel `start` blocks)
    RAKUPP_CONSTINIT static thread_local const std::set<std::string>* roleInstNames_;
    // `has @.a is SomeArray` / `has %.h is SomeHash`: the container class as the
    // scope in view names it (a lexical or package-relative name resolved to its
    // registry name), and — when the attribute declares no type of its own — the
    // element type a class `is Array[Int]` gives it.
    void applyContainerElemType(ClassAttr& a);
    void concretizeInnerRoles(const std::shared_ptr<ClassInfo>& conc, ClassInfo* role);
    // `inv.R::m` for a parametric R: the parameterization of R the invocant's
    // type composed (null when it composed none that can be told apart)
    ClassInfo* qualifiedConcretization(const Value& inv, const std::string& roleName);
    ClassInfo* qualifiedConcretizationFrom(ClassInfo* start, const std::string& roleName);
    bool valueBoundVar(const std::string& name);   // `$x := <value>` last bound it (see evalAssign)
    // A Seq is read once (SeqToken, Value.h). How the language uses one:
    // ITERATE reads it (a second time is X::Seq::Consumed), SINK reads it and
    // never complains, CACHE keeps its values (and complains if it was read
    // already), PEEK only asks whether it was read.
    enum class SeqUse { Iterate, Sink, Cache, Peek };
    void seqUse(const Value& v, SeqUse how);
    // A method call's result that is a Seq gets a token of its own (unless it
    // already has one that is not the invocant's)
    // (inline: every method call's result comes through here, and only a list
    // leaves the first test)
    static void seqMint(Value& r, const Value& inv) {
        if (r.t == VT::Array && r.isList) seqMintList(r, inv);
    }
    static void seqMintList(Value& r, const Value& inv);
    // Live-Supply transform chain: run one emitted value through a tap's chain of
    // grep/map/head/… steps. Returns the values to forward; sets `complete` when the
    // chain has finished (head/first reached its limit) so `done` should fire.
    // `flush` drains the chain's stream-splitting buffers (`.lines`/`.words` hold a
    // partial piece between messages) with no new input — run it when the source is done
    // `died`: a step whose code dies quits the stream there; the values that came
    // out before are still returned (without it, the error is thrown).
    ValueList applyTapChain(Value& tap, const Value& in, bool& complete, bool flush = false,
                            std::optional<RakuError>* died = nullptr);
    // Same chain, but for a KIND-based live supply (interval/signal/async-read):
    // those have no tap record to hang the chain on, so it rides on the Supply
    // value and this wraps the consumer block with it. See the definition.
    // (`quitCb`: a tap's own, told when a step dies)
    Value wrapSupplyChain(const Value& supply, Value consumer, Value quitCb = Value());
    Value callBuiltin(const std::string& name, ValueList args); // invoke a named builtin (used by codegen)
    // Whether the built-in `name` is wrapped (`&abs.wrap({…})`): a call that goes
    // straight to the built-in's function must ask, and go through the wrapper
    // stack when it is. One test, for every route that skips the general call.
    // Until a program wraps something (g_anyWrap, the two .wrap sites) it is a load.
    bool builtinWrapped(const std::string& name) const {
        if (!g_anyWrap.load(std::memory_order_relaxed) || builtinRefs_.empty()) return false;
        auto rit = builtinRefs_.find(name);
        return rit != builtinRefs_.end() && rit->second.code() && !rit->second.code()->cold().wrappers.empty();
    }
    // The ONE stable Callable for a builtin, minted on demand. Both
    // `&::('rakupp-md5')` and the `&md5` that `use Data::Native <digest>`
    // exports hand out this object, so comparing against it is how a primitive
    // recognises one of its own siblings passed as `&hash` — by identity, never
    // by name, or a user's own `sub sha256` would be mistaken for ours.
    const Value* builtinRef(const std::string& name);
    // Same, but with the INTERPRETER's resolution order: a routine bound in the
    // environment wins over the built-in of that name (evalCall's
    // `find("&"+name)` before the builtin table). Codegen emits this for the
    // names a `use`d module exports — an `is export`ed `sub val` has to beat the
    // built-in `val` in compiled code exactly as it does in the interpreter.
    Value callEnvFirst(const std::string& name, ValueList args);
    Value callEnvFirstAmp(const std::string& ampName, ValueList args);   // …given `&name`, as compiled call sites keep it
    Value envAmpOr(const std::string& ampName, const Value& fallback);   // the env's `&name` itself, else fallback
    Value infixCallable(const std::string& bare);   // `&infix:<op>` of a built-in op (evalVarExpr's)
    // …each through the slot a native module routine bound at entry, when it has one (rtAotOuterOpt)
    Value envAmpOrAt(Value* slot, const std::string& ampName, const Value& fallback);
    Value callAmpAt(Value* slot, const std::string& ampName, ValueList args);
    Value rtNameTermAt(Value* slot, Value* amp, const std::string& n);
    // a module closure's by-name call: the routine its scope bound, else the builtin (#307)
    Value callAmpOrB(Value* slot, const BuiltinFn* f, const char* name, ValueList args);
    // Resolve a builtin's function once (at compiled-program startup) so call
    // sites can go through the pointer directly, skipping callBuiltin's
    // per-call name hash + map lookup. Null when the name is not a registered
    // builtin (e.g. a module-loaded routine) — the call site then falls back
    // to the full callBuiltin path. Pointers into builtins_ stay valid: the
    // map is populated once in the constructor and never erased.
    static bool coreRoutineName(const std::string& name);   // a routine of the setting (`abs`, `ok`), not a term of it (`pi`, `rand`): the parser's question
    const BuiltinFn* builtinPtr(const std::string& name) const {
        auto it = builtins_.find(name);
        return it == builtins_.end() ? nullptr : &it->second;
    }
    Value seqOp(Value l, Value r, bool exclusive); // the `...` sequence operator (also used by codegen)
    Value seqDropSeed(Value seq); // `^...`: the sequence without its first element, lazy or not
    // can sinking `r` do anything (sinkValue)? A plain value costs a compare or two
    static bool sinkMatters(const Value& r) {
        return (r.t == VT::Hash && !r.hashKind.empty()) || (r.t == VT::Array && r.ext()) || r.t == VT::Object;
    }
    void sinkValue(const Value& r);                 // sink a discarded value: Failure detonates, a failed Proc throws
    void sinkReturnedValue(const Value& r);         // ...and a routine's returned value (MAIN's): also runs a user `sink`
    void sinkDiscarded(const Value& r);             // ...and a block's value its taker drops (a tap's, a matched `when`'s)
    // `...` is list-associative: `1 ... 5 ... 1` and `'A'...'Z', 'a'...'z'` are ONE
    // operator over a list of lists. Each group's first element closes the previous
    // segment; the rest is emitted verbatim and seeds the next. Shared with codegen.
    Value seqOpGroups(Value seed, const std::vector<ValueList>& groups,
                      const std::vector<char>& exclEnd, bool exclSeed);
    std::vector<long long> evalShapeDims(Expr* shape); // `my @a[2;3]` dimension list
    Value rtGather(Value blockClosure); // gather with probe-and-double laziness (native codegen)
    // Emit text for say/print/put/note: route through a user-overridden $*OUT/$*ERR
    // (call its .print), else write to the real stream.
    Value ioEmit(const std::string& s, const char* dynVar, bool toErr);
    Value getArgs(); // @*ARGS as a List value (used by codegen)
    Value liveArgs(); // …the current @*ARGS variable (a program may assign it)
    void syncEnvToProcess(); // push %*ENV into the real process environment, so children inherit it
    // $*ARGFILES, made once per @*ARGS (see its resolver)
    Value argFilesCache_; std::string argFilesKey_; std::mutex argFilesMu_;
    bool catHandleLoading_ = false; // IO::CatHandle's Raku source is being compiled (first use)
    bool notificationLoading_ = false; // …and IO::Notification's
    void loadIoNotification();
    Value supplyStableCode_, supplyDelayedCode_;   // Supply.stable / .delayed, compiled on first use
    Value supplyMapCode_, supplyGrepCode_, supplyDoCode_; // on-demand Supply.map / .grep / .do, likewise
    Value handleSupplyCode_;   // $fh.Supply(:size), likewise
    Value dynVar(const std::string& name);
    Value rakuIntrospection(bool compiler); // $*RAKU / $*RAKU.compiler // $* / $? magical variables (used by codegen)
    Value& dynVarRef(const std::string& name); // assignable dynamic-var slot (used by codegen)
    Value& dynVarWrite(const std::string& name); // …a write: what nothing declares is GLOBAL's, else NotFound
    Value& laxVarRef(const std::string& name); // `no strict` auto-vivified slot (used by codegen)
    // $*var resolution in PROPER dynamic order: the current frame's own
    // declaration first (its env chain up to the enclosing routine activation,
    // inclusive), then each caller frame innermost-out with the same bound.
    // Static like tctx() itself — everything they consult is thread-local.
    static Value* findDynamicSlot(const std::string& name);
    static Value* dynStackFind(DynStack& ds, const std::string& name);
    static Value* dynCallerFrame(Env* e, const std::string& name, const Env* stop, bool mark);
    static Value* dynRawSlot(const std::string& name, const Value* held);
    // …then the historical lenient fallbacks (full closure chains), so nothing
    // resolvable before the ordering fix became unreachable. Reads AND writes
    // go through this one resolver.
    static Value* findDynamicLenient(const std::string& name);
    Value* findDynamicViaGlobal(const std::string& name); // DYNAMIC:: order: callers, GLOBAL, PROCESS
    // A `*`-twigil name nothing declares is X::Dynamic::NotFound, not `Any`:
    // a read answers the armed Failure, a write (and `temp $*x = …`, which
    // assigns through lvalue) throws. isBuiltinDynamic exempts the names the
    // ENGINE provides, which have no container until someone writes one.
    static bool isBuiltinDynamic(const std::string& name);
    Value dynNotFound(const std::string& name);                   // the Failure a read answers
    [[noreturn]] void dynNotFoundThrow(const std::string& name);  // …and what a write does
    Value dynMiss(const std::string& name);       // …after GLOBAL's: `%*X` reads `%GLOBAL::X`
    Value* dynMissSlot(const std::string& name);  // (the write's: GLOBAL's slot, else the throw)
    std::unordered_set<std::string> globalPkgVars_;   // what IS GLOBAL's in global_ (dynMiss)
    // The working directory as the program sees it: an active `my $*CWD`
    // binding wins, then the logical name chdir/indir maintain (symlinks stay
    // as spelled, `..` collapses textually — Rakudo's model), then the
    // kernel's getcwd. IO::Path creation captures this into the path's :CWD
    // (Value.ofType), which `.absolute` resolves against.
    std::string cwdName();
    // The ON-DISK spelling of an IO value: a relative IO::Path resolves against
    // its own captured :CWD, not the process directory (Rakudo's model). Every
    // file OPERATION must go through this — stat'ing the raw string sent
    // IO::Path.new($f, :CWD($dir)).e to the wrong directory (BuiltinsSupply.cpp).
    std::string ioFsPath(const Value& v);
    std::string logicalCwd_; // chdir/indir's logical cwd; empty = getcwd rules
    bool attrWhereOk(const void* whereExpr, const Value& v, ClassInfo* cls = nullptr); // `has $.x where {…}` constraint
    bool mainNamedAnywhere(); // %*SUB-MAIN-OPTS<named-anywhere> in force at MAIN dispatch (used by codegen)
    Value mainOption(const std::string& key);
    // Resolve one command-line word against the PROGRAM's scope: true (with the
    // value in `out`) when the name is an enum value there, which is what makes
    // `prog Red` arrive as `Color::Red`. rtMainArgs calls it per argument.
    bool mainArgEnum(const std::string& n, Value& out);
    // The MAIN command-line protocol (pairing, scoring, usage/--help), shared by
    // the interpreter's auto-invoke and compiled binaries. -1 = matched (margs
    // filled); otherwise the exit code, usage already printed.
    int mainProtocol(Value& mainSub, ValueList& margs);
    // A user ARGS-TO-CAPTURE (Getopt::Long exports one) turns @*ARGS into MAIN's
    // arguments: -1 when there is none, else 1 when MAIN binds them and 0 when not
    int userArgsToCapture(const Value& mainSub, ValueList& margs);
    void refreshArgvFromLiveArgs(); // MAIN parses the LIVE @*ARGS, not the process argv
    // --exe: adopt the embedded signature-only AST and define a metadata-rich
    // &MAIN wrapping the compiled entry point; then dispatch through it.
    void registerCompiledMain(const unsigned char* blob, size_t len, Value (*fn)(ValueList&));
    // --exe: a natively compiled program's enum members are C++ statics and are
    // in no Env, so the MAIN command-line reader cannot find them by name the
    // way it does under the interpreter. The generated startup hands them over
    // here instead, and mainArgEnum reads this after the Env and before CORE.
    // The declaration behind the `enum` statement, and behind a natively
    // compiled program's startup, which declares its enums through the second.
    struct EnumSpec { std::string name, ofType; bool isMy = false, isExport = false; };
    Value declareEnum(const EnumSpec& spec, const ValueList& items, Value* typeObj = nullptr);
    void declareCompiledEnum(const std::string& name, const std::vector<std::string>& keys,
                             const std::vector<Value*>& members, const std::string& pod = std::string(),
                             const std::string& podTrail = std::string());
    int runCompiledMain(Value (*fn)(ValueList&));
    // --exe: a program with no MAIN of its own still runs one a module
    // exported into it (#112). A usage exit's status; -1 when there is none or it ran.
    int runImportedMain();
    Value& accessorRef(Value& base, const std::string& name, const ClassAttr** at = nullptr); // $obj.accessor lvalue (used by codegen); `at`: the attribute
    Value& accessorRef(Value&& base, const std::string& name, const ClassAttr** at = nullptr) { return accessorRef(base, name, at); } // (…of an object a call answered: the slot is the object's)
    Value postfixIPub(Value v) { return postfixI(std::move(v)); } // postfix:<i> (used by codegen)
    void rtUse(const std::string& module, const std::string& arg = "",
               bool isNo = false,
               // the `:tag` import arguments — a pragma whose MEANING is in its
               // tags (`use experimental :rakuast`) is otherwise indistinguishable
               // from the bare pragma once codegen has emitted the call
               const std::vector<std::string>& importArgs = {},
               bool isRequire = false); // `use`/`no`/`require MODULE` (used by codegen)
    bool bodyUsesAtUnderscore(const Callable* c);   // does a block's body read @_ (its implicit `*@_`)?
    bool bodyMayUseTopic(const Callable& c);         // may its body, or a parameter's default, touch `$_`? (Interpreter.cpp)
    Value coerceVarValue(const Value& rhs, const std::string& target, const std::string& from,
                         const std::string& nm);   // `my Str(Int(Cool)) $x = …`
    Value* lexInfixLookup(const std::string& op);    // the lexical &infix:<op>, name lookup only
    Value* lexShadowedInfix(const std::string& op, const Value& l, const Value& r); // lexical &infix:<op> shadowing a built-in
    // An operator NAMED `×` `÷` `−` `≤` `≥` `≠` (uniOpWritten) on two values:
    // a user operator of that name, else the ASCII built-in (InterpreterOperators.cpp)
    Value applyUniOp(const std::string& name, const char* builtin, const Value& l, const Value& r);
    // A user `multi infix:<op>` over core operands, judged against the
    // built-in candidate it competes with (see InterpreterBinding.cpp).
    bool userInfixOverCore(const std::string& op, const Value& l, const Value& r, Value& out);
    bool userInfixOverCoreOf(const Value& f, const std::string& op, const Value& l, const Value& r, Value& out, bool* unmodelled = nullptr);
    bool userInfixForOperands(const Value& f, const std::string& op, const Value& l, const Value& r, Value& out);   // an object or enum operand (InterpreterOperators.cpp)
    // …and a metaop's step over `op` as `l op r` written out would take it
    // (a program with no operator of its own steps straight to applyBinOp)
    Value* metaInfixUser(const std::string& op);
    Value metaInfixStep(const Value* uf, const std::string& op, const Value& l, const Value& r) {
        return uf ? metaInfixUserStep(*uf, op, l, r) : applyBinOp(op, l, r);
    }
    Value metaInfixUserStep(const Value& uf, const std::string& op, const Value& l, const Value& r);
    void noteUserInfixCandidate(const std::string& name, const Callable* cand);
    void reviewUserInfixPending();   // after a class or a subset is declared
    Value declInitial(const VarExpr* ve, char sigil); // a declaration's starting value (parameterized types included)
    char elemSmileyOf(const std::string& symbol);
    void checkElemSmiley(const std::string& symbol, const std::string& type, const Value& v, char sm = 0);
    void checkDeclDefault(const std::string& declType, char sigil, const Value& dv, bool attr, char smiley = 0); // `is default(v)` vs the declared type
    Value containerOfExpr(Expr* e);                  // the container an expression denotes, for BIND-POS
    Value rtNameTerm(const std::string& n); // bareword: env value / &call / builtin / type object (used by codegen)
    bool rtStableNameTerm(const std::string& n, Value& out); // …once, for a name codegen proved unbound
    // `Int(x)` / `Str()` / `Int(Any)`: a type name CALLED, once it is known to
    // be no routine (evalCall's coercion arm, and codegen's way into it)
    bool typeCallCore(const std::string& name, ValueList& args, bool parenned, Value& out,
                      const std::vector<ExprPtr>* rwArgs = nullptr);
    Value typeCall(const Value& type, ValueList args, const std::vector<ExprPtr>* rwArgs = nullptr);   // `T(args)`: TypeCalls.cpp
    bool composeArrayItem(Value& a, Value v, ComposerItem it, bool lone, bool fromCommaList, bool slipTail);   // one item of `[…]`
    Value listContext(Value v);   // `@(…)` of a value
    Value hashContext(Value v);   // `%(…)` of a value
    void refuseCtorArgs(const Value& type, const ValueList& args);   // what a built-in's `new` does not take
    Value rtTypeCall(const char* name, ValueList args, bool parenned);
    void registerNamedRegex(const std::string& name, const std::string& pattern, const std::string& kind) {
        namedRegex_[name] = pattern; namedRegexKind_[name] = kind; // (used by codegen)
    }
    // `».&code`; `invExpr` and `argExprs` are what it was written with, when that is known
    Value hyperCodeCall(const Value& inv, const Value& mv, const ValueList& extra, bool allMode = false,
                        Expr* invExpr = nullptr, const std::vector<ExprPtr>* argExprs = nullptr);
    Value scalarAsListIndex(const Value& base, const Value& key, std::string adverb, bool inContainer); // `5[0]`, both tiers
    Value whateverKeySlice(const Value& base);             // `X{*}`: X{X.keys}, both tiers
    Value idxW(const Value& base, Value key, bool isHash); // index with a Whatever/WhateverCode key (@a[*-1], @a[*])
    // What a subscript reads of a lazy list before it indexes: the base as far
    // as the key reaches (all of a finite one for `*-1`, `*`), and a key that is
    // a map or grep over a list that is all there, whole. evalIndex and the
    // compiled subscripts (rtIndexGet, idxW, rtIndexAdverb, rtIndexRef) ask it.
    void readLazyForIndex(const Value& base, const Value& key, bool isHash);
    static void readChainKey(const Value& key);
    // `@a[KEYS] = …` on the resolved container (InterpreterCore.cpp)
    Value sliceStore(Value& base, const Value& keys, ValueList ks, const Value& rv, bool isHash, bool wholeSlice,
                     const std::string& containerName);
    // A write through every element of a SLICE (`@a[0, 1]»++`, `%h<a b> Z= 1, 2`): `f` maps
    // what they hold to what to store, which sliceStore then stores (InterpreterOperators.cpp)
    bool sliceRewrite(Index* ix, const std::function<ValueList(const ValueList&)>& f, Value& out);
    bool sliceTake(Index* ix, const Value& v, Value& out);   // `@a[0, 1] .= m`: what `m` answered goes into the slice
    Value assignListTo(Expr* target, Value vals);   // `target = vals`, the target only borrowed
    Value* slicePlace(Index* ix, Value& keys, ValueList& ks);   // the container a slice stores into and its keys, or null
    // `@a[0, 1] Z= 7, 8`, `%h<a b> X+= 1`, `($p, $q) Z= 1, 2`: a zip or cross of an
    // assignment over each element or container (InterpreterOperators.cpp)
    bool zipCrossAssignEach(struct Assign* a, Value& out);
    // `-> (:$key, :$value)`: the arguments a value binds as against a sub-signature
    // with these named keys (a compiled loop's too), and the keys a signature names
    ValueList subSigCapture(const Value& v, const std::vector<std::string>& keys, bool* list = nullptr);
    static std::vector<std::string> subSigNamedKeys(const std::vector<Param>& sig);
    // grow a lazy list's prefix to >= n elements; kDrainAll reads it to its
    // end, but an endless one only to a million (LazySeqState::mayNotEnd)
    void materializeLazy(const Value& v, size_t n);
    static constexpr size_t kDrainAll = (size_t)-1;
    void drainIfFiniteLazy(const Value& v);         // …all of it, when the list is lazy but finite
    // …and for a reader that needs EVERY element (`.append`, `flat`): a stream or a
    // gather is read to its end too, which drainIfFiniteLazy leaves to a loop that pulls
    void drainWholeLazy(const Value& v) {
        if (!(v.t == VT::Array && v.ext() && v.arr())) return;
        auto* st = static_cast<LazySeqState*>(v.ext().get());
        if (!st->exhausted && !st->infinite && !st->overEndless) materializeLazy(v, kDrainAll);
    }
    // The source a one-argument map or grep reads without a snapshot of it
    // (a plain Array's own elements, an Int Range counted out), or the invocant
    // itself (MethodCallTail.cpp)
    Value lazyChainSource(const Value& inv, const std::string& m, const ValueList& args);
    Value lazyMapOver(const Value& inv, const Value& fn, bool flat = false);     // …and the lazy arms over it, or over any list with a producer
    Value lazyGrepOver(const Value& inv, const Value& pred, char shape = 'v');   // (shape: v values, k indices, K `:kv`, p pairs)
    // The Seq `m` makes of `inv` as a VIEW of it, read as it is read itself
    // (SeqViews.cpp); false when `m` is no view. `items`: the elements of a
    // list that is all there, taken; without them `inv` has a producer.
    bool seqViewMethod(const Value& inv, ValueList* items, std::string_view m, const ValueList& args, Value& out);
    bool foldsFromRight(const Value& f);   // a reducer that is `assoc<right>`
    // Store through an lvalue expression, refusing a readonly container. Used by
    // the `.=` write-backs, which do not go through the assignment operator and
    // so never met its guard.
    Value storeNil(const VarExpr* v, bool sink);   // `$x = Nil`, for the stores that are no plain `=`
    Value assignChecked(struct Expr* target, Value v, const Value* invVal = nullptr);
    [[noreturn]] void refuseTypeMutate(const Value& type);   // `Int .= new` (InterpreterCalls.cpp)
    void assignListTarget(struct ListExpr* lst, const Value& rhs, bool isBinding = false);
    // A code assertion (`<?{…}>` / `<!{…}>`) only evaluates when the engine is
    // handed a hook; with none it defaults to PASS. Every site that builds its
    // own Regex needs this, or one pattern answers differently in each of them.
    // An import must not drop a bare type-object PLACEHOLDER over a routine of
    // the same name that is already in scope (see the definition).
    bool importWouldShadowRoutine(const std::string& key, const Value& val);
    // …and a multi an EXPORT sub hands over joins the scope's own group of that
    // name instead of replacing it; true when it did (see the definition)
    bool importJoinsLocalMulti(const std::string& key, const Value& val);
    void requireSymbolsImported(const std::string& from, const std::vector<std::string>& syms);   // X::Import::MissingSymbols
    int importClashesWithLocal(Env* scope, const std::string& key, const Value& val);   // issue #230
    void refuseDeclOverImport(const SubDecl* sd, const std::string& sname, const Value& code);   // …the other order
    [[noreturn]] void throwImportClash(const std::string& key, int clash);             // …its X::Redeclaration
    // Code written inside a regex (RegexCode.cpp): what a pattern's text may need of it
    // (rxCodeWants), the hooks that run it for one match, and one piece of it run.
    using RxStates = std::vector<std::pair<std::string, std::shared_ptr<Env>>>;
    static unsigned rxCodeWants(const std::string& pat);
    void rxCodeHooks(struct GrammarHooks& h, unsigned wants, struct RxCodeRun& run);
    Value runRxCode(struct RxCodeRun& run, const std::string& code, const struct RxCodeAt& at, bool assertion);
    Value runRxCodeAtCursor(struct RxCodeRun& run, const std::string& code);
    Value evalRxCode(const std::string& code, bool block, RxStates* states);
    bool rxCallsDeclared(const std::string& pat);
    friend struct CallRegex;
    // A snippet's source parsed once (KeptCode.cpp)
    struct CodeFacts snippetFacts(const std::string& src, bool rule = false);
    bool keptFits(const struct KeptCode& k);
    struct KeptCode* keptFor(const std::string& src, bool eval);
    std::string ruleOpsKey(const std::string& src);
    void keepCode(const std::string& src, bool eval, const std::shared_ptr<Program>& prog, std::vector<std::string> outer);
    Value runKept(struct KeptCode& k);
    std::shared_ptr<Program> keptRuleCode(const std::string& src, struct CodeFacts& facts);
    void keepRuleCode(const std::string& src, const struct CodeFacts& facts, const std::shared_ptr<Program>& prog);
    void predeclareStmt(Stmt* s);
    template <class Run> bool snippetStep(bool ownedOutside, Value& last, Run&& run);
    // The pattern a `<{ … }>` block's value stands for, compiled once per
    // distinct source and owned here — the matcher holds the pointer for the
    // rest of the match, so the entries are never dropped. Throws for a value
    // that is no pattern (undefined, or the null regex).
    const Regex* dynRegexFor(const Value& v, const std::string& flags);
    // skipOwn: `self.Mu::meth` — bypass the invocant's own methods for THIS
    // dispatch only, so a built-in qualifier reaches the built-in behaviour.
    // noMethodBack: a name nothing takes comes back as the tagged
    // X::Method::NotFound instead of being thrown (isNoMethod) — for the
    // callers that answer a miss (`.?`, `.*`, a coercion's other routes)
    Value methodCall(const Value& inv, const std::string& method, ValueList args, const std::vector<ExprPtr>* rwArgs = nullptr,
                     bool skipOwn = false, bool noMethodBack = false);
    Value interpolate(ValueList& vals);   // evalInterp over evaluated parts (and a --cnp kernel's)
    bool interpolateUser(const ValueList& vals, Value& out);   // …joined by the program's own infix:<~>
    bool chainLink(const std::string& op, const Value& prev, const Value& next);   // one link of `a < b < c`
    bool chainLinkUser(const std::string& op, const Value& l, const Value& r, Value& out);   // …the program's operator's
    // (ownTried: methodCall asked methodCallOwn already, and nothing answered)
    Value methodCallInner(const Value& inv, const std::string& method, ValueList args, const std::vector<ExprPtr>* rwArgs,
                          bool skipOwn = false, bool ownTried = false);
    // Ordered SEGMENTS of the same dispatch chain, split out of methodCallInner to
    // get it under control (it was 9,138 lines). Each returns nullopt for "not
    // handled here"; they must be called in this order — see MethodCallTail.cpp.
    std::optional<Value> methodCallPart1b(const Value& inv, const struct MName& m, ValueList& args,
                                          const std::vector<ExprPtr>* rwArgs);
    std::optional<Value> methodCallPart1c(const Value& inv, const struct MName& m, ValueList& args,
                                          const std::vector<ExprPtr>* rwArgs);
    std::optional<Value> methodCallPart2(const Value& inv, const struct MName& m, ValueList& args,
                                         const std::vector<ExprPtr>* rwArgs);
    std::optional<Value> methodCallPart3(const Value& inv, const struct MName& m, ValueList& args,
                                         const std::vector<ExprPtr>* rwArgs);
    std::optional<Value> enumHowMethod(const MName& m, ValueList& args);   // `E.HOW.add_enum_value(E, …)` (MethodCallTail.cpp)
    std::optional<Value> methodCallTail(const Value& inv, const struct MName& m, ValueList& args,
                                        const std::vector<ExprPtr>* rwArgs);
    // `.^nominalize`: the nominal type a coercion, definite type or subset
    // wraps; nullopt for a type that is nominal already (MethodCallPart2.cpp)
    std::optional<Value> nominalizeType(const Value& t);
    // $*KERNEL / $*DISTRO / $*VM: a method no arm answered — `.raku`, `.WHAT`, …; nullopt
    // for Any's other methods, else X::Method::NotFound (HostResources.cpp)
    static Value systemicNew(const std::string& kind, const ValueList& args);   // `Distro.new(:name<x>)` (HostResources.cpp)
    std::optional<Value> systemicMeta(const Value& inv, const std::string& m);
    // …and what happens to a name no segment claimed: FALLBACK, `.^add_fallback`,
    // Any's last-resort answers, else X::Method::NotFound. Also entered directly
    // for a name the invocant's type does not have at all (a Cool method on a
    // plain class), so no built-in arm answers it first.
    Value methodCallUnresolved(const Value& inv, const struct MName& m, ValueList& args,
                               const std::vector<ExprPtr>* rwArgs);
    // methodCallInner's arm for a user object whose class defines the method,
    // out of its frame (see the call)
    [[gnu::noinline]] std::optional<Value> methodCallOwn(const Value& inv, const struct MName& m, ValueList& args,
                                                         const std::vector<ExprPtr>* rwArgs);
    // …and the same for a user class's TYPE OBJECT (MethodCallEntry.cpp)
    [[gnu::noinline]] std::optional<Value> methodCallOwnType(const Value& inv, const std::string& name, ValueList& args, const std::vector<ExprPtr>* rwArgs);
    bool typeLacksMethod(const Value& inv, const struct MName& m);   // …and a name the value's type does not have, which an arm would answer by name (MethodCallEntry.cpp)
    // …whose X::Method::NotFound is not thrown there but RETURNED, tagged
    // kNoMethodTag, and thrown by methodCall once methodCallInner and the
    // segments have returned (throwNoMethod). The unwinder scans each frame's
    // call-site table up to its call, in both of its passes: methodCallInner's
    // is 21 KB, and with the throw inside it one not-found method retired 1.6M
    // instructions. Every caller of methodCallInner checks.
    static constexpr char kNoMethodTag[] = "\x01no-method";
    static bool isNoMethod(const Value& r) { return r.t == VT::Object && r.hashKind == kNoMethodTag; }
    [[noreturn]] void throwNoMethod(Value ex);
    // …and `.throw` of an exception object, the same way: its arm in
    // methodCallPart2 — the binary's largest call-site table, 46 KB, the arm
    // 73% in, and a cleanup that rescans all of it — returns the message and
    // the object as a Pair tagged kThrowTag, and methodCall raises it
    // (throwMarked). A `.throw` cost 4.0M instructions.
    static constexpr char kThrowTag[] = "\x01throw";
    [[noreturn]] void throwMarked(Value mark);
    // an error's payload is an X::Method::NotFound, the type or an instance
    static bool noMethodPayload(const Value& p) {
        return (p.t == VT::Type && p.s == "X::Method::NotFound") ||
               (p.t == VT::Object && p.obj() && p.obj()->cls && p.obj()->cls->name == "X::Method::NotFound");
    }
    // …and one `inv.?method` answers Nil for: it names that method and the
    // invocant's type or an ancestor's (Builtins.cpp)
    bool maybeOwnMiss(const Value& p, const Value& inv, const std::string& method);
    // `has $.b handles *`, which the tail and that direct route both consult
    std::optional<Value> catchAllDelegation(const Value& inv, const struct MName& m, ValueList& args,
                                            const std::vector<ExprPtr>* rwArgs);
    Value exceptionFor(const RakuError& e); // $!/$_ value for a caught error: always a DEFINED exception instance
    [[noreturn]] void throwBeginTime(const RakuError& e, const std::string& kind);   // X::Comp::BeginTime (InterpreterModules.cpp)
    // A Failure stores its exception as a bare TYPE plus a message; anything
    // that hands the exception to user code (`$!`, `.exception`, `.throw`) must
    // hand over a defined instance instead, or `if $!` is False and `.message`
    // is "no such method".
    Value failureException(const Value& failure);
    // what `@a = …` stores into an `@` container (evalAssign's, and compiled
    // code's for a native array: rtNativeArrayNew, rtArrayAssignTo)
    void arrayStore(Value& lv, Value& rhs, bool isAssign, bool dollarSource, const std::string& tname, bool listTrait = false);
    void hashStore(Value& lv, Value& rhs, bool isAssign, const std::string& tname);   // …and `%h = …` into a `%` one
    static char selfContainer(const Value& v);   // '@' / '%': an Array / a Hash itself, which a store fills (`.=`, a topic)
    void bindPositional(Value& lv, Value& rhs, bool dollarSource, const std::string& tname);   // `@a := v` (Interpreter.cpp)
    void refuseLazyNative(const Value& lv, const Value& rhs);   // …before it: a native array takes no lazy list
    // Run the innermost CONTROL handler for a `warn` (CX::Warn). True = the
    // handler .resume'd, so the default stderr print is suppressed; false =
    // no handler, or it finished without resuming (default behaviour stands).
    bool runControlWarn(const std::string& msg);
    bool runControlException(const Value& ex);
    Value nqpThrow(const Value& bootException);   // `nqp::throw` (BuiltinsNqp.cpp)
    bool pairAccepts(const Value& topic, const Value& pair); // Pair.ACCEPTS (sheet HM-20)
    // The one-liner behind every "Use of uninitialized value …" that is raised
    // outside strOf: run the CONTROL handler, else print, unless `quietly`.
    void warnUninit(const std::string& msg);
    // "Use of uninitialized value[ NAME] of type T in string/numeric context" —
    // the name is the one the converting site set (tctx().uninitName)
    void warnUninitStr(const Value& v);
    void warnUninitNum(const Value& v);
    std::string uninitNameOf(Expr* e);   // the container an expression reads, as Rakudo names it
    // an undefined built-in value as an operator meets it (Any, Nil, Int, Str, …)
    static bool uninitOperand(const Value& v) {
        if (v.t == VT::Any || v.t == VT::Nil) return true;
        if (v.t == VT::Array) return !v.enumType().empty() && isEnumTypeObject(v);   // an enum's type object
        if (v.t != VT::Type) return false;
        static const char* const kBuiltin[] = {
            "Any", "Cool", "Str", "Numeric", "Complex", "Int", "UInt", "Num", "Rat", "FatRat", "Bool", "Real"};
        const char* n = v.s.c_str();
        for (const char* b : kBuiltin) if (std::strcmp(n, b) == 0) return true;
        return false;
    }
    void uninitBinaryOperands(struct Binary* b, const std::string& op, Value& l, Value& r);
    bool uninitMethodShape(const struct MethodCall* mc, const Value& inv);
    bool typeObjHasOwnStr(const Value& inv);   // (InterpreterCore.cpp)
    [[noreturn]] void throwAttrRequired(const ClassAttr& at);   // (Construct.cpp)
    // `$obj.name`, no arguments, answered as the public attribute's accessor when
    // that is what dispatch would reach (Builtins.cpp); null: the full path decides
    const Value* plainAccessorSlot(const Value& inv, const std::string& m);
    const ClassAttr* plainAccessorAttr(ClassInfo* ci, const std::string& m);
    ClassInfo* plainNewClassOf(const Value& t);
    Value constructLane(const Value& inv, const std::string& m, ValueList& args, const std::vector<ExprPtr>* rwArgs, bool& taken);   // (ClassLanes.cpp)
    [[gnu::noinline]] Value uninitMethodCall(const struct MethodCall* mc, const Value& inv);
    struct UninitNameScope {
        Interpreter& I; std::string saved;
        UninitNameScope(Interpreter& in, std::string name) : I(in), saved(std::move(in.tctx().uninitName)) {
            I.tctx().uninitName = std::move(name);
        }
        ~UninitNameScope() { I.tctx().uninitName = std::move(saved); }
    };
    // .gist, honouring a user-defined `method gist` (for say/note). skipUser
    // bypasses that method — the built-in behind it, which is where `self.Mu::gist`
    // and a `method gist { callsame }` both have to land (else either re-enters the
    // user method and recurses forever).
    std::string gistOf(const Value& v, bool skipUser = false);
    std::string strOf(const Value& v);  // .Str,  honouring user `method Str`/`gist` (for print/put/interpolation)
    // An object that IS-A Str (a `Str but Role` mixin, or a class `is Str`) is a
    // Str:D, so Rakudo's Str:D candidates bind it and operate on its VALUE — its
    // own `method Str` is only reached where the Any candidate runs. Concat,
    // string comparison, print, join and interpolation take the value; `put`,
    // prefix `~` and an explicit `.Str` still dispatch. Without the split a
    // `method Str` spelt `self ~ ""` recurses forever (Needle::Compile's Type).
    bool strishValue(const Value& v, std::string& out);
    std::string strInStrContext(const Value& v); // the Str:D-candidate string: value if Str-ish, else strOf
    // prefix `+` / `-` on a value, in full. A member because the object arms call
    // user methods; public because the `+*` / `-*` WhateverCode closure runs it
    // too, rather than carrying the second, thinner copy it used to.
    Value prefixNumeric(const std::string& op, const Value& v);
    // prefix `~` on ONE value — shared by the direct path and the `~*`
    // WhateverCode, so a user `method Str` (including one that answers a type
    // object) means the same thing in both.
    Value prefixStringify(const Value& v);
    // Does this multi candidate's `is rw` REJECT the call? Rakudo decides an
    // `is rw` parameter in the signature, so `multi f($x is rw)` beside
    // `multi f($x)` sends a literal to the second rather than throwing.
    // scoreCandidate sees only argument VALUES; the argument EXPRESSIONS are
    // known at the dispatch site, so the test belongs there.
    bool rwCandidateRejects(const Value& cand, size_t nargs,
                            const std::vector<ExprPtr>* rwArgs, const ValueList* vals = nullptr);
    // Does this candidate bind a CONTAINER argument to an `is rw` parameter?
    // Between two otherwise tied candidates that one is the narrower.
    bool rwCandidateBinds(const Value& cand, const std::vector<ExprPtr>* rwArgs);
    // A SUB called with a method call's invocant as its first argument (`$d.&f`,
    // the method a `.^add_fallback` computes): the invocant's expression leads
    // the call's own as its rwArgs, so an `is rw` parameter takes the caller's
    // container and a multi picks its `is rw` candidate only for one
    Value callInvocantFirst(const Value& code, const Value& inv, const ValueList& args,
                            Expr* invExpr, const std::vector<ExprPtr>* argExprs);
    Expr* liveInvocantExpr(const Value& inv);   // …tctx()'s, when it is this invocant's
    // a DateTime against a number, and a class DERIVING DateTime: operators and
    // the DateTimes its methods answer go by Rakudo's definitions (InterpreterCalls.cpp)
    std::optional<Value> dateTimeArith(const std::string& op, const Value& l, const Value& r);
    // evalBinary's DateTime/Date arm; applyArith asks it too (--exe calls applyArith)
    std::optional<Value> temporalArith(const std::string& op, const Value& l, const Value& r);
    Value rewrapDerivedDateTime(const Value& inv, const std::string& m, Value r);
    // Could a method call by this NAME hand back a CONTAINER? Only if some type
    // declares an `is rw` public attribute of that name, or a routine of that
    // name returns `is rw`/`is raw`, or the engine itself answers a container
    // there. Used only when an `is rw` candidate is being judged.
    bool methodMayYieldContainer(const std::string& name);
    // `with` / `without` / `//` / `orelse` ask a value whether it is DEFINED,
    // and a class may answer that question itself. rtIsDefined is a pure
    // representation test with no interpreter to call a method from, so the
    // override is honoured here instead.
    bool topicDefined(const Value& v);
    bool exprIsArrayContainer(Expr* e, char attrSigil = 0);
    Value* proxyAttrSlot(MethodCall* mc, char* sigilOut = nullptr);
    // Rewrite a PUN's attributes declared with a role's TYPE-CAPTURE parameter
    // to the type actually bound (`role R[::TYPE] { has TYPE @!a }`).
    void applyRoleTypeParamsToAttrs(ClassInfo* dest);
    // The string a regex matches AGAINST. An object matches on its Str form:
    // `$path ~~ /…/` where $path is a URI::Path must see "/a/b", as in Rakudo.
    std::string rxSubject(const Value& v) { return v.t == VT::Object ? strOf(v) : v.toStr(); }
    Value invokeMethod(const Value& codeVal, const Value& self, ValueList args, const std::vector<ExprPtr>* rwArgs = nullptr, bool ownFrame = false,
                       Value* selfBack = nullptr,  // selfBack: copy the frame's `self` out (rw invocant)
                       bool skipWrappers = false, // true: innermost wrap level reached — run the body
                       // set only by the multi-method dispatcher: scoreCandidate already
                       // evaluated this candidate's `where` constraints (see bindParams)
                       bool whereVerified = false,
                       // the built-in behind this method, for callsame/nextsame: filled in by
                       // the caller, stamped with this activation's frame and installed here
                       ExecContext::BuiltinFallback* fallback = nullptr);
    // A per-class step for runBuildChain, as a function pointer and its context
    // rather than a std::function: this is on the object-construction path, and
    // a std::function parameter cost an allocation per constructed object.
    struct BuildStep { void (*fn)(void*, ClassInfo*); void* ctx; };
    // Run the object-construction protocol over the invocant's MRO, least-derived
    // first: each class's own BUILD, then `afterBuild` for that class (the
    // `is required` check), then that class's own TWEAK. As Rakudo's BUILDALL
    // does. See the definition in Construct.cpp.
    void runBuildChain(ClassInfo* ci, const Value& self, const ValueList& args,
                       BuildStep afterBuild);
    // …and the six construction paths with no `is required` check to interleave
    void runBuildChain(ClassInfo* ci, const Value& self, const ValueList& args) {
        runBuildChain(ci, self, args, BuildStep{nullptr, nullptr});
    }
    // A method `augment`-ed onto a BUILT-IN type, if there is one for this invocant.
    Value* builtinExtMethod(const Value& inv, const std::string& m);
    Value wrapBuiltinMethod(const std::string& type, const std::string& name, const Value& wrapper); // `.wrap` of a core method
    // What an object contributes when assigned to a `%` container: its own
    // `.list`/`.iterator` (declared or `handles`-delegated), if it has one.
    bool isIterableObj(const Value& v);
    std::optional<Value> iterableAnswer(const Value& inv, const std::string& m, ValueList& args, const std::vector<ExprPtr>* rwArgs);
    bool objListItems(const Value& v, ValueList& out);
    // A Proxy read as a VALUE answers its FETCH. See the definition in InterpreterCalls.cpp.
    Value deproxy(Value v);
    // `T($v)` coercion — see the definition in InterpreterCalls.cpp.
    Value coerceToType(const Value& v, const std::string& type, const std::string& coercion = "",
                       const Value* parameterized = nullptr, bool knownBuiltin = false);   // TypeCalls.cpp
    Value enumCall(const Value& ty, const ValueList& args);   // an enum's type object, applied
    // `Sym(42)` with `class Sym is Str`: a non-string cannot be the string a
    // Str-derived class holds (Rakudo dies unboxing it). Throws, or returns.
    void checkBoxedStrSource(const ClassInfo* cls, const Value& v);
    void refuseUnpassedDefinite(const Param& p);   // an optional `T:D` param nobody passed
    std::string enumBaseType(const std::string& enumType);   // Int for `enum <a b>`, Str for `(a => "x")`
    Value enumCoerce(const Value& enumTypeObj, const Value& v);   // `Color(1)`, `$t(1)`: the member, or a Failure
    std::optional<Value> enumTypeObjectMethod(const Value& inv, const std::string& m, ValueList& args);   // Any's methods on it
    std::optional<Value> coreEnumMethod(const Value& inv, const std::string& m, ValueList& args,
                                        const std::vector<ExprPtr>* rwArgs);   // Enumeration's, on a CORE enum's type object
    std::string enumNameOf(const Value& v);   // the enum a type object or a member is of; "" for any other value
    std::optional<Value> enumMetaMethod(const Value& inv, const std::string& mm, ValueList& args);   // `.^elems`, `.^isa`…
    const Value* enumTableOf(const Value& member);   // the pair list of a member's enum, declared or core
    const Value* enumMemberNamed(const std::string& type, const std::string& key);
    bool coerceThroughType(const Value& v, const std::string& target, const std::string& coercion, Value& out);  // COERCE, then new
    void coerceElems(Value& v, const std::string& ct, char sigil); // `my Int() @a`: the ELEMENTS coerce
    Value coerceViaSubset(const Value& v, const std::string& type); // `subset CC of Str()` param
    bool isCoercionSubset(const std::string& type) const;
    // Run a Proxy's STORE for `$proxy = v`. See the definition in InterpreterCalls.cpp.
    Value proxyStore(const Value& proxy, const Value& v);
    Value proxyStoreHeld(const Value& proxy, const Value& v);   // …answering what the container holds after
    void storeThrough(Value& slot, const Value& v);   // a Proxy slot (a bound element) takes v through it
    // Proxies over the places a value can live — an Env variable slot (what
    // `$y := $x` binds), an array element, a hash entry, or a fresh anonymous
    // cell. All four read/write through native FETCH/STORE closures, so the
    // whole existing Proxy plumbing (deproxy on read, proxyStore on assign)
    // applies unchanged. take-rw hands these out; := uses the Env one.
    Value makeEnvSlotProxy(std::shared_ptr<Env> owner, const std::string& src);
    Value makeArraySlotProxy(PRef<ValueList> arr, size_t idx, const std::string& nativeT = "", const Value* guard = nullptr);
    Value makePairCellProxy(PRef<Value> cell);   // a Pair's value container, as a Proxy
    Value stashEntryOf(const Value& slot);       // a package global as its Stash holds it (a cell as its Proxy)
    void stashDeleteSymbol(const std::string& pkg, const std::string& key);   // `Foo::<$x>:delete`'s global
    // `$s.substr-rw(from, len)` as the Proxy it answers, and where one starts
    // and ends in a string of `nch` characters
    void substrRwSpan(const std::vector<ExprPtr>& args, size_t at, long long nch, long long& from, long long& len);
    bool substrRwProxyOf(Expr* e, Value& out);
    bool bindSubstrRwArg(const Param& p, Expr* ae, std::shared_ptr<Env>& env);   // …as an `is rw` parameter's argument
    // the Str `s` with [from, from+len) replaced — a Str mixin keeps its class
    Value spliceStr(const Value& s, long long from, long long len, const Value& repl);
    ValueList* slotProxyTarget(const Value& proxy, size_t& idxOut); // compact array slot, or null
    Value slotProxyRead(const Value& proxy);
    Value slotProxyWrite(const Value& proxy, const Value& nv);
    Value makeHashSlotProxy(PRef<ValueMap> h, const std::string& key, const Value* guard = nullptr);
    const Value* proxyElemGuard(const Value& proxy) const;   // the elemAliasGuard a slot alias carries, or null
    Value makeCellProxy(const Value& init);
    // A Proxy over the ELEMENT a subscript path names in `scope`: FETCH reads
    // the path without vivifying, STORE assigns through lvalue(path), which
    // vivifies every missing level. What a block ending on `$h{$k}` hands out
    // when its caller wants the container (ExecContext::wantTailContainer).
    Value makePathProxy(std::shared_ptr<Env> scope, Expr* path);
    // The take core shared by `take` and `take-rw`: push into the innermost
    // gather (honoring its lazy-probe take cap and time budget) or die outside one.
    // Run one program-init-hoisted INIT phaser. See the definition in InterpreterCalls.cpp.
    void runHoistedInit(Block* b);
    std::unordered_map<const Block*, Value> initValues_;   // a hoisted INIT's value: one written last is its body's
    // Bind a unit's top-level `constant` ahead of its mainline, for the phasers
    // that run first (#171). See the definition in InterpreterModules.cpp.
    bool bindConstantEarly(Stmt* s, std::set<std::string>& bound);
    bool constantInitIsStatic(const Expr* e, const std::set<std::string>& bound);
    // A binary's build-time pass (CompileTime.cpp, #190): set, run() does the
    // program's compile-time part only — BEGIN, CHECK, `use`, declarations,
    // constants — and keeps here what they come to, by node.
    std::unordered_map<const void*, Value>* ctValues_ = nullptr;
    Value gatherTake(const ValueList& items, const Value& ret);
    // After a take landed in the collector of the gather whose block is running
    // as a coroutine: hand control back to its consumer once it has what it
    // asked for (and unwind, if the consumer let go of the sequence meanwhile).
    void gatherTakeYield(ValueList& coll);
    // `gather BLOCK` as a Seq whose block runs as a coroutine: nothing runs
    // until something pulls, and each pull runs it only as far as the takes
    // it asked for. See GatherCoro in InterpreterOperators.cpp.
    Value makeGatherSeq(Unary* gu, bool declaredLazy);
    Value evalTakeRw(Call* c); // `take-rw EXPR` — take the STORAGE, not a copy
    Value takeRwSlotProxy(Expr* arg); // its arg → slot Proxy (or non-Proxy Any)
    // The hash behind `for values %h` — see the definition in InterpreterCalls.cpp.
    PRef<ValueMap> valuesAliasSource(Expr* listExpr);
    bool pairsAliasSource(Expr* listExpr, Value& out);   // `%h.pairs` over a plain hash: the hash
    // The array behind `for @$x` — likewise; the topic aliases its elements.
    PRef<ValueList> derefArrayAlias(Expr* listExpr);
    PRef<ValueList> reverseArrayAlias(Expr* listExpr); // `for @a.reverse`'s storage
    // `@a.grep(PRED)`: @a's storage and the positions grep keeps (its containers)
    std::shared_ptr<ArrayView> grepArrayView(Expr* e);
    std::shared_ptr<ArrayView> sliceArrayView(Expr* e);   // `for @a[^2]`
    std::shared_ptr<ArrayView> endsArrayView(Expr* e);    // `@a.head(2)`, `.first`
    // The array behind `for @a.values` / `for @a.list` — the array twin of
    // valuesAliasSource; likewise.
    PRef<ValueList> valuesArrayAlias(Expr* listExpr);
    // True when the loop source yields bare values, so a write to the topic has
    // nowhere to land and Rakudo refuses it — see the definition.
    static bool immutableLoopSource(const Expr* listExpr);
    // …and the readers that walk such a source with a block (`(1, 2).map({ … })`)
    // (1: from the syntax; 2: `$b.values.map({ … })`, once $b is a Set, Bag or Mix)
    static int bareReaderShape(const MethodCall* mc);
    static void bareReaderBlocks(ValueList& args);
    void refuseRwOverBareValues(const ForStmt* fs);   // `for 1..3 <-> $x` (X::Parameter::RW)
    bool infixOneArgForm(const std::string& op, const Value& a, Value& out);   // `&infix:<->(10)` is 10
    using StoreCheck = std::function<void(Value&)>;
    bool atomicOn(const std::string& op, Value& lv, const ValueList& more,   // `cas` and `$n⚛++` and kin
                  const StoreCheck& suits, Value& out);
    bool takeArrayEnd(const Value& arr, bool back, Value& out);   // what `.pop` and `.shift` take off (false: it is empty)
    void attrSuits(const ClassAttr& at, ClassInfo* cls, Value& v);   // what `=` asks of a value stored in that attribute
    Value* atomicPlace(Expr* target, StoreCheck& suits);   // …the place, and what `=` asks of a value stored there
    bool importedBuiltinSym(Env* f, const std::string& key, Value& out);   // `use Test`'s &ok in MY::
    void importedBuiltinSyms(Env* f, std::vector<std::pair<std::string, Value>>& out);
    bool immutableQuantSource(const Expr* listExpr);
    bool holdsFixedQuant(const Expr* e);   // a name that holds a Set, a Bag or a Mix
    bool bareValueArg(const Expr* ae);     // an argument that names a value, by what its variable holds now
    static bool isQuant(const Value& v) { return v.t == VT::Hash && v.hash() && !v.hashKind.empty() && quantValueType(v.hashKind.str()); }
    static bool isFixedQuant(const Value& v) { return v.t == VT::Hash && v.hash() && (v.hashKind == "Set" || v.hashKind == "Bag" || v.hashKind == "Mix"); }
    // The containers behind `for $a, $b, $c` — likewise.
    bool scalarListAlias(Expr* listExpr, std::vector<Value*>& slots);
    // The container an expression names, its value evaluated once, and the loops
    // that walk containers (NamedContainers.cpp)
    Named namedContainer(Expr* e, Value& val, Value& cont);
    Named namedVariable(const VarExpr* ve, Value& val, Value& cont);
    Named namedElement(Index* ix, Value& val, Value& cont);
    Named namedByDims(Index* ix, Value& val, Value& cont);
    Named namedByMethod(MethodCall* mc, Value& val, Value& cont);
    bool namedSubstr(Expr* e, Value& val, Value& cont);
    Named accessorContainer(const Value& obj, const std::string& name, Value& cont);
    Named answeredContainer(Expr* call, Value& val, Value& cont);
    bool viewed(Expr* e, Value& out);            // the Array or Hash behind `@$x`, `@g[0].list`, `|@a`
    bool viewBase(const Expr* e, Value& out, std::string* name = nullptr);   // …behind any view of one (`.grep(…)`, a slice)
    PRef<ValueList> viewedArray(Expr* e);
    int loopTakes(ForStmt* fs);
    int givenTakes(GivenStmt* g);
    bool givenPlace(GivenStmt* g);
    bool listContainers(const std::vector<ExprPtr>& items, ValueList& out, Value& rest, size_t from = 0);
    ValueList heldValues(const ValueList& items);
    Value containerArray(ValueList&& items);
    // A call handed the container itself, as `f($x)` hands it (`».&f`)
    bool storesIntoArg(const Value& code, size_t more);   // can it store through an argument?
    Value placeOfElem(const Value& list, size_t i);
    Value placeOfValue(const Value& hash, const std::string& key);
    bool placesAnswered(Expr* e, const Value& got, ValueList& out);   // …behind the items `e` answered with
    Value callWithPlace(const Value& code, const Value& val, const Value& place, const ValueList& extra,
                        const std::vector<ExprPtr>* argExprs);
    bool viewContainers(Expr* e, ValueList& out);
    bool readsContainers(const MethodCall* mc);   // `(@g[0], $x).map({ $_++ })`
    bool readsContainers(const Call* c);          // `map { $_++ }, @g[0]`
    Value readContainers(MethodCall* mc);
    Value readContainers(Call* c);
    bool quietContainer(const Expr* e, Value& cont);
    char wholeTarget(Expr* t, Value& held);       // `@(X) = …`, `X[] = …`: '@' or '%', and the container
    void storeWhole(Value& held, char sigil, Value rhs, bool item);
    bool sliceContainers(Index* ix, ValueList& out);
    bool forContainers(ForStmt* fs, struct LoopView& view, ValueList* col, Value& got);
    bool sourceContainers(ForStmt* fs, struct LoopView& view, Value& got, ValueList& items);
    void walkContainers(ForStmt* fs, ValueList& items, ValueList* col);
    // `allowObject`: also alias through a subscript on a Hash/Array-BACKED OBJECT
    // (PDF's `with self<ID> { } else { $_ = … }`). Only the LAZY write-back asks
    // for it — taking that lvalue eagerly would run the object's own store.
    Value* topicAliasSlot(Expr* topic, bool skip, bool allowObject = false);  // the slot a given/with topic aliases
    bool topicWriteThroughObject(Expr* topic, const Value& v); // …or through its object's own ASSIGN-KEY/ASSIGN-POS
    // peel a `.grep(PRED)` off a loop source, so the alias sources above still
    // recognise `for %h.values.grep(…) { $_ = … }` (Rakudo's grep is `is raw`)
    Expr* peelGrepFilter(Expr* listExpr, Expr*& pred);
    bool grepFilterKeeps(Expr* pred, const Value& v);
    // Invoke method `name` found from `startCls`, pushing a redispatch context so
    // callsame/nextsame reach the same method on the owning class's parent (recursively).
    // preUm/preOwner: a caller that has ALREADY resolved the method passes it in,
    // so the MRO is not walked again (see the definition).
    Value callAllCandidates(const Value& inv, const std::string& mname, ValueList args, char mode,
                            const std::vector<ExprPtr>* rwArgs); // `.+m` / `.*m`
    ClassInfo* classOfTypeObject(const Value& v);   // a plain type object's class, or null (SiteCache.cpp)
    Value invokeMethodChain(const std::string& name, ClassInfo* startCls, const Value& self,
                            ValueList args, const std::vector<ExprPtr>* rwArgs = nullptr,
                            Value* preUm = nullptr, ClassInfo* preOwner = nullptr, bool skipWrappers = false);
    // Which user candidates take a `.new` on class `at` (PlainFill.cpp): the
    // `new` to invoke, with the class it is dispatched from left in `at`. Null:
    // none does, and the call is Mu's. `refused`: none does and a `proto` of
    // the user's stands in Mu's place, so invoking the answer is the error.
    Value* newTakenBy(ClassInfo*& at, const ValueList& args, bool& refused);
    // Whether Mu's `new` hands these arguments to a `bless` of the user's:
    // `self.bless(|%named)`, positionals refused before it. A class under a
    // built-in whose own `new` does not bless (Array, Int, Date, …) is not asked.
    bool muNewBlesses(ClassInfo& ci, const ValueList& args);
    // A `.new` that has passed the wrappers of `group`, its class's own `new`.
    // Empty when the group itself is to answer.
    std::optional<Value> newPastWrappers(const Value& group, const Value& inv, const ValueList& args, const std::vector<ExprPtr>* rwArgs);
    void copyOutRw(const std::vector<Param>* params, std::shared_ptr<Env>& env, const std::vector<ExprPtr>* rwArgs);
    // `soleCandidate` = this routine is not part of a multi, so an `is rw`
    // parameter given a container-less argument is an error rather than a
    // reason to try the next candidate.
    void setupRwLinks(const std::vector<Param>* params, std::shared_ptr<Env>& env,
                      const std::vector<ExprPtr>* rwArgs, bool soleCandidate = false,
                      const ValueList* args = nullptr);
    // …a NAMED `is rw` / `is raw` parameter's link, to its pair's value side
    void linkNamedRw(const Param& p, std::shared_ptr<Env>& env,
                     const std::vector<ExprPtr>& rwArgs, bool soleCandidate);
    // …the plain-variable case of it: bind the parameter to the caller's cell
    // (ROAST-TRACKS-PLAN track A). False = not that case; link as before.
    bool bindArgCell(const Param& p, Expr* ae, std::shared_ptr<Env>& env);
    bool bindParamToProxy(const Param& p, const Value& proxy, std::shared_ptr<Env>& env);   // …one a Proxy stands for
    bool bindParamToCell(const Param& p, const PRef<Value>& cell, std::shared_ptr<Env>& env); // …a flattened one's (FlatRw)
    void bindSlurpyContainers(const Param& p, std::shared_ptr<Env>& env,
                              const std::vector<ExprPtr>* rwArgs, size_t from);
    void markSlurpyLiterals(const Param& p, std::shared_ptr<Env>& env,
                            const std::vector<ExprPtr>* rwArgs, size_t from); // `*@l is raw`
    // The shared cell behind a variable owned by `owner`, promoting it on first
    // use; null for a slot that holds some other Proxy.
    PRef<Value> varCell(Env* owner, const std::string& name);
    // `our $x`: the package's cell, with `$x` in `de` bound to it; null when
    // the declaration is not the plain form (InterpreterCalls.cpp)
    Value* ourCell(const struct VarExpr* ve, Env* de, Value* init = nullptr);
    bool ourBoundToCell(const struct VarExpr* ve);   // …and is `ve`'s name bound so now?
    const std::string& ourPkgPrefix(Env* de);        // …the package it belongs to, lexically
    Value* globalTableSlot(const std::string& key);   // a sigilled symbol in GLOBAL's own table (O31/O32)
    static bool ourShareable(const struct VarExpr* ve); // …may it share the cell at all?
    static bool ourPlain(const struct VarExpr* ve);     // …with nothing for its scope to record?
    // the simple-assign lane's container for a name bound to a shared cell, or
    // null when the name is not that, or its scope records something about it
    Value* cellLaneSlot(struct VarExpr* tv, Env* cur);
    // …and where it may not: a view published onto the declaring scope's slot
    Value ourViewFallback(const struct VarExpr* ve, const std::shared_ptr<Env>& deh, Value init);
    Value* peekElemSlot(struct Index* ix);   // an element's slot, never autovivified
    Value decontList(const Value& v);        // a container-holding list's values, fresh
    bool varHoldsPlace(const struct Expr* e, Env* scope, Value& out);   // …when it is an element's, or a Proxy
    bool containerElemFor(const struct Expr* e, Value& out); // element = the container `e` names
    bool isContainerElem(const Value& v);    // …is this element one?
    void keepListContainers(const struct ListExpr* l, Value& list); // a kept literal holds its items' containers
    void keepEndsContainers(const struct MethodCall* mc, const Value& inv, Value& seq); // …a kept `@a.head(n)`, the array's
    Value sliceAlias(Value& base, const struct Expr* baseE, Value key);  // …a bound `@a[0, 2]`, the List of its elements'
    void noteKeptVarType(const struct Expr* item, Value& proxy);     // …a typed variable's, with its type
    Value keptTypedStore(const Value& proxy, Value v);               // …which a store through it checks
    bool keptTyped(const Value& proxy) const;                         // …does it carry one?
    bool keptAttrTags(const struct ClassAttr& at, ClassInfo* cls, Value& proxy);   // …or with an attribute's
    bool keptVarTags(Env* own, const std::string& nm, Value& proxy);  // …tag it with `nm`'s, if typed
    Value scalarAliasOf(Env* own, const std::string& nm, const PRef<Value>& cell);   // an alias of `nm`: its cell, or a kept Proxy
    Value keptScalarRecord(const Value& proxy, const Value& value);  // …and its `.VAR` (Nil: none)
    struct Expr* listLiteralItem(struct Index* ix); // `($a, 42)[k]`'s item k, or null
    PRef<Value> exprVarCell(const struct Expr* e, bool* boundToValue = nullptr, Env* scope = nullptr); // the cell of the variable `e` names (in `scope`)
    bool bindAttrAlias(struct Assign* a, bool sigilDeclBind); // `my $x := $!a` / `my \x = $!a` (InterpreterCalls.cpp)
    Value* attrContainer(struct VarExpr* sv, PRef<Value>& cell); void shareNamedAttr(struct VarExpr* ve); // `$!a`'s slot, to share; before `$!a := …` (NamedContainers.cpp)
    bool bindToDeclared(struct Assign* a, bool sink, Value& out); // `@b[1] := my $c`: declare, then bind (InterpreterCalls.cpp)
    const void* containerId(const Value* slot); // what `=:=` compares (see InterpreterCalls.cpp)
    void assignContainerPrologue(struct Assign* a, bool isBind); // evalAssign's `:=` / `f() =` arms
    void setupRwSlots(const std::vector<Param>* params, std::shared_ptr<Env>& env, const std::vector<Value*>* slots);
    // What a conditional's pointy block is given: the condition's value and, for a
    // parameter that wants it (wantsPlace), the container the condition names, both
    // from one evaluation. `if $s <-> $x { $x = 1 }` writes $s.
    struct CondPlace { Expr* e = nullptr; Named named = Named::Unknown; Value place; };
    Value evalCondPlace(Expr* cond, CondPlace& at);
    void bindCondParams(const std::vector<Param>& ps, const Value& v, const CondPlace& at, std::shared_ptr<Env>& scope);
    // shared hyper-operator core for every spelling (>>op<<, »op«, >>[&op]<<)
    Value hyperCore(Value& l, Value& r, bool strictL, bool strictR,
                    const std::function<Value(const Value&, const Value&, Value*, Value*)>& apply,
                    Value* lroot = nullptr, Value* rroot = nullptr, bool wantSlots = false);
    // The shared container walk of the hyper-unary forms; the callers supply
    // only the leaf operation.
    Value hyperWalk(Value& v, const std::function<Value(Value&)>& leaf);
    Value quantStep(Value& q, Value k, bool up, bool postfix);
    Value hyperQuantWeights(const Value& inv, const std::function<Value(const Value& weight, const std::string& key)>& f);
    Value hyperUnary(const std::string& op, Value v);       // -«(…), --«%h — deep prefix
    Value hyperPostfixApply(const std::string& op, Value v); // @a»++, %h»!, (2,3)»i — deep postfix
    Value hyperInPlace(const std::string& op, Expr* operand, bool prefix, const Value* got = nullptr);   // …over its containers
    bool containerSlots(Expr* e, std::vector<Value*>& slots);   // the containers a view hands back (InterpreterCalls.cpp)
    void rwWriteThrough(Expr* target);
    Value evalAssignInner(Assign* a, bool sink);
    bool anyRwLinks_ = false; // sticky: some frame created an rw link (guards the per-assignment hook)
    // -1 = no match, else specificity. `perParam`, when given, also collects each
    // POSITIONAL parameter's own narrowness — Rakudo compares candidates per
    // parameter and only prefers one that is narrower on some parameter and no
    // wider on any; two that each win a different parameter are in the same band,
    // where declaration order decides. The summed int cannot express that: two
    // `Str:D` params outscored one literal, so Needle::Compile's
    // `handle(Str:D, Str:D, %_)` stole every call meant for `handle("not", Any:D, %_)`.
    // `selfForWhere`: the INVOCANT of a method dispatch, so a `where` that reads
    // the invocant's own state (`where $lval ~~ $!type`) sees the same thing the
    // bind would. Without it the attribute read answered Any, every such
    // constraint passed, and the candidate then died in the bind.
    // `assume`: the outcomes of the candidate's positional `where`s, given
    // rather than evaluated (bit k for the k-th, in order) — the where-aware
    // dispatch cache has already evaluated them
    struct WhereAssume { uint64_t bits = 0; int next = 0; };
    int scoreCandidate(const Value& cand, const ValueList& args,
                       std::vector<int>* perParam = nullptr,
                       const Value* selfForWhere = nullptr,
                       WhereAssume* assume = nullptr);
    // A positional parameter's `where` against the value it would bind (the
    // `i`-th positional of `cand`): as scoreCandidate evaluates it
    bool paramWherePasses(const Value& cand, const Param& p, const Value& wv, size_t i,
                          const ValueList& pos, const Value* selfForWhere);
    Value lazyTailOver(const ValueList& prefix, const Value& src);   // `0, |(1..*)` (InterpreterBinding.cpp)
    bool omittedWherePasses(const Value& cand, const Param& p, size_t i,
                            const Param* const* positional, size_t npositional,
                            const ValueList& pos, const Value* selfForWhere);
    bool methodTakesJunction(const Value& inv, const std::string& m, size_t ai); // param `ai` accepts a Junction whole
    bool boolify(const Value& v); // boolean context: honours a custom .Bool method on objects
    // TARG lever B: a condition of a chapter-19-specialized comparison shape
    // over plain Ints answers as a C++ bool with no Value round trip.
    // Returns -1 when the shape/operands do not qualify (caller does the
    // ordinary eval+boolify), else 0/1.
    int junctionCondBool(struct Binary* b);   // (tryCondBool's: `X == 1|2|3` as a condition)
    int tryCondBool(Expr* e);
    void setMatchVar(Value v, bool overParam = false); // set $/ (updates an enclosing scope's $/ if present; overParam: a `$/` parameter too)
    Value* matchVarSlot();     // …the slot it would update (nullptr: it would make one)
    static bool isMagical(const std::string& n) { return n.size() == 2 && n[0] == '$' && (n[1] == '/' || n[1] == '!'); }
    static Env* magicalTop();  // how far out this thread's `$/` and `$!` may go (nullptr: the main thread's go to the routine)
    static Value& ownMagical(const std::string& name);   // the `$/` or `$!` a write here lands in, made where there is none
    // A match against a NON-Str topic (`12345 ~~ /2../`) keeps that topic as its
    // .orig — on the Match handed back and on the `$/` the match just set
    void keepMatchOrig(Value& m, const Value& topic);
    void preinstallNestedOurSubs(const std::vector<StmtPtr>& stmts); // `{ our sub f {…} }` → &OUR::f at compile time
    void callRoutineTrait(const Value& tm, const Value& code, const struct SubTraitSpec& st);
    bool offerTypeTrait(const Value& self, const std::string& name, struct Expr* arg);   // a subset's, an enum's, a module's
    bool packageTraits(struct ClassDecl* cd);   // a module's or a package's traits; true: its "parent" was one
    Value applyVarTrait(const std::string& var, const std::string& trait, const Value* arg);   // `my $a is noted`
    bool routineTraitsCertain();
    bool routineTraitKnown(const std::string& n);
    void unknownRoutineTrait(const std::string& name, const Value& code);
    bool hoistSubs(const std::vector<StmtPtr>& stmts); // pre-register sub decls (whole-scope visibility); returns true if any named sub was hoisted
    // `cache` is the owner's decided-once flag (Block::hoistNeed / Callable::
    // hoistNeed): -1 undecided, 0 nothing to hoist, 1 something. See the definition.
    void hoistExprDecls(const std::vector<StmtPtr>& stmts, Env* env, DecidedOnce<signed char>* cache = nullptr, bool everyDecl = false);
    void declareSkippedLexicals(const std::vector<StmtPtr>& stmts, Env* env) { hoistExprDecls(stmts, env, nullptr, /*everyDecl=*/true); }
    // A `my` this block declares and a sub hoisted into it closes over exists
    // from block entry, as the mainline's lexicals do. See Interpreter.cpp.
    // (a routine's or a pointy block's body too: the cache is the Callable's)
    void predeclareSubClosures(const std::vector<StmtPtr>& stmts, DecidedOnce<signed char>& cache, Env* env);
    void predeclareSubClosures(Block* b, Env* env) { predeclareSubClosures(b->stmts, b->subClosureDecls, env); }
    // Pads (PADS-PLAN.md): build (or fetch) the layout for one owner body and
    // annotate its dominated VarExprs with (slot, owner). Cached per BODY
    // address; thread-safe (padMu_). `params` supplies the owner's parameter
    // names (slots 0..k-1); null for the mainline. Returns null when the owner
    // has no slot candidates (or too many for the 64-bit liveness mask).
    std::shared_ptr<const PadLayout> resolvePads(const std::vector<StmtPtr>& stmts,
                                                 const std::vector<Param>* params,
                                                 bool withSelf = false,
                                                 const char* who = nullptr,   // for RAKUPP_SLOT_TRACE
                                                 const std::vector<std::string>* placeholders = nullptr,
                                                 bool topicSlot = false);     // a bare block's `$_` (topicReadOnly)
    // …and put a Callable's layout on a fresh call frame, resolving it at the
    // first call. Before any define: the params are the first slots to land.
    void attachPads(Callable& c, Env& env);
    std::mutex padMu_;
    std::unordered_map<const void*, std::shared_ptr<const PadLayout>> padLayouts_;
    // May a reusing loop skip the per-iteration scope clear and overwrite the
    // topic in place? Cached on the Block (flatLoop). See the scan in
    // InterpreterCore.cpp for the exact rules.
    bool flatLoopBody(Block* b);
    bool scopelessBlock(Block* b);   // an `if` branch that needs no scope of its own (Block::scopeless)
    // The pad pointer for an annotated reference, or null (not annotated, not
    // live, or running under a frame chain the annotation does not belong to
    // — the derive-and-compare rule from PADS-PLAN.md, shared by every fast
    // path that wants a slot).
    Value* padPtr(const VarExpr* ve) { return padPtrIn(ve, tctx().cur.get()); }
    // …from a scope the caller already holds (one thread_local read for
    // several lookups)
    bool selfCatAssign(Binary* b, Value* slot, Env* cur);   // `$s = $s ~ X` in place
    static Value* padPtrIn(const VarExpr* ve, Env* cur) {
        int ps = ve->padSlot;
        if (ps < 0) return nullptr;
        const void* owner = ve->padOwner;
        for (Env* pf = cur; pf; pf = pf->parent.get()) {
            if (!pf->layout) continue;
            if ((const void*)pf->layout == owner)
                return ((pf->padLive.load(std::memory_order_acquire) >> ps) & 1) ? pf->pad[ps].deref() : nullptr;
            // An inline block's pad between here and the owner: step past it.
            // A routine's or the mainline's decides — never skip past one.
            if (!pf->layout->inlineBlock) break;
        }
        return nullptr;
    }
    // The layout a pad-annotated reference was resolved against: what its
    // declaration said about the slot (PadLayout::simple), lexically.
    static const PadLayout* padOwnerLayout(const VarExpr* ve) {
        return static_cast<const PadLayout*>((const void*)ve->padOwner);
    }
    void enforceTypedAssign(const VarExpr* v, Value& rhs);
    void nativeStrStore(Value& v);   // what a store into a `my str` leaves there: a Str, or a refusal
    void enforceTypedAssign(const std::string& nm, Value& rhs); // typed-assign contract, shared by `=` and atomic-assign
    void enforceTypedValue(const std::string& nm, const std::string& want, Value& rhs, Env* en); // …its check, type known
    Value quantStore(Value& q, Value key, Value v);  // `$sh<k> = v` on a SetHash, BagHash, MixHash
    Value rtElemStore(Value& base, const Value& key, bool isHash, Value v, const char* name);   // a compiled `C[k] = v` the container judges
    Value& rtElemPlace(Value& base, const Value& key, bool isHash);   // …and the place, where rtIndexRef has no rule for C
    // A subscript of an object, where the program or the class answers it (InterpreterCalls.cpp)
    Value* userSubscript(const Index* ix);                         // the program's own `postcircumfix:<{ }>` for these brackets, or null
    Value userSubscriptKey(Index* ix);                             // …its second argument
    void userSubscriptAdverbs(const Index* ix, ValueList& args);   // …and the adverbs, as the named arguments they are
    bool userSubscriptTakes(const Value& fn, const ValueList& args);
    bool userSubscriptRead(Index* ix, const Value& base, Value& out);
    bool userSubscriptPlace(Index* ix, const Value& base, Value*& place, bool asInvocant);   // the container it answers
    enum class UserStore : char { No, Done, Place };
    UserStore userSubscriptStore(Assign* a, const Value& base, Value& out, bool sink);   // `$obj<k> = v` through it
    UserStore userSubscriptTarget(Assign* a, Value& out, bool sink);
    bool bindObjectElem(Assign* a, const Value& base, Value& out);   // `$x := $obj<k>`: the element's container
    Value objectSliceStore(Value& obj, const Value& keys, const Value& rv, bool isHash, bool wholeSlice);
    Value rtTypedScalarStore(Value rhs, const char* want, const char* nm);   // --exe: a store into a typed `$`
    Value rtOuterScalarStore(Value rhs, const char* nm);   // …into an interpreter-held `$` (a module routine's)
    // The striped-lock pool shared by cas, the atomic-* family, and Channel:
    // real mutual exclusion in parallel (no-GIL) mode, negligible uncontended
    // cost under the GIL. Recursive so a holder may re-enter its own stripe.
    static std::recursive_mutex& atomicStripe(const void* p);
    // …and that stripe, locked: what ParStripe takes (RAKUPP_STRIPE_STATS counts here)
    static std::unique_lock<std::recursive_mutex> lockStripe(const void* p);
    // a copy of the entry under `key`, taken while no other thread can delete
    // the entry or store to it; false when there is none (InterpreterOperators.cpp)
    bool hashEntryRead(const ValueHash& h, const std::string& key, Value& out) const;
    // Parallel-mode-only stripe over a USER container's structural op (Array
    // growth, Hash find-or-insert) — the no-crash half of the memory model
    // (P3). Under the GIL it constructs to nothing, so the single-threaded
    // hot path pays a predicted branch and nothing else. Never hold one
    // around user code, and never WAIT for one while holding another: two
    // addresses with nothing in common can share a stripe, so two threads,
    // each on data of its own, would wait for each other for ever.
    // (hashEntryRead is how to hold two.)
    struct ParStripe {
        std::unique_lock<std::recursive_mutex> l;
        ParStripe(const Interpreter& I, const void* p) {
            // engage only in parallel mode AND while workers are LIVE: before
            // the first spawn and after the last join a single thread cannot
            // race itself, so a single-threaded program under
            // RAKUPP_PARALLEL=1 pays two predicted branches and nothing else
            // (the P5 gate: the machinery must be free when one thread runs —
            // the stripe tax was pushing big compute files past the roast
            // timeout with zero threads in them).
            // The load is ACQUIRE: a worker decrements liveWorkers_ before
            // anyone joins it, so reading 0 is the only edge from its last
            // store to the unlocked access that follows (a relaxed 0 let the
            // owner copy a value the worker had already released).
            if (I.parallelMode_ && I.liveWorkers_.load(std::memory_order_acquire) > 0)
                l = lockStripe(p);
        }
    }; // pre-declare `my` vars buried in expressions (ternary/nqp branches) — Raku block scoping
    // PARALLEL-SCALING-PLAN P3: a lexical slot no other thread can reach skips
    // the stripe. Private = the layout's static mask (resolvePads) and the
    // frame's run-time mask (Env::padEscaped) both clear, the slot not a shared
    // cell, and the program not reaching frames through dynamic scope.
    // RAKUPP_PRIVATE_SLOTS=0 stripes every slot, as before; =all treats every
    // slot as private (debug only: it is how a contract test proves it can fail).
    int privateSlots_ = 1;                       // 0 off, 1 on, 2 all
    std::atomic<bool> privateSlotsOff_{false};   // set once, never cleared
    void privateSlotsOff(const char* why, int line);
    void unitSharingScan(const std::vector<StmtPtr>& stmts, bool module);   // an EVAL's or a module's unit
    void preinstallOurCells(const Program& prog);   // …and its `our`s' cells, before it runs (O29)
    void applyModuleEscapes();                     // …a module's names, once the mainline has its layout
    std::unordered_set<std::string> moduleNamed_;  // (both under padMu_)
    bool moduleNamedAll_ = false;
    // P2: every slot of every frame from `e` outwards may now be reached from elsewhere
    static void escapeChain(Env* e);
    // …only the slot `n` names in frame `e` (a Proxy that reads it by name)
    static void escapeName(Env* e, const std::string& n) {
        if (!e || !e->layout) return;
        auto it = e->layout->byName.find(n);
        if (it != e->layout->byName.end())
            e->padEscaped.fetch_or((uint64_t)1 << it->second, std::memory_order_relaxed);
    }
    // …every slot an argument expression reaches, as seen from `cur` (an rw
    // link re-evaluates it later, from whatever thread writes the parameter)
    void escapeRefs(const Expr* e, Env* cur);
    bool slotPrivate(const Env* pf, int ps) const {
        if (privateSlots_ != 1) return privateSlots_ == 2;
        if (privateSlotsOff_.load(std::memory_order_relaxed)) return false;
        const uint64_t bit = (uint64_t)1 << ps;
        return !(pf->layout->sharedMask & bit) &&
               !(pf->padEscaped.load(std::memory_order_relaxed) & bit) && !pf->pad[ps].isCell();
    }
    // P2: may `raw`, a slot of frame `owner`, be promoted to a shared cell in
    // place? Promotion rewrites a several-word Value, so not while another
    // thread can be reading it: workers live and the slot not private (a map
    // entry, which this cannot prove private, counts as reachable).
    bool promotionSafe(const Env* owner, const Value* raw) const {
        if (!(parallelMode_ && runningBodies_.load(std::memory_order_acquire) > 0)) return true;   // (acquire: see ParStripe)
        if (!owner || !owner->layout || owner->pad.empty()) return false;
        const Value* b = &owner->pad[0];
        if (raw < b || raw >= b + owner->pad.size()) return false;
        return slotPrivate(owner, (int)(raw - b));
    }
    // P5: is `cell`, the container a name resolved to in frame `owner`, a
    // private pad slot? `why` gets the reason when it is not, for the trace.
    bool cellPrivate(const Env* owner, const Value* cell, std::string* why = nullptr) const {
        if (owner && owner->layout && !owner->pad.empty()) {
            const Value* b = &owner->pad[0];
            if (cell >= b && cell < b + owner->pad.size()) {
                const int ps = (int)(cell - b);
                if (slotPrivate(owner, ps)) return true;
                if (why) {
                    const PadLayout& L = *owner->layout;
                    if (privateSlots_ == 0 || privateSlotsOff_.load(std::memory_order_relaxed))
                        *why = "private slots are off";
                    else if ((L.sharedMask >> ps) & 1)
                        *why = ps < (int)L.sharedWhy.size() && !L.sharedWhy[ps].empty() ? L.sharedWhy[ps] : "shared";
                    else if ((owner->padEscaped.load(std::memory_order_relaxed) >> ps) & 1)
                        *why = "escaped at run time";
                    else *why = "a shared cell";
                }
                return false;
            }
        }
        if (why) *why = "not a slot of its own frame";   // a map entry, a cell's inside
        return false;
    }
    // ParStripe for a lexical slot: the same two branches when no worker is
    // live, and when one is, no lock for a slot that is private. Only its own
    // thread can touch a private slot, so ANY access to it may skip the stripe
    // (through the pad or by name): the pointer alone decides, found in the
    // pad of a frame on the current scope chain. The search is out of line,
    // as lockStripe is: inlined, it grew the frames of the hot paths.
    // `acc` says what the access is, for --race (which checks it under the
    // stripe, so a location's shadow sees its accesses in their real order).
    struct SlotStripe {
        std::unique_lock<std::recursive_mutex> l;
        SlotStripe(const Interpreter& I, const void* p, RaceAcc acc) {
            if (I.parallelMode_ && I.liveWorkers_.load(std::memory_order_acquire) > 0)   // (acquire: see ParStripe)
                l = I.lockSlotStripe(p);
            if (RAKUPP_RACE_ON()) I.raceSlot(p, acc);
        }
    };
    std::unique_lock<std::recursive_mutex> lockSlotStripe(const void* p) const;
    // --race: `p` is a scalar location when it is a pad slot of a frame on the
    // current scope chain (and not a private one), the inside of a cell one of
    // those frames holds, or one of their variables. Anything else (an element,
    // an attribute, a temporary) is not this hook's (RaceDetector.cpp).
#if defined(__GNUC__) || defined(__clang__)
    [[gnu::cold, gnu::noinline]]
#endif
    void raceSlot(const void* p, RaceAcc acc) const;
    // …and a container location as the report names it, where an access is
    // (its file and line, as one int), and the routines it is in (RaceDetector.cpp)
    std::string raceLocName(int kind, const void* c, uint64_t sub, const std::string* key) const;
    int raceSite() const;
    std::string raceBacktrace() const;
    // …the same, for a store or a load the stripes do not cover, in place:
    // `raceW(lv) = v;` for `*lv = v;`, `raceR(p)` for `p` before a read
    Value& raceW(Value* lv) const { if (RAKUPP_RACE_ON()) raceSlot(lv, RaceAcc::Write); return *lv; }
    template <class P> P raceR(P p) const { if (RAKUPP_RACE_ON() && p) raceSlot(p, RaceAcc::Read); return p; }
    // The torn-copy contract for a read-modify-write (OP=). What it computes
    // from is slotView: the slot itself while no other thread can reach it,
    // else a copy taken under its stripe, because another thread's store frees
    // what a reference reads (two threads' `$s ~= "a"` crashed on a double
    // free). slotStore puts the result back under the stripe. No lock is held
    // in between, so the operator may run user code.
    const Value& slotView(const Value* p, Value& copy) const {
        SlotStripe rs(*this, p, RaceAcc::None);
        return rs.l.owns_lock() ? (copy = *p) : *p;
    }
    Value slotRead(const Value* p) const { SlotStripe rs(*this, p, RaceAcc::None); return *p; }
    // What an assignment answers: the slot's value, copied under its stripe.
    // Its store has let the stripe go by then, and another thread's store
    // frees what an unlocked copy is still counting (private-eval under TSan).
    Value slotOut(const Value* p, bool sink) const { return sink ? Value::any() : slotRead(p); }
    void slotStore(Value* p, const Value& v) const { SlotStripe ws(*this, p, RaceAcc::Write); *p = v; }
    void slotStore(Value* p, Value&& v) const { SlotStripe ws(*this, p, RaceAcc::Write); *p = std::move(v); }
    void opAssignArith(Value* lv, const char* op, const Value& r);          // `*lv = applyArith(op, *lv, r)`, so
    void opAssignArith(Value* lv, const std::string& op, const Value& r);   // (InterpreterOperators.cpp)
    bool catAssignInPlace(Value* lv, const Value& r);   // `$s ~= x` appending in place, under the stripe
    void applySubTraits(SubDecl* sd); // run user `is` traits of a hoisted sub at its textual position
    void applyParamTraits(const std::vector<Param>& params, const Value& fn); // …and a signature's PARAMETER traits
    // subset NAME of BASE where EXPR — refinement types for dispatch and ~~
    // langRev: the revision the subset was DECLARED under. Rakudo's SubsetHOW
    // records it (that is what `Even.^ver` reports, "6.d" or "6.e"), and it is
    // not decoration — the metamodel keys type-check behaviour off it.
    struct SubsetInfo { std::string base; const Expr* where = nullptr; int langRev = 1;
                        int defConstraint = 0;             // the base type's :D / :U smiley
                        bool coerce = false;               // `of Str()` — coerce, then check
                        std::string coerceFrom;            // `of Num(Str)` — "Str" ("" = Any)
                        std::shared_ptr<Env> declEnv;      // the where-clause CLOSES over its declaration scope
                        // a literal `where { … }` block, evaluated ONCE: one closure,
                        // so a `state` inside it persists across checks, as in Rakudo
                        std::shared_ptr<Value> whereBlock;
                        Value howObj;                      // its own .HOW, made on first ask (or by new_type)
                        std::string shownName; };          // `K::S` for one declared in package K, `my` too
    StrMap<SubsetInfo> subsets_;
    // operator → the not-yet-declared type names of each candidate that armed
    // it provisionally (noteUserInfixCandidate); decided again as classes and
    // subsets are declared (reviewUserInfixPending, InterpreterBinding.cpp)
    std::unordered_map<std::string, std::vector<std::vector<std::string>>> userInfixPending_;
    // per-site `ff`/`fff` flip-flop latch + how many elements since it fired
    // (the result while on is that count, not a Bool)
    long long anonMixinSeq_ = 0; // names the anonymous role a value mixin composes
    struct FlipFlop { bool on = false; long long seq = 0; };
    // keyed by (site, CLONE): a `sub` declared inside a loop body is a fresh
    // closure each time round, and Raku gives each clone its own flip-flop
    // state — the same thing `state` variables get, anchored on the same env.
    std::map<std::pair<const void*, const void*>, FlipFlop> ffState_;
    std::unordered_map<const void*, Value> beginCache_;   // expression BEGIN: once per node
    std::mutex beginCacheMu_;
    void checkBareSubsetDecl(const VarExpr* ve, char sigil);
    void checkPrivatePermission(const std::string& qualified);
    // The class whose `$!x` the running code says: the one its method belongs to (a block's, the
    // method it is written in), or "". And, for it or a given `owner`, the slot's key and declaration
    const std::string& attrOwnerHere();
    const std::string& attrSlotFor(const ObjectData* od, const VarExpr* ve, std::string& buf);
    const std::string& attrSlotHere(const ObjectData* od, char sigil, const std::string& bare, std::string& buf);
    const std::string& attrSlotKey(const ObjectData* od, char sigil, const std::string& bare, const std::string& owner, std::string& buf);
    static const ClassAttr* attrDeclOf(const ClassInfo* ci, char sigil, const std::string& bare, const std::string& owner);
    const ClassAttr* attrDeclHere(const ClassInfo* ci, char sigil, const std::string& bare);
    // `env` binds `self` for code of the class `owner`: noted where the class chain declares a name twice
    static void noteSelfOwner(Env& env, const Value& self, const std::string& owner);
    // the slot an attributive parameter `pname` (`submethod BUILD(:$!x)`) of `rc` writes (InterpreterOperators.cpp)
    Value& attrParamRef(ObjectData* od, const std::string& pname, const std::string& owner);
    // a `$!x` parameter's value, checked as an assignment to the attribute (MethodCallPart2.cpp)
    void checkAttrParamStore(Value& v, const Value& self, const std::string& bare, bool wasNil, const std::string& owner);
    // a short type name resolved where the routine was declared (InterpreterCore.cpp)
    bool typeMatchesInScope(const Value& v, const std::string& type, Env* scope);
    // `npos`: how many positionals the call passes
    bool multiTie(const Value& a, const Value& b, size_t npos);
    // Does Rakudo bind this candidate to learn whether it takes a call (a named
    // parameter, a `where`, a literal, a sub-signature, a type capture, a subset)?
    bool multiNeedsBindCheck(const std::vector<Param>& params) const;
    // Does this method's implicit `*%_` take the call's unclaimed named arguments?
    // Every method's does — but one declared in an `is hidden` class has none (Rakudo)
    bool methodTakesAnyNamed(const Callable& c, const ValueList& args);
    void throwIfAmbiguous(const Callable& c, const Value* best, const Value* const* matched, int n, const ValueList& as);
    bool subsetMatches(const std::string& name, const Value& v, int depth = 0);
    bool typeOrSubsetMatches(const Value& v, const std::string& type); // typeMatchesArg + subsets
    uint64_t lexicalRoutineFrame(); // the frame a `return` written here belongs to
    const Value* lexicalRoutineVal();   // …and that routine itself: `&?ROUTINE`, what `samewith` calls
    void recordLexicalRoutine();        // (a block that asks for it, as it is made)
    bool lexicalRoutineIsBlock();       // …a `start` block's own frame, which is no routine to leave
    Value varContainerName(const std::string& vn);   // `@a.VAR.name`: a parameter's is its container's
    // Nested BEGIN/CHECK/INIT phasers run before the code around them, in a
    // STATIC environment of the scopes that enclose them (the lexicals exist,
    // unset, as they do at Rakudo's compile time). The first run of each such
    // scope takes its lexicals from there; each phaser's value is kept.
    std::unordered_map<const void*, std::shared_ptr<Env>> staticEnvs_;
    std::unordered_set<const void*> staticSeeded_;
    std::unordered_map<const void*, Value> staticPhaserVal_;
    void bindNestedConstants(Stmt* s, const std::shared_ptr<Env>& unitEnv);
    bool nestedConstant(Assign* a, bool sink, Value& out);
    void runStaticPhasers(const std::vector<StmtPtr>& stmts, const std::shared_ptr<Env>& unitEnv, bool unitIsLive);
    void seedStaticScope(const void* key, Env* env);
    std::string subsetTypeOfVar(const std::string& nm); // the SUBSET a `my Even $x` was declared with, or ""
    Value* compoundCheckSlot(struct Assign* a, bool& sameTypeOk); // `$e /= 2` on a constrained $e: its slot, else null
    void rereadAssigned(Expr* e, Value& v); // `($n += 2) * …`: the assigned container's value now (InterpreterCore.cpp)
    void subsetMutationCheck(const Expr* target, const Value& nv); // `$x++` / `$x += 1` on a subset-typed $x
    void coerceParam(const struct Param& p, Value& v, const std::string* typeOverride = nullptr,   // bind a `T(F) $x` parameter
                     const std::string* fromOverride = nullptr, int defOverride = -1);
    bool coerceViaTypeVar(const struct Param& p, Value& v, Env* env);   // `T $x` with T a coercion type
    // --exe: binding one TYPED `$` parameter of a natively compiled routine the
    // way the slow bind path does it — a coercion type's coercion, a coercing
    // subset's, then the type check and its X::TypeCheck::Binding::Parameter
    // (see rtBindTyped below, which settles the common cases inline)
    Value bindTypedParam(Value v, const struct Param& p);
    void bindNativeParam(const struct Param& p, Value& v);   // a native param's wrap / refusal, after the type check
    NatKind paramNativeKind(const struct Param& p);            // what a native parameter unboxes to (None: boxed)
    bool nativeParamTakes(const Value& v, NatKind k);         // does a native parameter of kind k bind v?
    [[noreturn]] void throwNativeUnbox(const Value& v, NatKind k);   // …and Rakudo's refusal when it does not
    Value stepValue(const Value& cur, bool up);              // what `++` / `--` store (.succ / .pred)
    // A typed container (`my Int @a`, `has Str @.d`, `my Str %h`) checks EVERY
    // value that enters an element, exactly as a typed scalar checks its
    // assignment: assignment, slice assignment, list initialisation and the
    // structural mutators all funnel through here. `elemTypeOf` is the value
    // half of a container's `ofType` (a hash's is "valueType,keyType"); an
    // empty one, or Any/Mu, checks nothing. `symbol` names the container in
    // the message when the site knows it ("@a", "@!data").
    std::string elemTypeOf(const Value& container);
    static bool isItemValue(const Value& v);
    [[noreturn]] void itemIndexOutOfRange(long long i);
    std::string scalarVarType(const std::string& nm);
    std::string elemTypeForStore(const Value& container, bool isHash);   // …or a native array's own (`int8`)
    std::string nativeElemTypeOf(const Value& container);   // `int8` of a `my int8 @a`, or ""
    void nativeElemStore(const std::string& t, Value& v, char how, long long idx = 0, const std::string& op = "", Value* handed = nullptr);
    void nativeElemTag(const std::string& t, Value& v);   // …an alias of one (`for @n { $_ = … }`) carries its tags
    // …and an element of one handed to a routine is the native it holds: an
    // argument `@a[$i]` (evalArgs), the items `.map` / `.grep` / `.first` give a block
    [[gnu::noinline]] void nativeIndexTag(const struct Index* ix, Value& v);
    void nativeElemsTag(const Value& arr, ValueList& items);
    void nativeElemsTag(const Value& arr, Value& v);
    std::string nativeElemTypeAt(const Expr* e);   // the native type of the array `@n[…]` names, or ""
    std::string nativeLoopElemType(const Value& src, const Expr* e);   // …of the array a `for` walks
    Value elemAliasGuard(const Value& container, bool isHash, const std::string& symbol);   // what a store through an alias of an element answers to (#184)
    Value elemAliasStore(const Value& guard, Value v);   // …one such store: reset, coerced, or refused
    Value elemGuardAt(const Expr* e, std::string* nativeT = nullptr);   // …of the element `@a[i]` names, or Any
    Value elemLoopGuard(const Expr* e);                  // …of the array behind a `for`'s view (`@a.grep(…)`)
    bool bindElemMethodAlias(Assign* a, Value& out);     // `$x := @a.AT-POS(1)`: the element's container
    bool mapHashValues(MethodCall* mc, Value& out);      // `%h.values.map(…)` over the hash's own values (MethodCallTail.cpp)
    Value sliceElemStore(const Value& container, bool isHash, Value& v, const std::string& symbol);
    Value sliceStoreResult(const Value& container);
    void checkElemType(const std::string& want, const Value& v, const std::string& symbol);
    void checkElemType(const Value& container, const Value& v, const std::string& symbol = "") {
        std::string w = elemTypeOf(container);
        if (!w.empty()) checkElemType(w, v, symbol);
    }
    // A parameter may be typed by a CONSTANT holding a type object — Needle::
    // Compile's `my constant StrType = Str but Type` is the case that found it.
    // The signature carries the CONSTANT's name, which names no class, so the
    // check fell through to the lenient unknown-type default and the candidate
    // never outranked its plainer sibling. Answers the type's own name, or the
    // name unchanged. Only consulted for names the class and subset tables do
    // not know, and memoized: such names are otherwise the lenient path, so the
    // lookup must not run per dispatch.
    const std::string& typeAliasTarget(const std::string& name);
    std::unordered_map<std::string, std::string> typeAliasCache_;
    std::mutex typeAliasMu_;   // …which `start` blocks' dispatches fill at once (held for a find or an insert only)
    // GENERALISE-PLAN phase 3: the core type names a top-level user class took. Such a class is registered
    // under the name plus kOwnTypeMark, shows the plain name (ClassInfo::dispName), and is what the name
    // means only where its declaration is in scope (ownNamesake: its registry name there, else null).
    static constexpr const char* kOwnTypeMark = "\x1e";
    // `Metamodel::ClassHOW.new_type(:name<Same>)` is a new type whatever is called Same already. The first of
    // a name is registered under it; any other under the name, a number in two control characters, and
    // kOwnTypeMark, and shows the plain name (ClassInfo::shownName). Registers `ci`, named as it was asked for.
    Value registerRuntimeType(const std::shared_ptr<ClassInfo>& ci);
    std::string runtimeTypeKey(const std::string& name);   // (InterpreterBinding.cpp)
    std::atomic<unsigned> runtimeNamesakes_{0};
    const std::string* ownNamesake(std::string_view name, Env* scope = nullptr);   // (MethodCallEntry.cpp; `scope`: a routine's declaring scope, else the running one)
    const std::string& paramTypeFor(const struct Param* p, const Value& cand);    // a parameter's type as its routine's scope reads it
    void retypeNamesake(const std::string& type, Value* slot, Env* de, const std::string& name);   // a predeclared `my Int $x`, once `class Int` has run
    Value declTypeObj(const std::string& t) { if (touched(Touch::CoreName)) if (const std::string* own = ownNamesake(t)) return Value::typeObj(*own); return Value::typeObj(t); }   // `my Int $x`: the type object the scope means
    // `.^add_fallback(&condition, &calculator)`, keyed by type name: consulted
    // for a method nothing else answers (S12 fallbacks; advent2013-day09 adds
    // one to the built-in Pair)
    std::map<std::string, std::vector<std::pair<Value, Value>>> addedFallbacks_;
    // Types a `my ::foo $x` brought into being with nothing else behind them:
    // bare, outside Mu, so even `.gist` is not there (S02-names-vars/names.t)
    std::set<std::string> bareStubTypes_;
    bool typeMatchesResolved(const Value& v, const std::string& type); // type objects only: subset names resolve to their base chain, and UInt tolerates undefined (Rakudo's core UInt guards definedness in its where)
    Value evalNqpOp(NqpOp* n); // the `use nqp` compatibility subset (zero-cost when unused)
    // lone-candidate bind: throw X::TypeCheck::Binding on mismatch. blockParam
    // says the signature belongs to a Block, whose untyped parameters are
    // Mu-constrained where a Routine's are Any-constrained.
    // `whereVerified`: set when the multi dispatcher already accepted this
    // candidate for these values, so a SUBSET parameter's `where` must not be
    // evaluated a second time. The nominal/smiley checks above it still run.
    // sigEnv: the environment this signature is binding into, so that a parameter
    // typed by a `::T` capture can be resolved to what T actually captured. It is
    // read ONLY on the path where `p.type` does not name a real type — the rare
    // one — so an ordinary bind pays nothing for it.
    static bool literalKindFits(const Param& p, const Value& v);   // …or could be it, going by v's type alone
    bool literalParamAccepts(const Param& p, const Value& v);   // `sub f("a")`: v is that literal
    bool memberParam(const Param& p, Env* from, Value& member);   // `sub f(a)`: a bare enum member as a parameter
    bool literalAccepts(Value lit, const Value& v);   // …given the literal's value (--exe multi guards)
    void typeCheckBind(const Param& p, const Value& v, bool blockParam = false,
                       bool whereVerified = false, Env* sigEnv = nullptr);
    void typeCheckBindImpl(const Param& p, const Value& v, bool blockParam, bool whereVerified, Env* sigEnv);
    Value paramObjectFor(const Param& p);   // p's Parameter object, from the signature being bound
    // PSEUDO-PACKAGES as live stashes (S02): `MY::`, `OUTER::OUTER::`,
    // `CALLER::UNIT::`, … — an object whose AT-KEY/BIND-KEY/EXISTS-KEY look
    // the name up in the scope the chain designates, at the time of asking.
    bool rxRestricted(); // `no MONKEY-SEE-NO-EVAL` in scope: interpolated regex strings may not hold code
    Value makePseudoStash(const std::string& chain);
    Value pseudoStashCall(const std::string& m, const Value& self, ValueList& args);
    bool pseudoStashGet(const Value& self, const std::string& key, Value& out);
    static bool isPseudoChain(const std::string& chain);
    std::string symRefName(SymbolicRef* sr, bool* callerHead = nullptr, std::string* rawOut = nullptr, bool* settingTail = nullptr); // effective name of a multi-segment symbolic ref (callerHead: it began with CALLER::; settingTail: a SETTING::/CORE:: head followed it, so the name is the builtin's)
    void checkDeclTypeSane(const VarExpr* ve);
    [[noreturn]] void throwUndeclaredVar(const std::string& name,
                                         const std::vector<std::string>* extraCands = nullptr);
    std::vector<std::string> typeSuggestions(const std::string& name);    // "Did you mean" for a type
    [[noreturn]] void throwInvalidParamType(const std::string& type);
    bool paramTypeUndeclared(const std::string& t);
    std::string noMatchProfile(const Value& self, const ValueList& as, bool withInvocant);
    [[noreturn]] void throwMultiNoMatch(const Value& codeVal, const ValueList& as);   // a multi sub no candidate took
    [[noreturn]] void throwMethodNoMatch(const Value& codeVal, const Value& self, const ValueList& as); // …a method
    [[noreturn]] void rtMultiNoMatch(const std::string& name, ValueList cands, const ValueList& as,
                                     const std::string& cls = ""); // …compiled code's (cls: a method's class)
    std::string subsetNominal(const std::string& type);   // `subset CN of Str …` → Str
    void refuseUnpassedSubset(const Param& p);            // …whose `where` an unpassed default must pass
    [[noreturn]] void throwNeedleNoMatch(const Value& inv, const std::string& m, const ValueList& args);
    // `next`/`last`/`redo` (kind 1/2/3) called WITH arguments — `next(L)`,
    // `last $label`, `next OUTER`, 6.e's `last $value`: always throws
    [[noreturn]] Value loopControlWith(int kind, const ValueList& as);
    bool codeSigAccepts(const struct Param& p, const Value& code, Env* sigEnv = nullptr);
    std::vector<std::string> routineSuggestions(const std::string& name); // …for a routine
    void checkNativeArrayParam(const std::string& t);
    [[noreturn]] void throwTyped(const std::string& type,
                    std::vector<std::pair<std::string, std::string>> attrs,
                    const std::string& message); // typed exception OBJECT with attributes
    [[noreturn]] void throwTypedV(const std::string& type,
                    std::vector<std::pair<std::string, Value>> attrs,
                    const std::string& message); // same, attribute values as Values
    Value checkRetType(const Callable& c, Value v); // enforce declared return type
    Value checkRetTypeOfProxy(const Callable& c, Value v); // …on what a Proxy holds (InterpreterCalls.cpp)
    unsigned retFastDecide(const Callable& c);       // …and its accepting shortcut (InterpreterCore.cpp)
    unsigned retFastCore(const Callable& c, const std::string& base);   // …for a CORE type (InterpreterBinding.cpp)
    static bool retFastCoreFits(unsigned code, const Value& v);
    unsigned retFastParent(const Callable& c, const std::string& base);   // …for a parent type or role of a core value (RetFast.cpp)
    static unsigned retFastPlainKind(const Value& v);                     // which plain core value `v` is, 0 for none
    // the default constructor's build: attributes, argument checks, BUILD/TWEAK
    // (Construct.cpp)
    // (`into`: the object to build, a fresh one when null)
    Value constructDefault(const std::shared_ptr<ClassInfo>& ci, ValueList& args, const std::string& nb, PRef<ObjectData> into = nullptr);
    // `$obj.BUILDALL(@positionals, %named)`, Mu's: the default construction
    // on an object that is there already, as a `bless` written out by hand
    // has it (`self.CREATE.BUILDALL(Empty, %named)`). PlainFill.cpp
    Value buildAll(const Value& obj, const Value& named);
    // `$!name = EXPR` straight into the slot (MethodCallPart2.cpp); null: the full path
    Value* attrAssignLane(struct Assign* a);
    Value* attrNativeStore(struct Assign* a, struct ObjectData* od, const std::string& bare, bool num);   // …of a `str` or a `num`
    Value makeTypedEx(const std::string& type,
                    std::vector<std::pair<std::string, Value>> attrs,
                    const std::string& message); // build (don't throw) a typed exception object
    // A soft IO failure whose exception is a real INSTANCE, so `.path`,
    // `.os-error` and `.trying` answer. Storing a bare type object in the
    // Failure — which every IO operation here used to do — leaves an
    // exception that can only say its own name, so a caller asking a failed
    // copy which file it was about got Nil.
    Value ioFailure(const std::string& type,
                    std::vector<std::pair<std::string, Value>> attrs,
                    const std::string& message);
    static bool exprHasWhateverLit(const Expr* e); // does the expression contain a literal `*`? (curry test)
    // Did a Whatever / WhateverCode operand ARRIVE as a value (a variable, a
    // return, an element) rather than come from a `*` written at this site?
    // Currying is syntactic: only a written star composes.
    static bool whateverArrivedAsValue(Binary* b, const Value& l, const Value& r);
    bool metaInfixCurries(const Binary* b);   // `(1, 2) X~~ *.so`: a written `*` under a metaoperator
    Value metaInfixCurry(Binary* b);
    Value applyMetaInfix(const std::string& op, const Value& l, const Value& r);
    // `»`.method over a container, shared by the direct and the curried paths
    Value hyperMethodEach(const Value& inv, const std::string& m, ValueList& args, bool maybe = false);
    bool assignMultiDimSlice(Expr* target, const Value& rhs); // `\x` bound to `@a[*;0]`, assigned
    Value withDimslipAsMultiDim(Index* ix, const std::function<Value()>& f); // `@a[|| @dims]` as `@a[d0;d1;…]`
    std::shared_ptr<ClassInfo> pickRoleVariantArgs(const std::shared_ptr<ClassInfo>& group, const std::vector<ExprPtr>& exprs);
    std::shared_ptr<ClassInfo> pickRoleVariant(const std::shared_ptr<ClassInfo>& group, size_t n); // `does R[a,b]` → its arity's candidate
    std::shared_ptr<ClassInfo> pickRoleVariantValues(const std::shared_ptr<ClassInfo>& group, const ValueList& vals);
    // `is DEPRECATED` bookkeeping, read (and cleared) by `Deprecation.report`
    struct DeprecationRec { std::string kind, name, from, with; std::vector<int> lines; };
    std::vector<DeprecationRec> deprecations_;
    void noteDeprecation(const std::string& kind, const std::string& name, const std::string& from,
                         const std::string& with, int line);
    std::mutex deprecM_;
    std::shared_ptr<std::string> deprecationFor(SubDecl* sd);
    void noteDeprecatedCall(const Callable& c, int line);
    Value deprecationReport();
    // thread_local like the call registers above: written per-block / per-
    // statement on every thread (the next TSan reports after the registers)
    RAKUPP_CONSTINIT static thread_local bool hoistingSubs_;
    // class/grammar/role declarations already created by a hoist pass, counted so
    // a recursive re-entry of the same statement list stays balanced
    std::unordered_map<const ClassDecl*, int> hoistedTypes_;
    // class/grammar/role declarations seen ahead in a scope but not yet created,
    // per name in textual order (a role group, a stub and its completion)
    std::unordered_map<std::string, std::vector<ClassDecl*>> pendingTypes_;
    bool typeDeclBuilt(const ClassDecl* cd);   // this very declaration already made its type
    void notePendingType(ClassDecl* cd);
    bool materializePendingType(const std::string& name); // true while hoistSubs is registering (defers trait application)
    void materializeTypesBetween(const ClassDecl* stub, const ClassDecl* completion);   // #172: what lies between, first
    void breakSelfClosures(const std::shared_ptr<Env>& env); // drop the closure back-edge of any non-escaped nested sub, so a frame with a self-closured sub can be freed (a frame something else still holds keeps them)
    void runProcPromise(Value& promise, double timeoutSec); // run a Proc::Async .start promise (with optional timeout)
    // ENTER/FIRST at block entry (source order). `firstOnce` is the closure being
    // called, whose FIRST runs on its first call only; a block run in place has none.
    void runEnterPhasers(const std::vector<StmtPtr>& stmts, Callable* firstOnce = nullptr, bool valuePh = false);   // (valuePh: entryWork bit 64)
    void runUnitEntryPhasers(const std::vector<StmtPtr>& stmts, Value* tail = nullptr);   // a program's or an EVAL's FIRST and ENTER
    Value callCached(const Value& codeVal, ValueList args, const std::vector<ExprPtr>* rwArgs, bool ownFrame,
                     bool arityCheck, bool whereVerified);   // `is cached` (InterpreterCalls.cpp)
    void markCached(Value& code, const void* decl);   // one cache per DECLARATION, shared by its clones
    Value valuePhaser(BlockExpr* be);   // a phaser in TERM position: its value, from its phase
    void runFirstPhasers(const std::vector<StmtPtr>& stmts); // FIRST once before a loop's first iteration
    void runLastPhasers(const std::vector<StmtPtr>& stmts);  // LAST once after a loop's last iteration
    // LEAVE/KEEP/UNDO at block exit (reverse order). `ok` selects which conditional
    // phasers fire: LEAVE always, KEEP only on a successful exit, UNDO only on an
    // unsuccessful one (an exception / control exception leaving the block).
    // `tempMark` is how many `temp` restores the scope already owed on ENTRY: a
    // block that runs in an env it did not create (a statement-modifier loop body
    // reuses the caller's) must unwind only the temps IT pushed.
    void runLeavePhasers(const std::vector<StmtPtr>& stmts, bool ok = true, size_t tempMark = 0, int postOk = -1);
    void runNextPhasers(const std::vector<StmtPtr>& stmts, const std::shared_ptr<Env>& scope); // NEXT at each loop iteration's end
    // (the body a loop drives FIRST for is t_hot.poll.firstBody)
    // EVAL. `incompleteOut` (REPL only) turns a parse that died on end-of-input
    // into a soft "give me more" answer instead of a thrown syntax error.
    // `checkOnly` is `EVAL $code, :check`: compile it — parse, then BEGIN and
    // CHECK — and stop short of the mainline.
    std::pair<long, long> dynQuantLimits(const Value& v, bool unboundedHint); // `** { … }` bounds
    Value evalString(const std::string& src, bool mainlinePH = false, bool* incompleteOut = nullptr,
                     bool checkOnly = false);
    void installRuleResolved(ClassInfo* ci, const GrammarRuleDecl& r);   // `token t:sym(EXPR)`
    Value matchSubscriptAdverb(const Value& base, Index* idx, bool& done);  // `$<a>:exists`, `$0:kv`, …
    bool cmpEndlessLazy(const Value& l, const Value& r, Value& out);      // `(1..Inf).Seq cmp (1, 2)`
    Value roleBodyHow(const Value& inv);                                  // `$*PACKAGE.HOW` in a role body
    Value* roleOwnHowIfAny(const Value& inv);                             // …that one, when it was ever made
    bool roleOwnValue(const Value& inv) const;                            // a role-body or role-candidate value
    Value concreteRoleRoles(const Value& how);                            // a ConcreteRoleHOW's `@!roles`
    // a metaclass's hooks as a class finishes composing: each role's own
    // `specialize_with`, its concretization's `add_method`, the class's
    // `incorporate_multi_candidates` (InterpreterBinding.cpp)
    void metaComposeHooks(ClassInfo* ci, const ClassDecl* cd, const std::string& clsName,
                          std::vector<std::pair<std::shared_ptr<ClassInfo>, std::string>> roles,
                          const std::map<const ClassInfo*, ValueList>& roleArgs);
    void refuseValueMixin(const Value& v, const Value& base);            // `5 but Any`
    Value fatalCheckedMethodCall(Expr* e);                                // a method call under `use fatal`
    Value leanMethodCall(struct MethodCall* mc);                            // …its plain shape (InterpreterBinding.cpp)
    Value inlineBlockValue();                                             // `&?BLOCK` in an inline block
    bool tryBodySaysNoFatal(const Expr* operand);                         // `try { no fatal; … }`
    Value byCallableMinMaxPairs(const std::vector<std::pair<Value, Value>>& kvs, const Value& fn, bool wantMax);
    Value nilAttrDefault(const ClassAttr& at, const std::string& resolvedType);
    void minmaxOperands(const ValueList& items, ValueList& each, std::vector<char>* exOf);   // what `.minmax` compares
    Value minMaxPairsOf(const std::vector<std::pair<Value, Value>>& kvs, const Value& fn, bool wantMax);
    bool checkElemTypeOrShrink(const std::string& want, Value& v, const std::string& symbol, Value* growBase, size_t growSize, Value* passed = nullptr);
    Value* newGlobalSymbolSlot(const std::string& nm);                    // `GLOBAL::<Probe> = 43`
    void publishOurExport(const std::string& name, const Value& v, const std::vector<std::string>& tags); // `our &f is export = …` in its EXPORT tags
    // EXPORT_SYMBOL, as Rakudo's: `sym` in `pkg::EXPORT::TAG` for each of its
    // tags (DEFAULT when none) and ALL, the tag packages made as needed
    void exportSymbol(const std::string& pkg, const std::string& sym, const Value& v,
                      const std::vector<std::string>& tags);
    // …for what a package body declared `is export`, and what the packages
    // declared inside it exported, once the body has run
    void recordPackageExports(const std::string& pkg, const std::vector<StmtPtr>& body, Env* env);
    void exportRoutine(const std::string& sname, const Value& code, const std::vector<std::string>& tags);
    // `import P :tags`: what P exported besides its routines, by those tags
    void importPackageExports(const std::string& pkg, const std::set<std::string>& tags,
                              const std::set<std::string>& wantNames, bool askedAll);
    struct PkgExport { std::string sym; std::vector<std::string> tags; Value v; };
    std::map<std::string, std::vector<PkgExport>> pkgExports_;   // what exportSymbol put in each package's EXPORT
    std::unordered_set<std::string> exportSymbolNames_;           // …by global name (not a hand-built tag's)
    void importSymbol(Env* into, const std::string& sym, const Value& v);   // (InterpreterBinding.cpp)
    std::vector<PkgExport>* loadExports_ = nullptr;   // everything the module being loaded exports, once each
    Value hyperQualifiedCall(const std::string& method, ClassInfo* qual, const Value& inv, ValueList& args);
    void refuseUnknownQualifier(const std::string& qual, const std::string& method, const Value& inv);
    bool userShadowsCoreRole(std::string_view type);                    // `role Numeric { }` hides the core one
    // whether any user role takes a core role's name, decided per symbol
    // generation: (generation + 1) << 1 | answer, 0 = not decided
    DecidedOnce<uint64_t> coreRoleShadowKey_{0};
    // set once any `@`/`%` variable is declared with an element smiley
    // (`my Int:D @a`): until then elemSmileyOf has nothing to find
    std::atomic<bool> elemSmileyDeclared_{false};
    bool routineFromElsewhere(const Value& code);                         // an imported routine, not ours
    Value evalAttrDefaultIn(const Expr* dflt, ClassInfo* cls);             // `is default(T)` with role params bound
    bool intRangeReduce(const std::string& op, const Value& v, Value& out);   // `[+] 1..10**12` by its ends
    bool numericReduce(const std::string& op, const Value& v, Value& out);    // `[+] @nums` as `.sum` folds them (CoreLanes.cpp)
    bool longRangeReduce(const std::string& op, const Value& v, Value& out);  // `[+] 1..10**30`: by its ends, or refused
    bool typeObjectUserAccepts(const Value& l, const Value& r, Value& out);   // `42 ~~ C` with a user ACCEPTS                          // `has T $.x = Nil`
    // does a bare type-like name resolve to a type, package, constant or term
    // here — pure lookups, for the gobbled-block check of a unit about to run
    bool bareNameResolves(const std::string& n, const Program& unit, bool needOuter = true);
    void refuseGobbledBlocks(const std::vector<GobbleSiteInfo>& sites, const Program& prog, bool needOuter = true);
    // ONE scope's own symbol: what it holds, or — for a `my` further down that
    // has not run yet — the declared-but-uninitialized value (OUTER::<$x>)
    bool frameSymbol(Env* f, const std::string& key, Value& out);
    // `SETTING::<$x>` for a user variable: a 6.c/6.d EVAL's setting is the code
    // that called it; anywhere else the setting holds no such thing
    bool evalSettingSymbol(const std::string& key, Value& out);
    // a user-level EVAL: the unit is a lexical scope of its own, nested in the
    // caller's — it sees the caller's lexicals, and what it DECLARES (`my $x`,
    // `sub x {}`) stays inside it. The REPL keeps calling evalString directly,
    // so its lines still share one scope.
    Value evalOwnScope(const std::string& src, bool checkOnly = false) {
        auto sc = makeSlabShared<Env>();
        sc->parent = tctx().cur;
        sc->evalFrame = true;
        struct R { ExecContext& t; std::shared_ptr<Env> s; ~R() { t.cur = s; } } restore{tctx(), tctx().cur};
        tctx().cur = sc;
        // (its `state` variables too: each EVAL is compiled anew, and starts them again)
        struct S { ExecContext& t; Env* s; ~S() { t.curStateEnv = s; } } states{tctx(), tctx().curStateEnv};
        tctx().curStateEnv = sc.get();
        return evalString(src, /*mainlinePH=*/true, /*incompleteOut=*/nullptr, checkOnly);
    }
    // ---- REPL support (src/Repl.cpp) ----------------------------------------
    // A REPL never calls run(): it keeps ONE Interpreter alive and feeds it
    // evalString per line, so the mainline scope IS the session. These two cover
    // what run() would otherwise have done at either end.
    void replStart(std::vector<std::string> args); // define @*ARGS, arm mainline `state`
    int replRunMain();                             // --repl-after: dispatch the program's MAIN as run() would; -1 if none
    void seedSrcLines(const std::string& file, const std::string& src); // source lines for a file that is not on disk (-e)
    void traceStmt(Stmt* s);                       // --trace: one line per statement, to stderr
    void replFinish();                             // run END/deferred-END phasers, once, at exit
    // Every name visible from the current scope, for tab completion.
    std::vector<std::string> replNames() const;
    // `use Foo::Bar` -> compile lib file into global scope. `quiet` suppresses the
    // not-found warning: a runtime `require` reports failure by THROWING instead
    // (so `try require ::($m)` is silent, as in Rakudo).
    // `requireForm` marks the `require` spellings, which run no `sub EXPORT`:
    // they bind what their own list names, and a failing EXPORT cannot fail
    // the load as it does for `use`/`need`.
    // see eval(): the first of an element assignment's two subscript evaluations
    // parks its result here so the second one does not re-run the user's code.
    //
    // Per THREAD: as a field of the interpreter, two `start` blocks assigning
    // to elements at once pushed into one vector, and under load the heap was
    // corrupted ("pointer being freed was not allocated" in evalAssignInner —
    // a Webraku server with a few modules loaded died one run in three). The
    // vector is thread_local now; eval() reads it on every node, so it first
    // reads this count of entries parked on ANY thread, one relaxed load, and
    // looks up its own thread's vector only when that is not zero.
    //
    // An entry belongs to the FRAME that parked it as well as to the node: the
    // right-hand side runs between the park and the take, and when it calls
    // back into the same routine (`%h{$d.Str} = $d ?? f($d - 1) !! 'x'`), the
    // inner call evaluates the same node on the same thread and took the outer
    // call's key. ParkedSubscriptsScope, around each assignment, drops what
    // its assignment left unread, so an exception cannot strand an entry.
    // Most are read once. What an operation holds for as long as it runs
    // (HeldPlaces.cpp) answers every time: Kept, or Due until first evaluated.
    enum class Parked : unsigned char { Once, Kept, Due, Running };
    struct ParkedSubscript { const Expr* e; const Env* frame; Value v; Parked how; size_t depth; PRef<Value> place; };
    std::atomic<long> pendingSubscriptsAny_{0};
    // Reached as tctx() is (see there): a function-local thread_local cost
    // every assignment four _tlv_get_addr calls on Darwin, a guard and the
    // vector each in ParkedSubscriptsScope's constructor and destructor.
    RAKUPP_CONSTINIT static thread_local std::vector<ParkedSubscript>* parkedPtr_;
    [[gnu::noinline, gnu::cold]] static std::vector<ParkedSubscript>& parkedBind();
    static std::vector<ParkedSubscript>& pendingSubscripts() {
        std::vector<ParkedSubscript>* p = parkedPtr_;
        if (RAKUPP_UNLIKELY(!p)) return parkedBind();
        return *p;
    }
    bool anyPendingSubscripts() const {
        return pendingSubscriptsAny_.load(std::memory_order_relaxed) != 0 && !pendingSubscripts().empty();
    }
    // (what eval() asks of every node while anything is parked: cheap to say no.
    // The newest entry being a frame's further out, none is this call's, as
    // parkedFor has it: `%h{$k} = self.merge(…)` holds one at each level of the
    // recursion, and every node below walked them all)
    static bool maybeParked(const Expr* e) {
        auto& q = pendingSubscripts();
        if (q.empty()) return false;
        ExecContext& t = tctx();
        if (q.back().depth < t.callFrames.size() && q.back().frame != t.cur.get()) return false;
        for (auto& p : q) if (p.e == e) return true;
        return false;
    }
    bool takeParkedSubscript(const Expr* e, Value& out);   // (HeldPlaces.cpp)
    ParkedSubscript* parkedFor(const Expr* e);
    Value* heldCallPlace(const Expr* e);
    Value* callPlace(Expr* e, bool asInvocant);
    void parkSubscript(const Expr* e, Value v, Parked how = Parked::Once) {
        ExecContext& t = tctx();
        pendingSubscripts().push_back({e, t.cur.get(), std::move(v), how, t.callFrames.size(), {}});
        pendingSubscriptsAny_.fetch_add(1, std::memory_order_relaxed);
    }
    struct ParkedSubscriptsScope {
        Interpreter& I; size_t at = pendingSubscripts().size();
        ~ParkedSubscriptsScope() {
            auto& p = pendingSubscripts();
            if (p.size() <= at) return;
            I.pendingSubscriptsAny_.fetch_sub((long)(p.size() - at), std::memory_order_relaxed);
            p.erase(p.begin() + (long)at, p.end());
        }
    };
    // The places one operation finds more than once, held while it runs.
    void holdValue(Expr* e, bool later, char grows = 0);
    bool heldRwMethod(Expr* e, char grows, Value& out);
    static bool answersPlace(ClassInfo& cls, const std::string& method);
    void holdPlace(Expr* e, bool ownKey, bool later);
    void holdArgs(const std::vector<ExprPtr>& args);
    Value reusable(Value v);
    int methodPlaces(const MethodCall* mc);
    // `C[k] op= v` in the full path: an element not there yet is made after the
    // right side has run, and taken back when the operation then refuses
    // (HeldPlaces.cpp).
    struct LateElem {
        enum Is : char { Unknown, There, Missing };
        Interpreter& I;
        bool missing = false;
        explicit LateElem(Interpreter& in) : I(in) {}
        LateElem(const LateElem&) = delete;
        ~LateElem() { if (RAKUPP_UNLIKELY(note != nullptr)) finish(); }
        void rhsFirst(Assign* a);         // before lvalue(): runs the right side when the element waits for it
        bool holdMissing(Expr* target);   // …of a short-circuit operator, whose right side may not run at all
        void about(Expr* target);         // the next lvalue() may make it: note what to take back
        void made(Value* lv) { if (RAKUPP_UNLIKELY(note != nullptr)) madeHere(lv); }   // it has, or found the one the right side put there
    private:
        struct Note;   // (only an element that waits needs one)
        Note* note = nullptr;
        const Expr* stores = nullptr;   // the target, when the operator is `=`
        struct Way;
        Is find(Expr* e, Way& w);
        Note& noted();
        void hold(Way& w);
        void about(Is is, Way& w);
        void madeHere(Value* lv);
        void finish();
    };
    struct HeldPlace {
        Interpreter& I; size_t at = ~(size_t)0;
        explicit HeldPlace(Interpreter& in) : I(in) {}
        HeldPlace(const HeldPlace&) = delete;
        ~HeldPlace() { if (RAKUPP_UNLIKELY(at != ~(size_t)0)) { ParkedSubscriptsScope done{I, at}; } }
        void open() { if (at == ~(size_t)0) at = pendingSubscripts().size(); }
        void place(Expr* e, bool ownKey, bool calls = false);
        void args(const Call* c);
        void method(const MethodCall* mc);
    };
    void loadModule(const std::string& name, const std::vector<std::string>& importArgs = {}, bool doImport = true, bool quiet = false, const std::string& verReq = "", bool requireForm = false, bool mergeGlobals = true);
    void loadModuleImpl(const std::string& name, const std::vector<std::string>& importArgs, bool doImport, bool quiet, const std::string& verReq, bool requireForm);
    // ---- per-unit package stashes: what each compilation unit declared at
    // package scope, and what it sees of the packages its `use`/`need`s
    // brought in (Rakudo's GLOBALish merge). Name RESOLUTION stays global;
    // this answers the questions that list: `Pkg::.keys`, mainline `MY::`,
    // `$cu.handle.globalish-package`. The program's own unit is "".
    struct StashNode { std::string fq; bool stub = true; std::map<std::string, StashNode*> kids; };
    struct UnitStash { std::map<std::string, StashNode*> globalish, lexical; };
    std::deque<StashNode> stashNodes_;
    std::unordered_map<std::string, UnitStash> unitStash_;
    std::unordered_set<std::string> stashTracked_;            // every package-scoped type name some unit declared
    std::unordered_map<const Env*, std::string> unitOfEnv_;   // a module's file scope → its unit
    std::optional<std::string> stashUnitOverride_;            // a hoisted type built under another unit's lookup
    std::unordered_map<const ClassDecl*, std::string> pendingTypeUnit_;
    // …and when it was noted: one scope's declarations are noted in one pass,
    // in textual order, so this orders a stub, its completion and what lies
    // between them even on one line
    std::unordered_map<const ClassDecl*, uint64_t> pendingTypeSeq_;
    std::map<uint64_t, ClassDecl*> pendingTypeBySeq_;   // the non-stub ones, by that order
    uint64_t pendingTypeSeqNext_ = 0;
    int lexicalPkgDepth_ = 0;   // inside a `my package`'s body: its members are not package-scoped
    std::unordered_map<const void*, std::string> globalishUnits_;   // a globalish-package Stash → its unit
    std::string stashUnitHere();
    void stashDeclare(const std::string& fq, bool stubPkg);
    std::unordered_set<std::string> impliedPkgs_;   // `A` of `class A::B`: a stub until A is declared
    void declareImpliedPackages(const std::string& fq);
    void stashImport(const std::string& importer, const std::string& mod);
    StashNode* stashResolve(const std::string& unit, const std::string& pkg);
    static void stashMergeNodes(StashNode* t, StashNode* s, std::set<StashNode*>& seen);
    // `.AST("DE")` — the localized parse (RAKUAST-PLAN P1-L10N). Loads
    // `L10N::<lang>` and turns the role it ships into a rewrite over the token
    // stream. Defined beside the `.AST` arm in MethodCallPart3.cpp.
    TokenXform l10nTokenXform(const std::string& lang);
    // `.DEPARSE("DE")` — the localized rendering. Reads `.DEPARSE`'s arguments
    // as Rakudo does (a language loads `RakuAST::Deparse::L10N::<lang>`, a role
    // is used as it is) and answers the role's `xsyn`, or null for English.
    // Defined beside l10nTokenXform.
    DeparseXsyn l10nDeparseXsyn(const ValueList& args);
    // `use L10N::XX;` — the program itself is written in that language. Scans a
    // freshly lexed token stream for the pragma and rewrites everything after
    // it, which is the same table `.AST("XX")` uses. Call it between the Lexer
    // and the Parser; it never throws.
    void applyL10NSlang(const std::string& src, std::vector<Token>& toks);
    // the L10N modules whose slang the rewrite above has already applied, so
    // their `sub EXPORT` failing to find `$*LANG` is expected, not news
    std::set<std::string> l10nApplied_;
    // A REPL session is one token vector per LINE but one language throughout,
    // so `use L10N::RU` typed at the prompt has to go on applying to the lines
    // after it. These two carry it; off everywhere else, where a program is a
    // single vector and "rewrite to the end of it" is already the whole story.
    bool l10nSticky_ = false;
    std::vector<std::string> l10nSessionLangs_;   // activated, in order
    // SLANG-PLAN: this Interpreter is the scratch HOST a slang module runs in —
    // `Raku.legacy` answers False there, so a slang's actions take their RakuAST
    // branch (the legacy one wants $*W and QAST, which nothing here has).
    bool slangHost_ = false;
    // modules whose source registers a slang; their EXPORT runs for real only in
    // the host, so its failing to find `$*LANG` in THIS interpreter is expected
    std::set<std::string> slangModules_;
    std::vector<std::string> libPaths_ = defaultCwdLibPaths(); // + env-derived paths, filled in the ctor
    std::set<std::string> loadedModules_;
    // A module the next load takes from the copy this binary bundles, ahead of
    // -I and the stores: the json codecs' fallback (jsonRakuFallback), whose
    // installed copy may be older than the codecs it stands behind.
    std::string bundledFirst_;
    // …and the ones whose body is running right now: a `use` of one of THESE is
    // a cycle (A uses B, B uses A), which Rakudo refuses as circular loading
    std::set<std::string> modulesLoading_;
    // The loader is one critical section. Under parallel mode two threads can
    // reach the same `use` at once — a `use` inside a routine runs when the
    // routine does, and `start { t() }` x 8 runs it eight times together — and
    // the second one found the module in modulesLoading_ and reported a cycle
    // that was only a race. Recursive, because a module's own `use`s reenter
    // on the loading thread; that thread's modulesLoading_ is then the only one
    // there is, so the cycle check means a cycle again. See lockLoader.
    std::recursive_mutex loadMut_;
    std::unique_lock<std::recursive_mutex> lockLoader();
    void preloadRoutineUses(Stmt* top);   // load the `use`s in its routine bodies now
    int runtimeLoadDepth_ = 0;
    // A CompUnit::Repository::Installation over `prefix` (see Builtins' CUR arms)
    Value makeCuri(const std::string& name, const std::string& prefix, const Value& nextRepo = Value::any());
    void useLibPath(const std::string& path);   // `use lib` / rtUse: prepend, and an inst# spec heads $*REPO   // inside a `$repo.need(…)`: the load is a RUN-time one (see loadParsed)
    // each loaded module's `sub EXPORT(*@_)`, kept so a REPEAT `use` can run the
    // import protocol again in the new scope (JSON::Fast's per-scope defaults)
    std::map<std::string, Value> moduleExportSubs_;
    ValueList useExprArgs_;  // `use Mod EXPR, …` — the evaluated non-string arguments, handed to EXPORT after the string ones
    // each loaded module's SELECTIVE `is export(:tag)` subs (key, value, tags),
    // kept so a REPEAT `use Mod :tag` can import the ones its tag now selects —
    // they are withheld on a plain `use`, so the module body's one run does not
    // publish them (Prompt: plain `use Prompt` then `use Prompt :prompt`).
    // stashOnly: an entry the module put into its EXPORT::TAG package by hand
    // (`EXPORT::DEFAULT::<&f> = &f`), which only that tag imports — `:ALL`
    // reads the EXPORT::ALL package and nothing else, as in Rakudo
    struct SelectiveExport { std::string key; Value value; std::vector<std::string> tags; bool stashOnly = false; };
    // `Foo::<x>` names the package `Foo` resolves to where it is written
    // (`my package EXPORT::DEFAULT` in `unit module M` is M::EXPORT::DEFAULT)
    std::string pkgSymbolName(const std::string& name) const;
    std::map<std::string, std::vector<SelectiveExport>> moduleSelectiveExports_;
    // every export tag a loaded module has (scanExportTags), for X::Import::NoSuchTag
    // on a later `use Mod :tag`; absent when the module builds its own EXPORT
    std::map<std::string, std::set<std::string>> moduleExportTags_;
    void checkImportTags(const std::string& name, const std::vector<std::string>& importArgs);
    // sets $/ $0..; rxVal (an anonymous `regex {…}` value) engages wired mode:
    // code blocks/assertions run for real, in the regex's closed-over scope
    // What a `for` walks: an object with its own `.iterator` decides for itself.
    Value iterationSourceOf(Value v);
    // …and a value in no container whose `.list` is what it iterates (a
    // Channel, a Supply, a Match, a class's own `list`); forListOf gives it
    bool forListsValue(const Value& v, bool bare);
    Value forListOf(const Value& v);
    std::thread::id mainThreadId() const { return mainThread_; } // `exit` ends the process from any thread
    // The END phasers of the run() in progress, for an `exit` (or an unhandled
    // cued die) on a worker thread to run before it ends the process, as
    // Rakudo's do; `started` keeps them to one run, whichever thread gets there.
    struct EndsHook { std::function<void(bool fromWorker)> run; std::atomic<bool> started{false}; };
    std::atomic<EndsHook*> endsHook_{nullptr};
    static inline thread_local bool runningWorkerEnds_ = false;   // (an END's own `exit` then throws, as on the main thread)
    void endsOnWorkerExit() {
        if (EndsHook* h = endsHook_.load(std::memory_order_acquire); h && !h->started.exchange(true)) {
            runningWorkerEnds_ = true; h->run(true); runningWorkerEnds_ = false;
        }
    }
    // Resolve `$var` atoms inside a regex SOURCE (regex splice / literal text).
    std::string interpRegexPattern(const std::string& in);
    std::string interpP5Pattern(const std::string& in); // :P5 — $vars splice as raw regex source
    // Bake regex-valued variables into an `rx//` source at construction time.
    std::string spliceRegexVars(const std::string& pat);
    Value substMutate(Value* lv, ValueList sargs);   // `$s.subst-mutate(…)` on its slot (both engines)
    // `topic ~~ any(…)`: each eigenstate matched, collapsed (evalBinary's; rtSmartmatch's)
    Value junctionMatcher(const std::string& op, const Value& lTopic, const Value& r);
    // `l ~~ /pat/` / `l !~~ /pat/` on a value (evalBinary's arm; --exe calls it too)
    Value regexLitMatch(const std::string& op, const Value& l, const std::string& pat, bool isM);
    Value regexMatch(const std::string& subject, std::string_view pattern,
                     const Value* rxVal = nullptr,
                     const std::string& declKind = std::string());
    // The same for a subject still in its Value, whose text the Match then
    // shares; and the bare answer, for a caller that keeps no Match and
    // publishes no `$/`. All of them run a prepared regex where there can be
    // one (RegexPlan.cpp).
    // a cursor over `target` that has matched nothing, at character `pos`; and
    // a regex called on a cursor, or on a match, which it searches on from
    Value freshCursor(std::shared_ptr<void> target, long long pos, bool search);
    Value callCursor(const Value& rx, const Value& cursor);
    Value regexMatchOn(const Value& topic, std::string_view pattern, const Value* rxVal = nullptr, bool all = false);
    bool regexMatchPrepared(const Value& topic, std::string_view pattern, const Value* rxVal, bool all, Value& out);
    bool regexAccepts(const Value& topic, std::string_view pattern, const Value* rxVal = nullptr);
    const RxPlan* rxPlanFor(std::string_view pattern, const Value* rxVal, const std::string& declKind);
    Value runRxPlan(const RxPlan& p, const std::string& subject, const CowStr* held, bool all = false,
                    const Value* rxVal = nullptr, const std::string& declKind = std::string());
    Value runRxCodePlan(const RxPlan& p, const std::string& subject, const CowStr* held, bool all,
                        const Value* rxVal, const std::string& declKind);
    // The Match of one finished search, captures and all.
    static Value matchFromSearch(const RxMatch& m, const std::string& subject,
                                 const std::shared_ptr<std::string>& origStr);
    // The `<NAME>` subrule resolver over the lexical `my regex/token/rule`
    // table, shared by `~~` and by the occurrence scanner behind
    // subst/comb/split/match. `lexNames` and `useHooks` belong to the caller
    // and must outlive the resolver, which holds them by reference.
    // The compiled pattern of each lexical `my token`/`my regex`, for the regex
    // engine to read a called token's width by (LexRegexLookup, src/Regex.h).
    LexRegexLookup lexRegexLookup();
    void lexSubResolver(SubResolver& resolver, std::set<std::string>& lexNames,
                        const GrammarHooks*& useHooks);
    // One capture's Match with its own capture tree under it (`$<a><b>`),
    // shared by every Match builder. `memo`, when given, keeps each subtree it
    // builds by its frozen child map (held, so the address cannot be reused)
    // and hands the same Match back next time: a grammar's code blocks see the
    // same completed captures again and again.
    struct MatchMemoEntry { std::shared_ptr<const void> hold; long from, to; Value v; std::shared_ptr<const void> made; };
    using MatchMemo = std::unordered_map<const void*, MatchMemoEntry>;
    // `fired`, when given, answers a rule's node with the Match a grammar
    // already built for it (and fired its action on) mid-parse, `.made` and all.
    using FiredMatch = std::function<const Value*(const ParseNode&)>;
    static Value matchFromNode(const ParseNode& c, const std::string& subject,
                               const std::shared_ptr<std::string>& orig = nullptr,
                               MatchMemo* memo = nullptr, const FiredMatch* fired = nullptr);
    // …and the way back: a Match VALUE (with its capture tree) as a parse node,
    // spans shifted by `offset`. A qualified `<G::rule>` call and a grammar
    // method's returned Match both hand their result to the engine this way.
    static void matchValueToNode(const Value& mv, long offset, ParseNode& node);
    std::string rxInterpArrays(const std::string& pat); // `/@arr/` -> longest-first literal alternation
    // a Regex VALUE's source with its `@array` atoms resolved in the scope it
    // closed over — what splicing it into another pattern must paste
    std::string closedRegexSource(const Value& v);
    // `:enc` on file I/O: rakupp holds every Str as UTF-8, so text in another
    // encoding is converted at the edge. Both route through `.decode`/`.encode`,
    // which already own the encoding table.
    static std::string encAdverb(const ValueList& args); // the `:enc` value, "" when absent
    std::string decodeTextEnc(const std::string& bytes, const std::string& enc); // file bytes -> Str
    std::string encodeTextEnc(const std::string& text, const std::string& enc);  // Str -> file bytes
    // .subst / s/// with occurrence-selection adverbs (:g/:x/:nth/:p/:c) and the
    // sameX adverbs (:samecase/:samespace/:samemark). Sets nsub = # replacements.
    std::string substSelect(const std::string& subj, const std::string& pat,
                            Value* replArg, ValueList& args, long& nsub, bool literal = false,
                            const std::string* tmplRepl = nullptr, Value* matchResult = nullptr,
                            // the Str `subj` is the text of, when the caller has it: its
                            // cached position tables answer :pos/:c, and its body is the
                            // Matches' subject with no copy made
                            const CowStr* subjCow = nullptr);
    // `target ~~ s/pat/repl/` (or tr///, or non-mutating S///) as one call — the
    // native-codegen entry point. Mutates *target unless nonMut; returns what the
    // interpreted form returns (Match/List for s///, count for tr///, Str for S///).
    Value substApply(Value* target, const std::string& pattern, const std::string& repl, bool nonMut);
    Value grammarParseConfused(const std::string& input);   // 6.e's failed .parse: a Failure of X::Syntax::Confused
    Value grammarParse(ClassInfo* g, const std::string& input, bool subparse, const std::string& startRule, Value actions,
                       const ValueList* ruleArgs = nullptr, long startPos = 0,
                       long* consumedEnd = nullptr); // consumedEnd: where matching stopped (differs from .to under `<( )>`)

    StrMap<std::shared_ptr<ClassInfo>> classes_;   // looked up by a Value's text, a view (StrMap.h)
    // Metamodel::Primitives: types whose metaobject is a USER object
    // (`Metamodel::Primitives.create_type($how)`), keyed by the type's
    // internal name. CustomHow.cpp; haveCustomHows_ gates every hook.
    struct CustomHowType;
    std::unordered_map<std::string, std::shared_ptr<CustomHowType>> customHows_;
    std::mutex customHowMu_;
    std::atomic<bool> haveCustomHows_{false};
    std::shared_ptr<CustomHowType> customHowOf(const Value& v);
    bool customHowMethod(const Value& inv, const std::string& m, ValueList& args, Value& out);
    int customHowMatch(const Value& l, const Value& r);
    // …and a class whose `find_method` is the program's own (also gated by haveCustomHows_)
    const ClassInfo* composing_ = nullptr;   // the class whose roles' bodies run: it has none of their attributes yet
    struct PlainFindMethod {   // while it lives, `.^find_method` is the engine's
        std::set<std::string>& s; bool mine;
        explicit PlainFindMethod(ExecContext& t) : s(t.metaForwarding), mine(s.insert("find_method").second) {}
        ~PlainFindMethod() { if (mine) s.erase("find_method"); }
        PlainFindMethod(const PlainFindMethod&) = delete;
    };
    Value askFindMethod(ClassInfo* ci, Value* meta, const std::string& name, Value& own);
    bool foundByHow(const Value& inv, const std::string& m, ValueList& args, const std::vector<ExprPtr>* rwArgs, Value& out);
    bool customIsType(const Value& obj, const Value& type);
    // Package-relative SHORT names: registering a qualified class `URI::Path`
    // aliases its tail `Path` -> `URI::Path` (first wins; a real class of the
    // short name always beats the alias). Approximates Rakudo's package-stash
    // lookup (inside `unit class URI`, bare `Path` finds `URI::Path`) in our
    // flat class-table model. Consulted ONLY on a classes_ miss.
    // `.WHO` stashes, one shared map per package NAME. The stash must be the SAME
    // map on every call or writing into it mutates a temporary — which is exactly
    // how `EXPORTHOW.WHO.<grammar> = SomeHOW` used to die "Target is not
    // assignable" (WHO built a fresh empty Hash each time). Reads re-sync the
    // package's qualified globals in, so `our`-scoped symbols show up too.
    std::map<std::string, PRef<ValueMap>> pkgStashes_;
    std::shared_ptr<ClassInfo> howClsInfo_; // shared class of persistent .HOW metaobjects (see m == "HOW")
    std::shared_ptr<ClassInfo> howSubsetClsInfo_; // …and of a subset's (Metamodel::SubsetHOW)
    std::shared_ptr<ClassInfo> howGrammarClsInfo_;   // …a grammar's: Metamodel::GrammarHOW, a ClassHOW
    StrMap<std::string> classAliases_;
    // …the ones the PROGRAM's own declarations made (not a module's): those
    // answer only inside their package (see the NameTerm arm)
    std::unordered_set<std::string> programAliases_;
    // the classes a `require "File.rakumod"` brought in, and the scope that ran
    // it: outside that scope the names are not there (requireHidden)
    std::unordered_map<std::string, std::weak_ptr<Env>> requireScoped_;
    // …and the names a store's `.need` loaded: hidden from the PROGRAM's own
    // code until merge-symbols (or a `use`) makes them its — module code, any
    // unit's, still sees them (a needed module's methods use its dependencies)
    std::unordered_set<std::string> needHidden_;
    // …and, for `use`, the classes each module's first load brought in (a later
    // `use` of it anywhere makes them everyone's), and the top-level scopes of
    // the modules being loaded (a `use` there is the module's, not a block's)
    std::unordered_map<std::string, std::vector<std::string>> moduleClasses_;
    std::vector<Env*> moduleTopEnvs_;
    // every module's top-level env, kept for the program's life: code a module
    // declared sees the packages it loaded, whoever loaded the module itself
    std::vector<std::shared_ptr<Env>> loadedModuleEnvs_;
    std::shared_ptr<Env> moduleRoot_;   // between global_ and every module's scope (hideProgramOperator)
    std::unordered_set<const Env*> loadedModuleEnvSet_;
    bool requireHidden(const std::string& n) {
        if (!needHidden_.empty() && needHidden_.count(n)) {
            bool inUnit = false;
            for (Env* e = tctx().cur.get(); e; e = e->parent.get()) if (e->unitFrame) { inUnit = true; break; }
            if (!inUnit) return true;
        }
        if (requireScoped_.empty()) return false;
        auto it = requireScoped_.find(n);
        if (it == requireScoped_.end()) return false;
        auto sp = it->second.lock();
        // …and code a MODULE declared sees every package: JSON::Tiny loaded in
        // a test's block still reaches JSON::Tiny::Actions from its from-json —
        // after that block has ENDED too, when `sp` is gone: Data::Native keeps
        // Compress::Zlib::Stream from a `{ use Compress::Zlib; }` block, and its
        // deflate names Compress::Zlib::Raw::z_stream long after
        for (Env* e = tctx().cur.get(); e; e = e->parent.get())
            if ((sp && e == sp.get()) || loadedModuleEnvSet_.count(e)) return false;
        // What stays lexical is the top-level NAME; the package's contents merge
        // into GLOBAL. `A::B` from a nested load is reached through an `A` this
        // scope sees some other way — `use G; { use G::Path }; G::Path` — and
        // Graph::Classes loads its subclasses inside its `sub EXPORT`.
        size_t c = n.find("::");
        if (c != std::string::npos && c > 0) {
            const std::string top = n.substr(0, c);
            if ((classes_.count(top) || pkgMeta_.count(top)) && !requireHidden(top)) return false;
        }
        return true;
    }
    // Does a TYPE THIS PROGRAM DECLARED carry the name `n`, in scope here?
    // Then a bare `n(…)` is that type's COERCION and not a routine of the same
    // name — `&n(…)` is how the routine is reached. Raku resolves the bare
    // spelling to the type whether the type is a class, a module or an enum,
    // and roast declares each alongside a same-named sub to say so
    // (S02-names-vars/names.t: `Day(0)` is the enum coercer, `foo()` a
    // coercion type, and `&Day()` / `&foo()` are the subs).
    //
    // That was scoped to types the program declares, and `sub Int` won for
    // `Int(…)`. Rakudo ranks a SETTING type the same way (`sub Bag($x) {…};
    // Bag(42)` is the coercion, for every type tried), so a user routine named
    // like one stands aside too: settingTypeOutranksRoutine, below.
    //
    // Cost: this sits on the routine-call path, so the registry probe comes
    // first and the scope walk only runs for a name a registry knows. The
    // registries are program-wide and only ever grow, so their combined size
    // is a generation: while it holds, the probe's answer for this call site
    // holds, and the call site keeps it (fib's 1.6M calls asked three hash
    // maps each before it did). The walk is what makes the answer lexical: a
    // `my class` declared in a scope we are not in must not outrank anything
    // here.
    bool declaredTypeOutranksRoutine(const Call* c) {
        const std::string& n = c->name;
        const uint64_t gen = classes_.size() + pkgKind_.size() + enumPairs_.size();
        const uint64_t seen = c->typeRegProbe.load(std::memory_order_relaxed);
        bool known;
        if ((seen >> 1) == gen) known = seen & 1;
        else {
            known = classes_.count(n) || pkgKind_.count(n) || enumPairs_.count(n);
            c->typeRegProbe.store((gen << 1) | (known ? 1 : 0), std::memory_order_relaxed);
        }
        if (!known) return false;
        Value* v = tctx().cur->find(n);
        return v && (v->t == VT::Type || (v->t == VT::Array && !v->enumType().empty()));
    }
    bool settingTypeOutranksRoutine(const Call* c, const Value& f) {   // (a user routine only: the engine's own `&Set` is the coercer)
        const std::string& n = c->name;
        return !n.empty() && (unsigned char)n[0] - 'A' < 26u && f.t == VT::Code && f.code() && !f.code()->ci().builtin && settingTypeName(n);
    }
    // the name an EXPORT map's key goes by here: a term `&term:<today>` is called by `&today`
    static std::string importedName(const std::string& k) { return k.size() > 8 && k.compare(0, 7, "&term:<") == 0 && k.back() == '>' ? "&" + k.substr(7, k.size() - 8) : k; }
    const std::string& resolveClassAlias(const std::string& n) { const std::string* a = classAliasOf(n); return a ? *a : n; }
    std::string_view resolveClassAlias(std::string_view n) { const std::string* a = classAliasOf(n); return a ? std::string_view(*a) : n; }
    // what resolveClassAlias answers when that is not `n` itself, else null
    const std::string* classAliasOf(std::string_view n) {
        // NativeCall's legacy untyped-pointer name, still written by real
        // dists (OpenSSL's suite) — one static alias, so every Pointer
        // special-case downstream just works
        if (n == "OpaquePointer") { static const std::string P = "Pointer"; return &P; }
        if (touched(Touch::CoreName)) if (const std::string* own = ownNamesake(n)) return own;   // (a user class that took the core name, in scope)
        if (classes_.count(n)) return nullptr;
        // …and a SUBSET of that exact name beats the package-relative alias, for
        // the same reason a class of that name does: Rakudo looks lexically
        // first and only then in the enclosing package's stash. Inside `unit
        // class PDF::IO::IndObj`, the imported subset `IndObj` (a Pair whose key
        // is 'ind-obj') is what `method ast returns IndObj` names — resolving it
        // to the surrounding class instead made every `.ast` die on its own
        // return value.
        if (subsets_.count(n)) return nullptr;
        // NativeCall's types under their QUALIFIED spelling. A module that does
        // not import them still names them in full — `NativeCall::Types::void`
        // is how a signature says "void *" without `use NativeCall` in scope —
        // and every one of them was an undeclared name. They resolve to the same
        // short type object the imported spelling gives, so a Pointer built
        // either way is the same Pointer.
        if (n.rfind("NativeCall::", 0) == 0) {
            static const std::map<std::string, std::string, std::less<>> ncq = [] {
                std::map<std::string, std::string, std::less<>> m;
                for (const char* t : {"void", "bool", "long", "longlong", "ulong",
                                      "ulonglong", "size_t", "ssize_t",
                                      "Pointer", "CArray", "OpaquePointer"})
                    for (const char* pre : {"NativeCall::", "NativeCall::Types::"})
                        m[pre + std::string(t)] =
                            std::string(t) == "OpaquePointer" ? "Pointer" : t;
                return m;
            }();
            auto q = ncq.find(n);
            if (q != ncq.end()) return &q->second;
        }
        // A name that is itself a module or package is that, not a class whose
        // name ends with it: `Cro::RPC::JSON` is the module, not the
        // X::Cro::RPC::JSON role its dist declares (whose tails are aliases)
        if (pkgKind_.count(n)) return nullptr;
        auto it = classAliases_.find(n);
        if (it != classAliases_.end()) return &it->second;
        // A nested type named by a PARTIAL path from inside its own package:
        // `Globber::Match` inside `unit class IO::Glob` is IO::Glob::Globber::Match.
        // Rakudo resolves it lexically; here the registry is flat, so accept the
        // unique registered name that ends with `::n`. Only qualified names take
        // this road — a bare `Match` must not silently find a nested one.
        // Nor does a name the setting's Metamodel package holds, which has no
        // class entry here: Cro::RPC::JSON::Utils tests `when Metamodel::ClassHOW`
        // beside the dist's own Cro::RPC::JSON::Metamodel::ClassHOW, and means
        // the setting's, as Rakudo resolves it.
        if (n.find("::") != std::string::npos && !isSettingMetamodelName(n)) {
            const std::string suffix = strCat("::", n);
            const std::string_view* hit = nullptr;
            for (auto& kv : classes_) {
                if (kv.first.size() <= suffix.size()) continue;
                if (kv.first.compare(kv.first.size() - suffix.size(), suffix.size(), suffix) != 0) continue;
                if (hit) return nullptr;   // ambiguous — leave it alone
                hit = &kv.first;
            }
            if (hit) return &classAliases_.emplace(n, *hit).first->second;
        }
        return nullptr;
    }
    // A bare RETURN type names the enclosing package's own class before any
    // imported one. `unit class CSV::Table` declares `class Line` and uses
    // Text::Utils, which exports a Line of its own; `sub process-header(…
    // --> Line)` means CSV::Table::Line, and the flat alias table — first-wins
    // and global — gave it the import instead, so every call died on its own
    // return value. Term position already resolved it correctly, which is how
    // one file disagreed with itself. Resolved at DECLARATION time, while the
    // package prefix is still known.
    std::string qualifyDeclType(const std::string& t, const std::string& inPkg = "") {
        if (t.empty()) return t;
        if (t.find("::") != std::string::npos) return t;
        // (a package's own subset, though another package has one of that name)
        if (!inPkg.empty() && !subsets_.empty() && subsets_.count(t) && subsets_.count(inPkg + "::" + t)) return inPkg + "::" + t;
        if (classes_.count(t) || subsets_.count(t)) return t;  // an exact name still wins
        // the DECLARING type first (a method of `unit class RetUse` sees
        // RetUse::Line), then the enclosing package prefix
        if (!inPkg.empty() && classes_.count(inPkg + "::" + t)) return inPkg + "::" + t;
        if (tctx().pkgPrefix.empty()) return t;
        std::string q = tctx().pkgPrefix + t;
        return classes_.count(q) ? q : t;
    }
    // Is `t`, written as the type of a declaration, a name this unit knows?
    //
    // Rakudo refuses a declaration whose type it has never heard of — `my Foo
    // $x` is a compile-time "Type 'Foo' is not declared" — and rakupp accepted
    // every one of them, so a typo'd type silently declared an untyped
    // variable. S02-types/int-uint.t leans on the refusal: it discovers which
    // native types exist by `try EVAL "my $_ $var = 1"` for each candidate name,
    // and with nothing refused it kept int1/int2/int4 and then died looking one
    // up.
    //
    // The rule that governs this, as for DeclCheck's variable pass: a refusal
    // must be a CERTAINTY. Anything that could name a type this function cannot
    // see is answered "known" — a qualified name, a parameterization, a
    // coercion, a `::T` capture, an empty type, and any name while the unit has
    // imported something whose exports are not modelled here.
    bool declTypeIsKnown(const std::string& t) {   // not const: unitCurrent() locks
        if (t.empty()) return true;
        // `M::F` where M is a module or package this program declared and
        // nothing of that name exists — a `my subset F` inside it stays lexical
        // there (Rakudo: "Type 'M::F' is not declared"). Only a plain qualified
        // name, and only in a unit that imports nothing that could supply it.
        {
            size_t dc = t.rfind("::");
            if (dc != std::string::npos && dc > 0 && dc + 2 < t.size() &&
                t.find_first_of("[(<:?") == dc &&
                !classes_.count(t) && !subsets_.count(t) && !isKnownTypeName(t) &&
                !(global_ && global_->find(t))) {
                const Program* unit = unitCurrent();
                if (unit && !unit->typeNamesOpaque && !unit->importsModules && !unit->declaredTypeNames.count(t)) {
                    const std::string pre = t.substr(0, dc);
                    bool pkgHere = pkgKind_.count(pre) != 0;
                    // …or a namespace the unit's own declarations open: `role
                    // A::B` makes `A` a package, and `A::C` names nothing in it
                    // (S14-roles/basic.t)
                    if (!pkgHere)
                        for (auto& n : unit->declaredTypeNames)
                            if (n.size() > pre.size() + 2 && n.compare(0, pre.size(), pre) == 0 &&
                                n.compare(pre.size(), 2, "::") == 0) { pkgHere = true; break; }
                    if (pkgHere) return false;
                }
            }
        }
        // `::T` is a type CAPTURE, not a reference; `Foo::Bar`, `Array[Int]`,
        // `Int()` and anything non-alphanumeric are shapes this check does not
        // model, so they pass.
        for (char c : t)
            if (!(isalnum((unsigned char)c) || c == '_')) return true;
        if (isKnownTypeName(t) || isNativeTypeName(t)) return true;
        if (classes_.count(t) || subsets_.count(t)) return true;
        if (tctx().pkgPrefix.empty() ? false : classes_.count(tctx().pkgPrefix + t)) return true;
        // …and a name the UNIT declares anywhere, gathered from its AST before
        // it runs. The registry alone is not enough: a top-level `my Bar $b` is
        // hoisted, so it is created before `class Bar {}` has executed. Rakudo
        // is position-SENSITIVE here and would refuse a forward reference; being
        // lenient is the safe direction for a refusal that must be a certainty.
        // …and a name the UNIT declares anywhere, which the parser already
        // collects for the bare-name term rule. The registry alone is not
        // enough: a top-level `my Bar $b` is hoisted, so its container exists
        // before `class Bar {}` has executed. A unit whose declarations the
        // parser could not enumerate — a cached Program, a computed
        // `class ::(EXPR)` name — is opaque, and then nothing is refused.
        if (const Program* unit = unitCurrent()) {
            if (unit->typeNamesOpaque || unit->importsModules ||
                unit->declaredTypeNames.count(t)) return true;
        } else return true;
        // a name the current package or any enclosing one declares
        if (global_ && global_->find(t)) return true;
        if (tctx().cur && tctx().cur->find(t)) return true;
        return false;
    }

    // `augment class Int {…}` on a built-in type: extra methods keyed by type name.
    // methodCall consults this for native values whose type has been augmented.
    std::unordered_map<std::string, std::unordered_map<std::string, Value>> builtinExt_;
    // (the one way to add to it: arms Touch::Ext, which every shortcut on a built-in value asks)
    std::unordered_map<std::string, Value>& extMethodsFor(const std::string& type) { touch(Touch::Ext); return builtinExt_[type]; }
    // A user class, subset, alias or package has taken a core type's name: the type object is not the core one
    template <class S> bool coreNameTaken(const S& n) const { return classes_.count(n) || subsets_.count(n) || classAliases_.count(n) || pkgKind_.count(n); }
    long anonTypeCounter_ = 0; // names anonymous `role {…}` / `class {…}` literals

    // GIL-removal step 2: symbol-table freeze. The shared symbol tables (classes_,
    // global_ vars, namedRegex_, loadedModules_, ClassInfo::methods) are mutated
    // freely while the program is single-threaded, but once concurrency engages
    // (engageGil) they must be treated as immutable so worker threads can READ them
    // without a lock. `symbolsFrozen_` flips true at that point; noteSymbolMutation()
    // is the tripwire wired into every structural writer — under RAKUPP_FREEZE_TRACE
    // it reports any post-freeze mutation (and which thread did it), the empirical
    // signal for whether lock-free reads are safe. Behaviour is otherwise unchanged.
    // `$*RAKU.version` is the MAIN unit's language revision, for the whole
    // process — langRev_ moves per compilation unit and gates features, but the
    // language object does not follow it (see rakuIntrospection).
    int mainLangRev_ = 1;
    bool mainLangRevSet_ = false;
    int beginDepth_ = 0;
    std::unordered_map<std::string, std::string> unitPkgByFile_;   // source file → its `unit module`/`unit package` name   // >0 while a BEGIN phaser runs: `BEGIN $*RAKU.version` is the compiling unit's
    std::atomic<bool> symbolsFrozen_{false};
    std::thread::id mainThread_;
    void noteSymbolMutation(const char* what);
    // the multi-dispatch cache (InterpreterCore.cpp): the winner for this
    // argument shape, or null; and the store after a full dispatch
    // `pattern`: set for a where-aware entry whose table has no winner for the
    // `where` outcomes just evaluated (they are in it, for the full dispatch to
    // assume and then record with dispatchCacheRecord); UINT32_MAX otherwise
    // `builtinOk`: a sub's dispatch, which may be answered dispatchToBuiltin() —
    // no candidate takes this shape, so the built-in fallback answers
    // `hit`: the entry that answered or set `pattern`, for the two calls below
    const Value* dispatchCacheLookup(Callable& c, const Value* self, const ValueList& as,
                                     uint32_t* pattern = nullptr, bool builtinOk = false, const void** hit = nullptr);
    static const Value* dispatchToBuiltin();
    void dispatchCacheRecord(Callable& c, uint32_t pattern, const Value* best, const void* hit);
    // the where outcomes for one candidate of a pattern (null: none to assume)
    bool dispatchWhereBits(const Callable& c, const Value* cand, uint32_t pattern, WhereAssume& out, const void* hit);
    // (`best` null: no candidate took the shape — stored only where no `where` decides)
    void dispatchCacheStore(Callable& c, const Value* self, const ValueList& as, const Value* best);

    // Concurrency. saveCtx moves the live execution registers into `c`; loadCtx
    // moves them back out. The GIL serialises Raku execution across real threads:
    // only its holder may touch interpreter state; a thread drops it while blocked
    // (await) so another can run, handing over the live registers via save/loadCtx.
    void saveCtx(ExecContext& c);
    void loadCtx(ExecContext& c);
    std::mutex gil_;                       // global interpreter lock (held while running Raku)
    bool gilHeld_ = false;                 // is the GIL currently engaged (any thread spawned)?
    // The embed surface's GIL discipline (rk_eval/rk_run/rk_call): a mutex
    // belongs to the thread that locked it, and with cfg.own_stack every entry
    // runs on a fresh short-lived worker — so ownership is scoped to the entry,
    // never to the session. The outermost entry takes the engaged GIL on ITS
    // thread and releases it on the way out, the same handoff discipline
    // saveCtx/loadCtx applies to the execution registers. Between entries the
    // GIL is free, so a pending worker progresses exactly as it would in a
    // CLI yield window. Depth, not a flag: a native extension called mid-eval
    // may re-enter through rk_call, and only the outermost entry owns. The
    // counter is unsynchronised on purpose — the entries chain sequentially
    // (the host joins each hop worker before the next entry starts).
    bool gilMainlineEnter();               // outermost embed entry? (locks if engaged)
    void gilMainlineLeave(bool outermost); // release re-checks gilHeld_: the body may have engaged
    int embedGilDepth_ = 0;
    // True between host entries and false while one is running, which is the
    // one distinction a big-stack hop needs: an entry that arrives at depth 0
    // came from the HOST and may hop, while one arriving deeper is a native
    // extension re-entering mid-evaluation and is already on the right stack.
    bool embedOutermost() const { return embedGilDepth_ == 0; }
    // RkConfig.own_stack, as rk_new was given it. The flag says "run Raku on a
    // thread with a large stack", and runOnEmbedStack is what keeps that
    // promise — for rk_call as much as for rk_eval, since a binding host does
    // most of its work through the former and would otherwise recurse on
    // whatever stack it happened to call from (about 1 MiB on Windows).
    void setEmbedOwnStack(bool b) { embedOwnStack_ = b; }
    bool embedOwnStack() const { return embedOwnStack_; }
    // Run `body` on the big-stack thread when the host asked for one, else
    // inline; either way under the entry-scoped GIL discipline above. `body`
    // MUST NOT THROW: it runs as a bare thread's entry function, where an
    // escaping exception is std::terminate rather than a catchable error.
    // Defined in EmbedApi.cpp, beside the config that turns it on.
    void runOnEmbedStack(const std::function<void()>& body);
    bool embedOwnStack_ = false;

    // True parallelism: worker threads run interpreter compute concurrently instead
    // of serialising on the GIL — safe now that registers/stacks are thread_local
    // (steps 1/3a) and the symbol tables freeze once concurrency engages (step 2).
    // The few genuinely-shared interpreter internals that a parallel worker can
    // still touch (test counters + TAP output, workers_/keptPrograms_ vectors) are
    // guarded by sharedMut_. User data mutated without a Lock is the user's race,
    // as in Rakudo.
    //
    // THIS INITIALISER IS NOT THE DEFAULT. Since v3 the constructor sets
    // parallelMode_ = !gilWanted, so parallel is on unless RAKUPP_GIL=1 (or the
    // synonym RAKUPP_PARALLEL=0) asks for the cooperative GIL. The `= false` below
    // only covers the window before the constructor runs. The book's concurrency
    // chapter was written from the older wording here and inherited the error.
    bool parallelMode_ = false;
    int loadingModuleDepth_ = 0; // >0 while a `use`d module file executes (export surfacing)
    std::string loadingModuleName_; // …and the name it was `use`d by (its EXPORT packages belong to it)
    bool moduleDoImport_ = true; // false while a `need`ed module loads (no symbol import)
    std::mutex sharedMut_;
    // Worker threads must carry a big stack: the tree-walker recurses deeply and the
    // macOS default for non-main pthreads is 512 KB — a recursive Raku sub inside
    // `start {…}` overflows it within ~100 frames (SIGBUS, then a kill-proof wedge at
    // exit). Same trick as rakuppRunBigStack, wrapped std::thread-compatibly.
    class BigStackThread {
#if defined(_WIN32)
        std::uintptr_t h_ = 0; // HANDLE from _beginthreadex (impl in Runtime.cpp; keeps <windows.h> out of this header)
#else
        pthread_t h_{};
#endif
        bool joinable_ = false;
        struct Fn { std::function<void()> f; RaceThread* race = nullptr; };
        // (t_workerExit first: the thread's last thread_local to go — workerFinished)
        static void run_(void* p) {
            t_workerExit.onWorker = true; std::unique_ptr<Fn> g(static_cast<Fn*>(p));
            if (g->race) raceBegin(g->race);
            g->f();
            if (g->race) raceEnd();
        }
        // A body run INLINE (no thread could be made — always, in a WASM build
        // without pthreads) runs on the caller's thread, whose registers it
        // would otherwise replace: a worker body loads an empty context and
        // pushes its spawn scope, and the caller went on with them for the
        // rest of the program. The caller's registers come back afterwards.
        static void runInline_(Fn* fn) {
            std::unique_ptr<Fn> g(fn);
            ExecContext saved(tctx());
            try { g->f(); }
            catch (...) { tctx() = std::move(saved); throw; }
            tctx() = std::move(saved);
        }
    public:
        BigStackThread() = default;
        // `stackBytes` 0 takes the default. `inlineOnFailure` is the fallback for
        // a one-shot body: if the thread cannot be created, run it here instead
        // of losing the work. A body that LOOPS must pass false — running a
        // worker loop on the caller would never return — and check joinable().
        template <typename F> explicit BigStackThread(F f, size_t stackBytes = 0,
                                                      bool inlineOnFailure = true) {
            // A second thread is about to run Raku code: the statement line stops
            // being one shared slot and becomes one per thread (see g_stmtLine).
            stmtLinesGoThreaded();
            auto* fn = new Fn{std::move(f)};
            if (RAKUPP_RACE_ON()) fn->race = raceFork();   // the fork edge: every worker starts here
            const size_t kStack = stackBytes ? stackBytes
                                             : (size_t)256 << 20; // 256 MiB (virtual; committed on use)
#if defined(_WIN32)
            h_ = bigStackCreate(&BigStackThread::run_, fn, kStack);
            if (h_) joinable_ = true;
            else if (inlineOnFailure) runInline_(fn);                       // creation failed: run inline
            else { std::unique_ptr<Fn> g(fn); }                              // …or tell the caller, via joinable()
#else
            pthread_attr_t attr;
            pthread_attr_init(&attr);
            pthread_attr_setstacksize(&attr, kStack);
            auto entry = [](void* p) -> void* { BigStackThread::run_(p); return nullptr; };
            if (pthread_create(&h_, &attr, entry, fn) == 0) joinable_ = true;
            else if (inlineOnFailure) runInline_(fn);                       // creation failed: run inline
            else { std::unique_ptr<Fn> g(fn); }                              // …or tell the caller, via joinable()
            pthread_attr_destroy(&attr);
#endif
        }
        BigStackThread(BigStackThread&& o) noexcept : h_(o.h_), joinable_(o.joinable_) { o.joinable_ = false; }
        BigStackThread& operator=(BigStackThread&& o) noexcept {
            if (this != &o) { if (joinable_) detach(); h_ = o.h_; joinable_ = o.joinable_; o.joinable_ = false; }
            return *this;
        }
        BigStackThread(const BigStackThread&) = delete;
        BigStackThread& operator=(const BigStackThread&) = delete;
        bool joinable() const { return joinable_; }
        void join() {
            if (!joinable_) return;
#if defined(_WIN32)
            bigStackJoin(h_); bigStackClose(h_);
#else
            pthread_join(h_, nullptr);
#endif
            joinable_ = false;
        }
        void detach() {
            if (!joinable_) return;
#if defined(_WIN32)
            bigStackClose(h_);
#else
            pthread_detach(h_);
#endif
            joinable_ = false;
        }
        ~BigStackThread() { if (joinable_) detach(); } // daemon semantics, like drainWorkers' abandon
    };

    // The embed hop's worker — ONE thread for the interpreter's lifetime, not
    // one per entry.
    //
    // A host with own_stack set reaches Raku through rk_call far more often
    // than through rk_eval: a binding's lazy path is one call per match-tree
    // LEAF. Creating and joining a thread for each of those measured 33-34us
    // against 0.8us for the call itself, and the cost is thread creation, not
    // the stack size (1 MB: 28us, 1 GiB: 16us), so nothing about reserving less
    // would have helped. A handshake over this mutex costs a fraction of it.
    //
    // Keeping the thread also keeps its THREAD-LOCALS, which is the other half.
    // A fresh worker per entry started blank, so anything the engine keeps per
    // thread and needs between host entries had to be copied across by hand —
    // the execution registers were, and the G1 grammar highwater had to be
    // added when both binding guides started printing "no diagnosis" for a
    // failed strict parse. With one worker there is nothing to copy and no next
    // one of those to find.
    struct EmbedWorker {
        std::mutex mu;
        std::condition_variable work, done;
        const std::function<void()>* job = nullptr;
        bool pending = false, finished = false, stop = false, started = false;
        BigStackThread th;
        ~EmbedWorker() {
            if (!th.joinable()) return;
            { std::lock_guard<std::mutex> lk(mu); stop = true; }
            work.notify_one();
            th.join();
        }
    };
    EmbedWorker embedWorker_;               // started on the first hop, stopped by ~EmbedWorker
    void embedWorkerLoop();                 // the worker's body; defined in EmbedApi.cpp
    // A worker slot pairs the thread with a completion flag so finished workers can
    // be joined (and their big stacks released) as new ones spawn, instead of
    // accumulating unjoined until drainWorkers.
    struct WorkerSlot {
        BigStackThread th;
        std::shared_ptr<std::atomic<bool>> done;
        bool pooled = false;               // runPooled's: endPool joins it
    };
    std::vector<WorkerSlot> workers_;      // outstanding `start`/async worker threads
    // The ONLY safe way to register a worker thread. In parallel mode spawns
    // happen from worker threads too (a start block tapping a supply spawns
    // the interval ticker), and the old per-site `reapFinishedWorkers(); …
    // push_back(…)` pattern mutated the vector from several threads at once —
    // vector::erase corrupted it and the process SEGFAULTED (syntax.t's
    // CLOSE-phaser stress, crash report: erase inside spawnSupplyInterval on
    // thread 5 of 292). Under the GIL the lock is uncontended.
    void addWorker(BigStackThread&& th, std::shared_ptr<std::atomic<bool>> fin, bool pooled = false) {
        // Collect finished slots under the lock, JOIN THEM OUTSIDE IT. Joining
        // under sharedMut_ deadlocked: the joinee had set its done flag but was
        // still unwinding through code that itself wants sharedMut_ (a worker
        // spawning a nested worker) — the reaper held the lock waiting for the
        // joinee, the joinee waited for the lock.
        std::vector<WorkerSlot> dead;
        {
            std::lock_guard<std::mutex> lk(sharedMut_);
            auto mid = std::partition(workers_.begin(), workers_.end(), [](WorkerSlot& w) {
                return !(w.done && w.done->load(std::memory_order_acquire));
            });
            for (auto it = mid; it != workers_.end(); ++it) dead.push_back(std::move(*it));
            workers_.erase(mid, workers_.end());
            workers_.push_back({std::move(th), std::move(fin), pooled});
        }
        for (auto& w : dead) if (w.th.joinable()) w.th.join();
    }
    void reapFinishedWorkers() {           // caller must hold the GIL or sharedMut_
        workers_.erase(std::remove_if(workers_.begin(), workers_.end(), [](WorkerSlot& w) {
            if (w.done && w.done->load(std::memory_order_acquire)) { w.th.join(); return true; }
            return false;
        }), workers_.end());
    }
    std::atomic<int> liveWorkers_{0};      // workers that have not yet finished
    // …and how many of their BODIES are still running: given back the moment
    // a body returns, where liveWorkers_ waits for the thread's exit (the cycle
    // collector must not walk what a finishing thread is still freeing). A
    // check that asks "can another thread be running Raku code now?" reads
    // this one: right after `await start {…}` the thread may still be tearing
    // down, and reading liveWorkers_ there made `my $db := $d` refuse its cell
    // (promotionSafe) and a later `my $*X` invisible to a callee, now and then.
    std::atomic<int> runningBodies_{0};
    void workerStarting() { liveWorkers_++; runningBodies_++; }   // a body is about to run on a worker
    // A worker body's end: runningBodies_ drops now, liveWorkers_ at the
    // thread's exit. A pool thread's own end passes body = false (its jobs gave
    // their body counts back as each returned).
    void workerFinished(bool body = true);
    // runPooled's idle workers: not in liveWorkers_ while they wait (they hold
    // nothing of the program's), each queued job handed to one of them
    std::mutex poolM_;
    std::condition_variable poolCv_;
    std::deque<std::function<void()>> poolJobs_;
    int poolIdle_ = 0;
    bool poolStopping_ = false;            // drainWorkers: idle workers end, new jobs get threads
    std::atomic<bool> everSpawned_{false}; // a `start` has run: declarations pre-bind (see evalAssignInner)
    // Backpressure for worker creation, PARALLEL MODE ONLY. A tap-and-close
    // loop over interval supplies (syntax.t's CLOSE-phaser stress: 4 spawners
    // x 1000 activations, each a real thread with a 256 MiB virtual stack)
    // outran teardown and SEGFAULTED the process on thread/address-space
    // exhaustion. Above the cap a spawner reaps finished workers and waits
    // for the herd to thin — a closed ticker exits within one poll tick.
    // Under the GIL this must stay off: a spawner spinning while HOLDING the
    // lock would keep the very workers it waits for from finishing.
    void throttleSpawn() {
        if (!parallelMode_) return;
        while (liveWorkers_.load(std::memory_order_relaxed) >= 384) {
            std::vector<WorkerSlot> dead;
            {
                std::lock_guard<std::mutex> lk(sharedMut_);
                auto mid = std::partition(workers_.begin(), workers_.end(), [](WorkerSlot& w) {
                    return !(w.done && w.done->load(std::memory_order_acquire));
                });
                for (auto it = mid; it != workers_.end(); ++it) dead.push_back(std::move(*it));
                workers_.erase(mid, workers_.end());
            }
            for (auto& w : dead) if (w.th.joinable()) w.th.join(); // outside the lock
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    bool abandonedWorkers_ = false;        // a fire-and-forget worker outlived the mainline (daemon)
    std::atomic<bool> workerAbort_{false}; // set at teardown: workers unwind at their next safe point
    // Interpreter safe point: cheap check woven into the hot loop so a background
    // `start {…}` worker doing pure compute (no I/O to yield at) can still be
    // unwound when the program is shutting down. A no-op on the main thread and
    // whenever no abort is pending — just a thread-local bool + relaxed atomic,
    // inlined so hot loops pay ~nothing.
    // The same question for code that waits outside the interpreter (a worker
    // draining a child's pipes): is this a worker the program is ending under?
    bool workerShouldUnwind() const {
        return t_hot.poll.isWorker && workerAbort_.load(std::memory_order_relaxed);
    }
    inline void safePoint() {
        if (!t_hot.poll.isWorker) return; // main-thread loops never park or abort here
        if (workerAbort_.load(std::memory_order_relaxed)) throw WorkerAbortEx{};
        // Periodically hand the GIL back so a compute-bound worker can't starve the
        // main thread (which may be parked in yieldToWorker waiting for exactly this).
        if (++t_hot.poll.safePtCtr >= 4096) { t_hot.poll.safePtCtr = 0; workerYield(); }
    }
    // The gather probe's TIME budget, checked once per loop iteration — because a
    // probe spends it on WORK, not only on takes. `gather for 1..* { take $_ if
    // 45 < $_ < 55 }` runs dry after nine elements and then loops forever, so a
    // budget consulted only in gatherTake is never consulted again and merely
    // DECLARING the gather never returns. Stopping here means what filling the
    // take cap means: the prefix stands, the gather is lazy, and a consumer that
    // asks for more gets an unbudgeted re-run. A prefix of NONE is not a probe
    // (gatherTake says why), so a gather that has taken nothing yet runs on.
    inline void gatherProbePoint() {
        if (!t_hot.poll.gatherDeadline) return;         // nothing probing here (growing runs unbudgeted)
        if (++t_hot.poll.gatherTickCtr < 256) return;   // reading the clock is the cost, not the check
        t_hot.poll.gatherTickCtr = 0;
        gatherProbeCheck();
    }
    void gatherProbeCheck();  // out-of-line: read the clock, and stop the probe if it is spent
    // One gather activation — collector, take cap, probe deadline — pushed and
    // popped as a unit so t_hot.poll.gatherDeadline stays in step with the stack.
    inline void pushGatherFrame(PRef<ValueList> coll, size_t limit, long long deadline) {
        tctx().gatherStack.push_back(std::move(coll));
        tctx().gatherLimits.push_back(limit);
        tctx().gatherDeadlines.push_back(deadline);
        t_hot.poll.gatherDeadline = deadline;
    }
    inline void popGatherFrame() {
        tctx().gatherStack.pop_back();
        tctx().gatherLimits.pop_back();
        tctx().gatherDeadlines.pop_back();
        t_hot.poll.gatherDeadline = tctx().gatherDeadlines.empty() ? 0 : tctx().gatherDeadlines.back();
    }
    void workerYield(); // out-of-line: brief GIL release so siblings/main make progress
    // Cooperative handoff. gilYieldNotify() releases the GIL AND wakes a thread
    // parked in yieldToWorker (which the spawner uses to let a fresh worker run up
    // to its first blocking point — sleep/await — so pure-compute blocks finish
    // eagerly while blocking ones run concurrently).
    std::condition_variable gilReleased_;
    std::mutex gilRelMutex_;
    long gilReleaseCount_ = 0;
    void gilLock() { gil_.lock(); t_holdsGil = true; }  // a worker (re)taking the GIL
    void gilYieldNotify();                 // gil_.unlock() + bump the release counter + notify
    void yieldToWorker();                  // drop the GIL until some worker makes progress, then reacquire
    bool yieldToWorkerFor(double secs);    // …bounded: false if the wait expired with no progress
    void sleepYield(double secs);          // sleep with the GIL released so other threads run concurrently
    // Release the GIL around a blocking syscall (e.g. waiting on a child process),
    // so sibling worker threads run — and spawn their OWN children — concurrently.
    // gilPark() returns true if it actually released (only when async is engaged);
    // gilUnpark(true) reacquires and restores this thread's registers. The parked
    // window must touch no interpreter state (only thread-local buffers + syscalls).
    bool gilPark();
    void gilUnpark(bool wasParked);
    // Push react `c` once no other body of it runs (a `whenever $promise` body
    // fired later, on a worker of its own)
    void reactPushInTurn(const std::shared_ptr<ReactCtx>& c);
    // …and a supply block's, its delivery once every promise kept before its
    // own has placed theirs (SupplyTapCtx::promTurn)
    void supplyPromiseInTurn(const std::shared_ptr<SupplyTapCtx>& ctx, long long turn);
    // Spawn a worker running `code` (no args); returns a Promise Value backed by
    // a PromiseState. awaitPromise blocks the caller until `ps` completes, dropping
    // the GIL so the worker can run. drainWorkers joins everything at program end.
    Value spawnPromise(Value code, Value threadVal = Value(), bool fresh = false);   // (fresh: a `start`, with a `$/` and `$!` that begin Nil)
    static void enterWorkerScope(const std::shared_ptr<Env>& spawnScope, bool fresh = false);   // what every worker's body does first
    // In a catch (...): the `next`, `last`, `redo`, `proceed` or `succeed` that
    // left a thread's code with nothing to handle it, as the X::ControlFlow
    // Rakudo breaks the promise with (false: some other exception)
    bool escapedControlFlow(Value& cause, std::string& msg);
    // `proceed`: to the `when` it is in, or with none to take it, the
    // X::ControlFlow Rakudo throws where it runs (InterpreterCore.cpp)
    [[noreturn]] void throwProceed();
    // `succeed`: to the innermost running block with a `when` of its own, or
    // X::ControlFlow where it runs when there is none
    [[noreturn]] void throwSucceed(Value v, bool hasVal);
    // A promise's continuation: `code` runs as spawnPromise runs it, with no
    // Promise of its own, on an idle pooled worker if there is one (runPooled).
    void spawnContinuation(Value code);
    // Run `job` on a worker: an idle pooled one, else a new thread that joins
    // the pool after it. Parallel mode only; poolWorker is that thread's loop.
    void runPooled(std::function<void()> job);
    void poolWorker(std::function<void()> job);
    void stopPool();   // idle pooled workers end (drainWorkers, endPool)
    void endPool();    // …and are joined (the destructor)
    [[noreturn]] void endOnUnhandled(const RakuError& e);   // the scheduler's end for an unhandled error
    void sunkStartBroke(const std::shared_ptr<PromiseState>& ps, const Value& sched);   // (Interpreter.cpp)
    void sinkStart(const Value& promise);
    Value cueJob(Value code, double delaySecs, double everySecs, long long times,
                 Value stopF, Value catchF); // $*SCHEDULER.cue — returns a Cancellation
    // Real (wired) tap of a Supply value: on-demand blocks run with emits routed
    // downstream; live Suppliers register a tap record; async-socket supplies
    // spawn their I/O worker. Returns a Tap value (ext = TapHandle when wired).
    Value tapSupply(const Value& s, Value emitCb, Value doneCb, Value quitCb);
    // Supplier::Preserving: hand a fresh tap the events kept while nobody was
    // listening, in order, and empty the store so the next quiet period starts
    // clean (S-09). Called from both tap-registration paths.
    void replayPreserved(const Value& sup, Value& tapRec);
    // Park a {emit, done, quit, bin} record on a Proc::Async stream Supply's
    // proc ({proc, stream, split?…}), wrapping emit in the .lines splitter when
    // marked; runProcPromise feeds the record when the process runs. Shared by
    // `.tap`/`.act` (MethodCallPart2) and `whenever` in a supply block (tapSupply).
    void registerProcStreamTap(const Value& s, Value emitCb, Value doneCb, Value quitCb);
    // Wire a `signal(SIGINT,…)` Supply: install a handler (self-pipe trick),
    // register the tap, and lazily spawn the dispatcher worker that runs the
    // whenever block under the GIL when a signal arrives. reactCtx (may be null)
    // is pushed on the worker's reactStack_ so a `done` in the block closes it.
    Value tapSignal(const std::vector<int>& sigs, Value emitCb, Value doneCb,
                    std::shared_ptr<ReactCtx> reactCtx);
    // Wake the signal dispatcher out of its blocking read() at shutdown (it
    // cannot see workerAbort_); called by drainWorkers so exit is prompt.
    void wakeSignalWorker();
    // Flag-and-notify every parked react at shutdown (see runReactLoop).
    void wakeParkedReacts();
    std::mutex parkedReactsMut_;
    std::vector<std::weak_ptr<ReactCtx>> parkedReacts_;
    // Legacy eager semantics: run an on-demand supply block now, collecting its
    // emits into a values-backed Supply (what `supply {…}` used to return).
    Value drainSupplyBlock(const Value& s);
    Value liveSupplyList(const Value& s, bool seq);   // a Supplier-fed supply's `.list` or `.Seq`, read as the values come
    [[noreturn]] void throwAwaited(RakuError err, const decltype(RakuError::bt)& awaitBt);   // what `await` raises: the error, as an X::Await::Died
    void endTap(const Value& tap);
    Value waitSupply(const Value& s);
    void closeTapHandle(const std::shared_ptr<TapHandle>& h); // run closers + CLOSE phasers once
    void maybeFinishSupply(const std::shared_ptr<SupplyTapCtx>& ctx); // fire done when block returned + no live inner taps
    void closeOverRunningBody();                                      // a supply body's CLOSE sees its lexicals
    // Hand over the events S-53 deferred, in arrival order. Only the outermost
    // body drains; a nested one returns and lets its caller carry on.
    void drainSupplyQueue(const std::shared_ptr<SupplyTapCtx>& ctx);
    // S-57: run a whenever's QUIT phasers over a source quit. They behave like
    // CATCH — only a `when`/`default` that MATCHES consumes the quit; anything
    // else lets it travel on to the tapper once the body has run.
    // 0 = consumed, 1 = propagate the original, 2 = propagate `replacement`.
    int runQuitPhasers(const ValueList& quitP, const Value& ex, Value& replacement);
    // One delivery into a supply activation, wrapped for S-53: it runs now when
    // no body is running, and otherwise joins the queue behind the body that
    // is. `sub` tags the entry with its subscription. `waitIfBusy` false: a
    // body another thread is running is not waited for, just queued behind.
    // `placed`, if given, runs once the delivery is queued, running or dropped.
    Value supplyDelivery(const std::shared_ptr<SupplyTapCtx>& ctx, long long sub,
                         std::function<void(Interpreter&, ValueList&)> fn, bool waitIfBusy = true,
                         std::function<void()> placed = {});
    std::atomic<int> noCycleBreak_{0}; // >0: breakSelfClosures suspended (supply-block wiring; env outlives frame; any thread)
    std::atomic<long> cuedLoads_{0}; // outstanding cued jobs ($*SCHEDULER.loads)
    void awaitPromise(const std::shared_ptr<struct PromiseState>& ps);
    // Has promise `p` settled? Every shape a Promise takes here: a start/vow
    // promise (its PromiseState), a timer (its moment has passed, or it was kept
    // or broken by hand), an anyof/allof combinator (folded from its members, a
    // nested combinator included), anything else by its stored status.
    static bool promiseSettled(const Value& p);
    // Keep (or break) promise `p` with `v`: its waiters wake, its hash shows the
    // status, its `.then` continuations run. (MethodCallPart1c.cpp)
    void settlePromise(Value p, bool broken, const Value& v);
    Value supplyOver(const Value& src);
    // Settle the promise a Proc::Async's `.ready` gave out from what is known
    // of the process now; `final`: the spawn has been tried, no PID will come.
    void procReadySettle(const Value& proc, bool final = false);
    Value procDescriptor(const Value& proc, bool err);   // `$proc.stdout.native-descriptor` (ProcStreams.cpp)
    void procDescriptorSettle(const Value& proc);
    // `.then` on an anyof/allof: run `fn` once the combinator settles, at once
    // if it already has (see the definition for how the members are watched).
    void thenCombinator(const Value& combo, std::function<void()> fn);
    void runReactLoop(const std::shared_ptr<ReactCtx>& ctx); // block until live sources done
    void engageGil();                      // lazily lock the GIL on first async use
    void drainWorkers();
    // The exit-flush registry: every open write handle, so that one the program
    // never closes still reaches its file. `.close` takes its entry out again
    // (forgetWriteHandle), or a loop that opens and closes files grew by a
    // handle per iteration. A slot it empties is a null left in place, so the
    // rest keep their order; the holes are squeezed out once they are half.
    void registerWriteHandle(const PRef<ValueMap>& h);
    void forgetWriteHandle(const ValueMap* h);
    void flushOpenWriteHandles();  // flush any unclosed write handle at program exit
    std::vector<PRef<ValueMap>> openWriteHandles_;
    std::unordered_map<const ValueMap*, size_t> writeHandleSlot_;
    size_t writeHandleHoles_ = 0;
    std::mutex writeHandlesM_;     // threads open and close files at once
    // ---- IO::Handle output buffering (out-buffer) --------------------------
    // The one place bytes written through a file handle reach the file: append
    // `s`, honouring the handle's mode and whether earlier bytes already went
    // out (so a second write appends instead of truncating what the first one
    // wrote). Caller holds rtOutMutex.
    void fhAppendToFile(const PRef<ValueMap>& h, const std::string& s);
    // Hand `s` to a write handle: buffer it, or push it (and whatever was
    // pending) to the file when out-buffer says it no longer fits.
    void fhWrite(const Value& h, const std::string& s);
    // Put whatever is pending on disk now. Returns true if anything moved.
    bool fhFlush(const Value& h);
    // The effective out-buffer of a handle — a std handle's lives process-wide.
    long long fhOutBuffer(const Value& h);
    // `$fh.out-buffer = N`. The RESIZE itself flushes, which is what makes the
    // size observable: roast's S32-io/out-buffering.t sets a new size mid-write
    // and reads the file before anything else is written.
    Value fhSetOutBuffer(const Value& h, const Value& n);

    // Per-thread execution registers — current scope, dyn-var chain, gather/supply/
    // make collectors, call depth, package prefix. Held in a `static thread_local`
    // so each real worker thread owns its own set: interpreter execution needs no
    // per-handoff register swap (the GIL still serialises WHO runs; saveCtx/loadCtx
    // now merely shuffle within a thread's own copy — a harmless round-trip). The
    // moved fields live in ExecContext. NB one Interpreter is live per thread, so a
    // static thread_local is safe. Access via tctx().<field>.
    //
    // The thread_local itself is a constant-initialized POINTER to the thread's
    // context (t_hot.ctx, beside the loop poll), not the context. A
    // thread_local with a destructor is reached through an init guard on every
    // mention, and on Darwin each mention cost two _tlv_get_addr calls (the
    // guard, then the variable; from another file, through a wrapper call
    // besides), which Clang cannot merge — 10-14% of an interpreted program's
    // samples. A trivial pointer's address is one _tlv_get_addr that Clang
    // computes once per function, and a mention is a load and a test. The context it points at is a thread's own (a
    // thread_local in InterpreterCore.cpp, bound by tctxBind on the thread's
    // first mention), so it lives and dies exactly as the ExecContext
    // thread_local itself did.
    [[gnu::noinline, gnu::cold]] static ExecContext& tctxBind();
    static ExecContext& tctx() {
        ExecContext* p = t_hot.ctx;
        if (RAKUPP_UNLIKELY(!p)) return tctxBind();
        return *p;
    }
    // the process-wide "live" Interpreter the NativeCall trampolines and the
    // language-revision probe dispatch through (set by the constructor)
    static Interpreter* liveTarget();
    void adoptProcessStatics();   // point them at THIS Interpreter (the constructor does; a scratch host hands them back)
    // Which packages were declared with `module` / `package` rather than
    // `class` — 1 = module, 2 = package. They are NOT in `classes_` (a module
    // is a namespace here, not a type), so `.HOW` has nowhere else to learn it,
    // and Rakudo answers a different metaobject for each.
    StrMap<signed char> pkgKind_;
    std::set<std::string> rightAssocOps_; // user infixes declared `is assoc<right>`
    // The most recent declaration of each package name, stub or full, class or
    // package: a later `my package A` hides an earlier `my class A` as a type.
    // (flags, not the node: an EVAL's AST may be gone by the next lookup)
    struct LastDecl { const void* node = nullptr; bool isPackage = false, isStub = false; };
    std::unordered_map<std::string, LastDecl> lastDecl_;
    bool nameIsPackageNow(const std::string& n) const {
        auto it = lastDecl_.find(n);
        return it != lastDecl_.end() && it->second.isPackage;
    }
    // a module/package's own declarator pod (`#|` above, `#=` below), which is
    // what `M.WHY` answers — a package has no ClassInfo to hang it on
    std::unordered_map<std::string, std::string> pkgPod_;
    std::map<std::string, std::string> pkgPodTrail_;   // …its `#=` part alone
    std::shared_ptr<ClassInfo> howModuleClsInfo_, howPackageClsInfo_;   // their metaobjects
    std::shared_ptr<Env> global_;
    // `R[42]` written twice is ONE type: role puns memoised by argument identity.
    std::map<std::string, std::string> rolePunCache_;
    std::string roleArgsDisplay(const std::string& roleName, const ValueList& argv, bool byType = false);   // (byType: a value by its type)
    bool userTypeRefuses(const Value& rhs, const std::string& want);
    bool lexicalAliasAccepts(Env* scope, const std::string& ty, const Value& v);
    void varWhereCheck(const std::string& nm, const Value& rhs);
    void varWhereCheckIn(const std::shared_ptr<Env>& owner, const struct Expr* where, const std::string& nm, const Value& rhs);   // …in the scope that declared it
    void varSmileyCheck(const std::string& nm, const Value& rhs);   // `my Int:D $x` / `:U`
    [[noreturn]] void smileyRefused(const std::string& nm, const Value& rhs, std::string want, char sm);
    // --exe: a compiled store's checks (Codegen::scalarStore): a `:D`/`:U`, and
    // the refusals of a `where` and of a subset's `where`
    void rtSmileyStore(const Value& rhs, char sm, const char* want, const char* nm);
    [[noreturn]] void rtWhereRefused(const Value& rhs, const char* nm);
    [[noreturn]] void rtStoreRefused(const Value& rhs, const char* want, const char* nm);
    std::shared_ptr<Env> curPkgEnv_; // package scope `our` installs into (global_, or a module's env during load)
    // True when the code being executed was written for 6.e or later. Every
    // 6.e-only routine, method and behaviour is gated on this, so a 6.d program
    // cannot tell which engine is running it. See docs/dev/plans/6E-PLAN.md.
    bool sixE() const { return langRev_ >= 2; }
    // True once anything in the process has been compiled under a revision other
    // than the default. Almost every program is one unit of 6.d, and then the
    // per-call revision switch has nothing to do — this lets the call path skip
    // it on a single bool instead of reaching into the callee.
    bool anyRevSwitch_ = false;
    // `use experimental :rakuast` — whether the RakuAST:: namespace is visible to
    // the unit being executed. Per compilation unit, like langRev_ below, and
    // save/restored around a module load beside it: a module that wants the
    // names says so itself, exactly as Rakudo requires.
    //
    // Declared HERE, in the three bytes of padding after anyRevSwitch_, and not
    // beside langRev_ where it reads better: put after the int it shifts every
    // later member of Interpreter by eight bytes, and an A/B measured that
    // re-layout at about +1% across the perf kernels — a cost with no feature
    // behind it.
    bool rakuAstPragma_ = false;
    // Subs that 6.e adds to CORE. Under 6.d they must not exist at all — a
    // program that calls one gets "Undefined routine", as it does in Rakudo,
    // where these live in CORE.e and a 6.d unit never loads it.
    static bool sixEOnlySub(const std::string& n) {
        return n == "snip" || n == "snitch" || n == "rotor" || n == "trans" || n == "nano";
    }
    // Callable under 6.d, but only because the caller's own revision says so:
    // resolves a builtin name unless this revision is not supposed to see it.
    bool builtinVisible(const std::string& n) const { return sixE() || !sixEOnlySub(n); }
    int langRev_ = 1; // language revision: 0=6.c, 1=6.d (default, matches Rakudo), 2=6.e (via `use v6.e.PREVIEW`). Affects e.g. sqrt/roots of negatives -> Complex
    // (The RakuAST:: names need no pragma: Rakudo 2026.08 refused them under
    // 6.d without `use experimental :rakuast`, and 2026.09 does not, rakudo#6134
    // and #6137. The pragma is still read, and still a no-op.)
    // Redispatch chain for callsame/callwith/nextsame/nextwith: each entry knows how to
    // invoke the NEXT candidate (e.g. a built-in shadowed by a user method) and the
    // current routine's args (for the *same variants).
    // next: the next-less-specific candidate (callsame/nextsame/callwith/nextwith).
    // restart: re-dispatch the SAME routine from scratch with new args (samewith).
    // An entry lives on the C++ frame of the call that pushed it (RedispatchPush
    // takes it off again, whatever way that call ends), so the stack holds
    // pointers, and an entry costs what it stores: a running multi's is three
    // references and the arguments (MultiFrame, MultiDispatch.cpp).
    struct RedispatchCtx {
        ValueList sameArgs; bool lastcall = false; bool fromChain = false;
        // set while a no-match deferral is walking UP this frame, so the
        // ancestor's dispatcher cannot pick the same frame and bounce back
        bool chainDeferred = false;
        // a WRAPPER's candidate list is an iterator with one
        // entry: once callsame/callwith took it, another
        // finds it exhausted and answers Nil (nextcallee
        // hands out the callable itself and is not counted)
        bool wrapperFrame = false; bool spent = false;
        // a chain frame's method name: only ITS dispatcher defers up it
        const std::string* chainName = nullptr;
        // a wrapper's frame: the routine or block it was pushed for, and the
        // routine that was running then (samewith asks whether it still is)
        const Callable* runs = nullptr;
        uint64_t pushedIn = 0;
        virtual Value next(ValueList na) = 0;
        virtual bool canRestart() const { return false; }
        virtual Value restart(ValueList) { return Value::nil(); }
        // whether `next` would find a candidate at all, when the
        // frame can tell (nextcallee answers Nil when it would not)
        virtual bool hasNext() { return true; }
        // `next` and `restart` as routines that outlive the frame: nextcallee
        // hands the first out, a gather's block keeps the second
        virtual std::function<Value(ValueList)> nextFn() = 0;
        virtual std::function<Value(ValueList)> restartFn() const { return nullptr; }
        RedispatchCtx() = default;
        RedispatchCtx(const RedispatchCtx&) = delete;
        RedispatchCtx& operator=(const RedispatchCtx&) = delete;
    protected:
        ~RedispatchCtx() = default;
    };
    // An entry made of two functions: a wrapper's, a built-in's hook
    struct RedispatchFn final : RedispatchCtx {
        std::function<Value(ValueList)> nextF, restartF;
        RedispatchFn(ValueList same, std::function<Value(ValueList)> n, std::function<Value(ValueList)> r = nullptr)
            : nextF(std::move(n)), restartF(std::move(r)) { sameArgs = std::move(same); }
        Value next(ValueList na) override { return nextF(std::move(na)); }
        bool canRestart() const override { return (bool)restartF; }
        Value restart(ValueList na) override { return restartF(std::move(na)); }
        std::function<Value(ValueList)> nextFn() override { return nextF; }
        std::function<Value(ValueList)> restartFn() const override { return restartF; }
    };
    struct RedispatchPush {
        std::vector<RedispatchCtx*>& st;
        explicit RedispatchPush(RedispatchCtx& f) : st(redispatchStack()) { st.push_back(&f); }
        ~RedispatchPush() { st.pop_back(); }
        RedispatchPush(const RedispatchPush&) = delete;
    };
    // a multi's dispatch, and one step of it (MultiDispatch.cpp). `lane`: nothing
    // is set up for this call that its candidate would have to be given
    Value dispatchMultiSub(const Value& codeVal, ValueList args, const std::vector<ExprPtr>* rwArgs, bool lane = false);
    Value dispatchMultiMethod(const Value& codeVal, const Value& self, ValueList args, const std::vector<ExprPtr>* rwArgs);
    Value multiSubStep(struct MultiChain& ch, ValueList as);
    Value multiMethodStep(struct MultiChain& ch, ValueList as);
    // These three are per-thread call-stack state (a worker builds its own redispatch
    // chain / react stack / thread-depth). Left as plain members in step 1 because they
    // weren't in the swapped ExecContext set; made `static thread_local` here (step 3a)
    // so true parallel execution can't corrupt them. Cross-thread emit uses the
    // mutex-guarded ReactCtx, not reactStack_. The redispatch chain is read on
    // every call, so it is reached as tctx() is: a constant-initialized pointer
    // to the thread's own vector, bound on first use (see tctx() for why).
    RAKUPP_CONSTINIT static thread_local std::vector<RedispatchCtx*>* redispatchPtr_;
    [[gnu::noinline, gnu::cold]] static std::vector<RedispatchCtx*>& redispatchBind();
    static std::vector<RedispatchCtx*>& redispatchStack() {
        std::vector<RedispatchCtx*>* p = redispatchPtr_;
        if (RAKUPP_UNLIKELY(!p)) return redispatchBind();
        return *p;
    }
    // (how many loop bodies run on this thread is t_hot.poll.loopNest)
    // A `proto` with a real body runs AROUND the dispatch; the `{*}` inside it is
    // where the candidates are finally chosen. One frame per active proto body.
    struct ProtoCtx { std::function<Value(ValueList)> dispatch; ValueList args; };
    // the group's bodied proto, when it has real candidates to dispatch to (else null)
    const Value* protoBodyOf(const Callable& c);
    int dispatchByShape(Callable& c);   // 1: the arguments' types alone decide a dispatch of `c`; 2: with the outcomes of its candidates' `where`s and literals; else 0
    // What decides a dispatch for arguments of one shape: the `where`s and
    // literals of the candidates that fit it, in declaration order, and the
    // winner for each pattern of their outcomes (bit i: tests[i] passed; null: no candidate, or an ambiguous call).
    struct MultiTests {
        struct Test { const Value* cand; const Param* p; size_t arg; };
        std::vector<Test> tests;
        std::vector<const Value*> win;   // 1 << tests.size() of them
        bool died = false;               // some null in `win` is a call that dies, not one no candidate takes
    };
    bool multiPickByShape(Callable& c, const ValueList& as, MultiTests& out);   // (MultiDispatch.cpp)
    Value protoRedispatch(); // the `{*}` dispatch point inside a proto body
    Value callProtoBody(const Value& proto, const std::function<Value(ValueList)>& dispatch,
                        ValueList args, const std::vector<ExprPtr>* rwArgs);
    Value callProtoBodyMethod(const Value& proto, const Value& self,
                              const std::function<Value(ValueList)>& dispatch,
                              ValueList args, const std::vector<ExprPtr>* rwArgs);
    static thread_local std::vector<ProtoCtx> protoStack_;
    // `&name`s the MAIN PROGRAM declared itself. A module's exports are published
    // as globals, so without this a `use`d module could overwrite the program's own
    // sub of the same name — Rakudo never does: an import and a declaration of one
    // name is a redeclaration ERROR there, and a name the module did not actually
    // export (a tag the `use` did not ask for) is simply the program's own.
    std::set<std::string> mainlineSubNames_;
    // Every enum's pair-list, by name. `.enums`/`.pick`/`.roll` on an enum TYPE
    // look the declaration up lexically, which fails wherever the declaration is
    // not in scope — a role's `::EnumBits` type capture reaches the type object
    // from the role body, where the consumer's `my enum MyBits` never was.
    std::unordered_map<std::string, Value> enumPairs_;
    std::unordered_map<std::string, int> enumLangRev_;   // enum name → the revision it was declared under
    StampedMap<std::string> namedRegex_, namedRegexKind_; // lexical `my regex NAME {…}` -> pattern/kind
    // …and the same source, reachable from the ROUTINE a named regex also
    // defines (`&NAME`). An EXPORTED token reaches its importer only as that
    // routine — the map above holds what the importing unit declared, not what
    // it imported — so a `<NAME>` subrule could not find the pattern and matched
    // the empty string. Keyed by Callable so nothing is paid per ordinary sub.
    std::unordered_map<const Callable*, std::pair<std::string, std::string>> regexRoutineSrc_;
    bool regexRoutineAsRegex(const Value& v, Value& out);   // `&NAME` of a `my token` as its Regex
    // `<{ … }>` patterns by (flags, source) — see dynRegexFor. shared_ptr, not
    // unique_ptr: Regex is incomplete in this header and the map dies with the
    // interpreter. Guarded: matches run on worker threads too.
    std::unordered_map<std::string, std::shared_ptr<Regex>> dynRxCache_;
    std::mutex dynRxMutex_;
    std::vector<std::string> argv_;
    std::shared_ptr<Program> mainSigProg_; // --exe: owns the Params &MAIN's metadata borrows (registerCompiledMain)
    static thread_local ReactStack reactStack_; // active `react {}` event loops
    RAKUPP_CONSTINIT static thread_local int threadDepth_; // >0 while running inside a Thread.start/Promise worker block (is-initial-thread)
public:
    Value currentThread();            // `$*THREAD`: the Thread this code runs on
    static long long newThreadId();   // the next Thread id (1 is the initial thread's)
private:
    // (cur_/dynStack_/curStateEnv_/gatherStack_/supplyStack_/makeTargets_/pkgPrefix_/
    //  callDepth_ moved into the per-thread tctx() above.)
public:
    std::string finishData_;          // $=finish data block of the module being run
    std::string podData_;             // rendered =pod content (printed at end in --doc mode)
    ValueList podDom_;       // $=pod structured DOM (Pod::Block values)
    // The $=pod a running EVAL sees is its own unit's, on its own thread: race
    // workers EVAL at once, and swapping podDom_ itself freed it twice.
    static thread_local ValueList* t_evalPod;
    ValueList& podDomNow() { return t_evalPod ? *t_evalPod : podDom_; }
    bool docMode_ = false;            // --doc: run DOC phasers and print the rendered POD
    // A test builtin that RUNS user code before reporting (lives-ok/dies-ok/
    // throws-like/…) must name its own CALL SITE, not wherever the block ended up:
    // running the block advances curLine_ into the callee. Save on entry, restore
    // before emitTest.
    int testLine() const { return curLine_; }
    void restoreTestLine(int l) { curLine_ = l; }
    // What Test's END does as a program ends: the closing summary, then the exit
    // status — `code` is the program's own, `exited` when an `exit` set it.
    // run() and the native `--exe` main both end with it.
    int testRunEnd(int code, bool exited);
    // Parameter lists for signatures built at RUNTIME — Signature.new, and the
    // Callable `nativecast($signature, …)` makes from one. A Callable BORROWS its
    // params from the AST (Callable::params is a pointer into it), and a signature
    // composed out of type objects has no AST at all; these live as long as the
    // interpreter, and the shared_ptr per entry keeps each vector's address stable
    // however the holder grows.
    std::vector<std::shared_ptr<std::vector<Param>>> runtimeParams_;
    std::string srcFile_;             // source file path as invoked
    // The `:auth<…>` of the `use` being loaded, set by the statement just
    // before loadModule and taken by loadModuleImpl (DEPS-PLAN): a missing
    // module's fetch passes it on as proof of intent.
    std::string pendingUseAuth_;
    // DEPS-PLAN: ask `rakupp install --auto` for a module no search found.
    // True when it installed something worth searching again; otherwise
    // `reason` holds what it said, for the error.
    bool depsFetch(const std::string& name, const std::string& verReq,
                   const std::string& auth, std::string& reason);
    // Without --auto: the lines a missing module's error gains — every module
    // the program uses that nothing provides, and how to install them.
    std::string depsMissingHint(const std::string& name);
    // $*PROGRAM-NAME when it is not the source file: a COMPILED binary IS the
    // program, so it is named by the command that ran it (argv[0]), not by the
    // .raku file it was built from — which on the user's machine may not even
    // exist any more. Empty for an interpreted run, where the two are the same.
    std::string progName_;
    const std::string& progName() const { return progName_.empty() ? srcFile_ : progName_; }
    std::string srcFileAbs_;          // absolute source file path ($?FILE)
    std::string curDeclFile_;         // file whose top level is executing (module load switches it)
    size_t curDeclDepth_ = 0;         // callFrames depth when curDeclFile_ was set: a frame above it is a routine entered since
    std::map<std::string, std::string> unitNameOfFile_; // module source path → the name it was loaded as ($?FILE's " (Name)")
    // a file as `$?FILE`, `&f.file` and a frame's `.file` name it: a module's
    // path is absolute and followed by " (Name)"
    std::string unitFileName(const std::string& file);
    std::string fileConstNow();       // $?FILE: the file the executing code was WRITTEN in
    std::string declFileNow();        // the file a routine declared NOW was WRITTEN in
    // the file whose top level is executing — the program, or a module/EVALFILE
    // that switched it underneath. NOT what a routine declared at RUNTIME should
    // record: see declFileNow().
    std::string curDeclFile() const { return curDeclFileRef(); }
    const std::string& curDeclFileRef() const {
        return !curDeclFile_.empty() ? curDeclFile_
             : (srcFileAbs_.empty() ? srcFile_ : srcFileAbs_);
    }
    IStr declFileNowI();              // declFileNow(), interned: what a new routine records
    Value captureBacktrace();         // innermost-first BacktraceFrame list (Exception.throw)
    // --- backtrace rendering (issue #67) -----------------------------------
    // How much of a captured chain to show. The uncaught-error printer asks for
    // the readable form; `.gist` and `Backtrace.Str` ask for the plain Rakudo
    // frame lines, because those are STRINGS that programs print and compare.
    struct BtStyle {
        bool excerpt  = false;  // source line under the origin frame
        bool typeLine = false;  // `  (X::Type)` after the message
        bool colour   = false;  // ANSI, only for a terminal
        bool collapse = true;   // fold runs of identical frames, cap the total
        bool full     = false;  // --ll-exception: hidden frames too, no cap
        bool inPlace  = false;  // print an in-place try/do/quietly block's frame (a warning's position does)
        int  cap      = 40;
    };
    bool llException_ = false;        // --ll-exception: every frame, uncollapsed, uncapped
    BtStyle btStyleForStderr();       // the style the uncaught printer uses (env + isatty)
    // Rakudo-shaped frame lines ("  in sub f at FILE line N\n" each), for a
    // captured chain. `originFile` names the file whose top level was running.
    std::string renderFrames(const BtRecord& rec, const BtStyle& st);
    // …and for a materialized Backtrace list of BacktraceFrame hashes.
    std::string renderBacktraceValue(const Value& bt, const BtStyle& st);
    // The frames a caught exception object carries (`__bt`), materialized into
    // a Backtrace list on first ask and cached back onto the object.
    Value backtraceOf(const Value& exObj);
    Value failureBacktrace(const Value& failure, bool mess);   // a Failure's `.backtrace` / `.mess` (InterpreterBinding.cpp)
    std::string srcLineOf(const std::string& file, int line); // one source line, cached ("" = unavailable)
    // The whole diagnostic an uncaught error prints: message, type, frames, and
    // the alt section when there is one. Also what `warn` and the REPL render.
    std::string renderError(const RakuError& e, const BtStyle& st);
    std::string warnFrame();          // the one frame a `warn` reports ("" when off)
    std::map<std::string, std::vector<std::string>> srcLineCache_;
    // %?RESOURCES for the module currently being loaded (dist resource files);
    // a stack because module loads nest (a module can `use` another).
    ValueList resourceStack_;
    ValueList distStack_; // $?DISTRIBUTION of the module being compiled
    // run-script executes an installed script via a NESTED run(); the wrapper's
    // own &MAIN is still in scope there, and auto-dispatching it again would
    // recurse forever when the script defines no MAIN of its own. This holds
    // the &MAIN visible at run-script entry; run() refuses to auto-invoke it.
    const Value* inheritedMainBarrier_ = nullptr;
    // `module Zef:ver(…):auth(…):api(…)` — a PACKAGE has no ClassInfo, so its name
    // adverbs live here (name → ver/auth/api) for .^ver/.^auth/.^api to answer.
    struct PkgMeta { std::string ver, auth, api; };
    std::map<std::string, PkgMeta> pkgMeta_;
    Value buildResourceMap(const std::string& repo, const std::string& distId); // dist files → resource Hash
    Value buildSourceResourceMap(const std::string& distRoot, bool listAll = false); // source checkout META6 `resources` → resource Hash
    Value buildDistribution(const std::string& distRoot);      // source checkout META6 → $?DISTRIBUTION
    // Distribution::Path / ::Hash / a repository's own: {meta, prefix} with its
    // type name; `fabricateFiles` fills meta<files> from bin/ and resources
    Value makeDistribution(Value meta, const std::string& prefix, const std::string& type, bool fabricateFiles);
    // Does a dist's ver/api/auth field satisfy a DependencySpecification matcher?
    bool distFieldMatches(const std::string& field, const Value& matcher, bool isAuth, bool starIsWildcard);
    // CompUnit::Repository::FileSystem: the one distribution its tree is
    Value curfsDistribution(ObjectData& repo);
    // …and what its `.resolve` and `.need` answer for a module: a CompUnit, or
    // the next repository's answer
    Value curfsUnit(const Value& repo, bool need, ValueList& args);
    // Which folder of the search path, or which store, holds the module `spec`
    // names: its repository, distribution and version go into `cu`
    bool locateUnit(ValueMap& cu, const std::string& name, const Value& spec);
    // CompUnit::Repository::Installation: the stored dists providing `spec`'s
    // short-name that satisfy its matchers, newest first
    ValueList curiCandidates(const std::string& prefix, const Value& spec);
    // the `core` repository's one distribution, if `spec` (null: any) asks for it
    ValueList coreDists(const Value* spec);
    // `$repo.need` of an explicit store loads THIS dist's source (see loadModuleImpl)
    struct PinnedInstall { std::string name, repo, distId, srcId; };
    std::optional<PinnedInstall> pinnedInstall_;
    // `require "path"` and `require Stub:file(path)` load THAT file, not what
    // the search path makes of its name, and run its `sub MAIN` (loadModuleImpl)
    struct PinnedFile { std::string name, path; };
    std::optional<PinnedFile> pinnedFile_;
    std::string requireFilePath(const std::string& spec); // the file a `require "spec"` names, or ""
    Value buildInstalledDistribution(const std::string& repo, const std::string& distId); // CURI dist/<id> meta → $?DISTRIBUTION
    Value buildEmbeddedResourceMap(const std::string& distKey); // resources compiled INTO this binary → resource Hash
    Value buildEmbeddedDistribution(const std::string& distKey); // embedded META6 → $?DISTRIBUTION
    std::string mainUsage();          // Rakudo-format usage text from &MAIN ($*USAGE)
    Value bufBitOp(Value& buf, const std::string& m, ValueList& args); // Buf read/write-(u)bits/-num/-int
    Value bufSplice(Value& buf, ValueList& args); // Buf.splice — mutates in place, answers the removed bytes
    std::string execPath_;            // absolute path of the rakupp binary (for $*EXECUTABLE)
    std::string stdinEnc_;            // `$*IN.encoding(…)` outlives the fresh handle each `$*IN` read makes ("bin" = binary)
    int quietDepth_ = 0;              // inside a `quietly {…}`, warn() is suppressed (codegen bumps it too)
private:

    // test harness state
    long planned_ = -1;
    long testNum_ = 0;
    long failCount_ = 0;
    bool usedTest_ = false;
    int subtestDepth_ = 0;
    std::vector<bool> subtestIsSub_; // per open subtest: its body is a Sub (so `plan skip-all` can return from it)
    bool subtestFailed_ = false;
    bool bailedOut_ = false; // bail-out was called: suppress the trailing auto-plan
    // Source line of the statement currently executing (test diagnostics).
    // Written on EVERY statement, so a thread_local costs a TLV lookup per
    // statement on macOS — measured +6% on loopsum. A relaxed atomic global is
    // a plain store, defined under concurrency, and TSan-clean. It stays that
    // one shared value until a worker thread is created, at which point the
    // sharing would put another thread's line in this one's frames and every
    // thread moves to its own (stmtLinesGoThreaded, above).
    struct RelaxedLine {
        void operator=(int x) {
            if (g_stmtLineThreaded.load(std::memory_order_relaxed)) t_stmtLine = x;
            else g_stmtLine.store(x, std::memory_order_relaxed);
        }
        operator int() const {
            return g_stmtLineThreaded.load(std::memory_order_relaxed)
                       ? t_stmtLine : g_stmtLine.load(std::memory_order_relaxed);
        }
    } curLine_;
    int testAssertLine_ = 0; // the outermost `is test-assertion` routine's CALL line: where its failures are reported
    int todoRemaining_ = 0;  // number of upcoming tests marked TODO by a bare `todo` statement
    std::string todoReason_; // reason for the pending TODO block
    int dieOnFail_ = -1;     // cached RAKU_TEST_DIE_ON_FAIL flag (-1 = not yet read)
    int todoSubtestDepth_ = 0; // inside a TODO-marked subtest: failures neither die nor count
    std::string todoSubtestReason_; // …and the reason its inner assertions are marked TODO with
    // `&builtin` must answer the SAME Callable every time, so `&dir.wrap({…})`
    // mutates the object the call path consults (File::Find's suite mocks `dir`
    // exactly this way). Populated lazily; empty for programs that never take a
    // builtin reference, which keeps the call path's check free.
    std::map<std::string, Value> builtinRefs_;
    // Every END phaser of every unit loaded so far. Rakudo REGISTERS an END
    // where it is written and runs it at exit — once, wherever it sits: an END
    // in a sub that is never called still runs, and one in a sub called three
    // times still runs once. `env` is the scope its body will run in; entering
    // a block that holds it captures the scope again, so the LAST entry wins,
    // as Rakudo's closure clone does.
    // `key` is its SOURCE POSITION in the whole compilation, and the ENDs run in
    // reverse key order. A unit loaded by another (a module, an EVAL) hangs off
    // the loader's key at the position of the `use` that pulled it in, so a
    // module's ENDs sort after the loader's ENDs written above that `use` and
    // before those written below it — which is where Rakudo, compiling the
    // module at that point, registers them.
    // `entered` is false while `env` is still the unit scope the registration
    // gave it — the block holding the phaser never ran, so the containers
    // Rakudo's compile-time pad would have do not exist and the body has to be
    // run leniently rather than die on a name that is merely unreachable.
    struct EndPhaser { Block* blk; std::shared_ptr<Env> env; std::vector<int> key; bool entered; const std::vector<StmtPtr>* body = nullptr; };   // body: the statements of the scope `env` is, once entered
    std::vector<EndPhaser> endPhasers_;
    // Every ROUTINE body that lexically holds an END, and which ENDs — so
    // calling it re-captures the phasers nested anywhere inside, not only its
    // own children. Read under endPhaserMut_ and only until a Callable has
    // cached the answer (Callable::endsScan); a Block reads the same list off
    // its own AST node instead (Block::endsWithin), which no lock guards
    // because a block cannot run before its unit registers. The shared_ptr is
    // what makes the cached answer safe: a later unit rehashing this map must
    // not move a vector a Callable is holding.
    std::unordered_map<const std::vector<StmtPtr>*, std::shared_ptr<const std::vector<Block*>>> endsUnder_;
    std::atomic<bool> endsUnderAny_{false};   // …anything in it at all: the check every call makes
    std::mutex endPhaserMut_;  // the capture may run on any thread (a sub with an END, called from a `start`)
    // Register a unit's ENDs (any depth, source order) and skip them in place.
    void registerEnds(const Program& prog);
    std::atomic<int> endUnitSeq_{0};   // separates two units loaded at one position
    // Save/restore that context around a nested unit — a module or an EVAL —
    // installing the child prefix. Restores on every exit path, throws included.
    struct EndUnitScope {
        Interpreter& I;
        std::vector<int> key; std::unordered_map<const Stmt*, int> before; const Stmt* cur;
        // atSourcePosition: a module, whose ENDs Rakudo registers where the `use`
        // that loads it is compiled. False for an EVAL, which is not compile
        // time at all: its ENDs register when it RUNS, after every compiled one,
        // so they run before them.
        explicit EndUnitScope(Interpreter& i, bool atSourcePosition = true);
        ~EndUnitScope();
    };
    // where Test writes (TestOutput.cpp)
    struct TestSinks;
    std::shared_ptr<TestSinks> testSinks_;
    void openTestSinks();
    std::ostream& testOut();
    std::ostream& testErr();
    struct TestHold { Interpreter& I; TestHold(Interpreter& i); ~TestHold(); };
    void captureEndScope(Block* b, const std::vector<StmtPtr>* body = nullptr);  // reaching/entering a registered END: remember the scope
    void captureBodyEnds(Callable& c);  // …every END inside a routine body, on the call
    void runEndBody(const EndPhaser& e);   // one END phaser, in the scope it captured
    std::string renderEndError(const RakuError& e);  // one entry of the END-block report
    const Value* envLookup(const std::string& name); // %*ENV<name>, or null
    bool envFlag(const std::string& name); // truthiness of %*ENV<name>
    std::string envStr(const std::string& name); // %*ENV<name> as a string
    std::string exceptionToJson(const Value& ex); // RAKU_EXCEPTIONS_HANDLER=JSON serialization
    void maybeDieOnFail();   // if RAKU_TEST_DIE_ON_FAIL, stop the suite after a real failure

    void emitTest(bool ok, const std::string& desc, const std::string& directive = "",
                  const std::string& extraDiag = "");
    // The subtest frame: banner, nested plan + numbering, and the one ok that
    // reports the verdict upward. `subtest` and `throws-like` both run through it
    // (in Rakudo a throws-like IS a subtest), so the two cannot drift apart.
    bool runSubtestFrame(const std::string& desc, const std::function<void()>& body);

public:
    // DESTROY protocol. Timely destruction is not guaranteed in Raku — DESTROY
    // runs when garbage collection notices the object is unreachable. Here the
    // construction protocol parks every new instance whose class chain declares
    // a DESTROY submethod in this registry; a sweep finds entries the registry
    // alone still owns (use_count == 1 ⇔ the program dropped every reference)
    // and runs their DESTROY chain, child class first. Sweeps run from
    // `$*VM.request-garbage-collection` and at program end — the two moments
    // Rakudo's own test suite relies on.
    void maybeRegisterDestroy(const Value& self);
    void runPendingDestroys();
    // The cycle collector's side of it (Cycle.cpp): whether this is a quiet
    // point — the main thread, no worker live — and an object's DESTROY
    // chain, run as a sweep runs it, for garbage the collector found.
    bool cycleQuiet() const {
        return std::this_thread::get_id() == mainThread_ && liveWorkers_.load(std::memory_order_acquire) == 0;
    }
    void cycleFinalize(const PRef<ObjectData>& od) { runDestroyChain(od); }
    // At program end the process frees everything anyway: a collection there
    // is for the DESTROYs of cyclic garbage alone, so it runs only when some
    // object is waiting for one.
    void cycleCollectAtExit() {
        bool any;
        { std::lock_guard<std::mutex> lk(destroyMu_); any = !destroyReg_.empty(); }
        if (any) cycleCollectNow();
    }
    ~Interpreter();

private:
    void runDestroyChain(const PRef<ObjectData>& od);
    std::vector<PRef<ObjectData>> destroyReg_;
    std::mutex destroyMu_;
    bool inDestroySweep_ = false; // a DESTROY that itself requests GC must not recurse
    // Allocation pressure: registration past this mark triggers a sweep, so a
    // construct-and-drop loop cannot pile up millions of corpses for one giant
    // end-of-program sweep (roles-6e.t spins C1.new for five seconds straight).
    // After each sweep the mark doubles past the surviving live entries, which
    // keeps the O(live) scan amortized-constant per registration.
    size_t destroySweepAt_ = 1024;

    std::unordered_map<std::string, BuiltinFn> builtins_;
    std::vector<std::shared_ptr<Program>> keptPrograms_; // keep EVAL'd ASTs alive
    // The compilation unit currently EXECUTING its top level (mainline, a
    // module load, an EVAL/REPL line) — consulted by the bare-name fallback
    // for Program::declaredTypeNames. Pushed/popped at unit boundaries only —
    // but unit boundaries happen on WORKER threads too: an S/// replacement
    // with a {…} block re-parses through evalString per match, so thirty
    // workers push and pop this one vector at once. The unguarded push_back
    // was the third race behind concurrent-match-scoping.raku's intermittent
    // SIGSEGV (two reallocate, the heap corrupts, an innocent destructor
    // crashes later). Every touch now goes through the accessors below,
    // locked the way keptPrograms_ is, one line up from where the race lived.
    std::vector<const Program*> unitStack_;
    void unitPush(const Program* p) {
        std::unique_lock<std::mutex> kl(sharedMut_, std::defer_lock);
        if (parallelMode_) kl.lock();
        unitStack_.push_back(p);
    }
    void unitPop() {
        std::unique_lock<std::mutex> kl(sharedMut_, std::defer_lock);
        if (parallelMode_) kl.lock();
        unitStack_.pop_back();
    }
    const Program* unitCurrent() {   // innermost executing unit, or null
        std::unique_lock<std::mutex> kl(sharedMut_, std::defer_lock);
        if (parallelMode_) kl.lock();
        return unitStack_.empty() ? nullptr : unitStack_.back();
    }
    bool unitIsOutermost(const Program* p) {   // is p the program mainline?
        std::unique_lock<std::mutex> kl(sharedMut_, std::defer_lock);
        if (parallelMode_) kl.lock();
        return !unitStack_.empty() && unitStack_.front() == p;
    }
    void registerBuiltins();
    // …continued in pieces, each calling the next (split for compile time)
    void registerBuiltinsPart2();
    void registerBuiltinsPart3();
    void registerBuiltinsPart4();
    void registerBuiltinsPart5();

    // asInvocant: we only need this slot to reach INTO the value (an invocant or a
    // subscript base), not to overwrite it — so a read-only attribute is fine
    // (`$obj.ro-attr.inner = v` mutates what ro-attr points at; `$obj.ro-attr = v` still dies).
    Value* lvalue(Expr* e, bool asInvocant = false);
    Value* ourWriteSlot(const std::string& name);   // `@OUR::B = …` on an undeclared B
    Value* lvalueThroughRw(Expr* e);   // lvalue() for a container leaving the routine
    int rwThroughDepth_ = 0;           // recursion guard for lvalueThroughRw's chain walk
    ValueList evalArgs(const std::vector<ExprPtr>& exprs); // spreads `|@a`
    Value evalAssign(Assign* a, bool sink = false);
    Value ampCheckedAssign(Assign* a, bool sink);   // `&f = …` holds a Callable (#301)
    Value evalValueOf(Expr* e); // like eval(), but a bare regex literal is a Regex object (value context)
    Value evalBinary(Binary* b);
    // a `where`'s Code, built once for a declaration scope, or null (staticWhereCode)
    const Value* staticWhereCode(const Param& p, const std::vector<Param>& sig, const std::shared_ptr<Env>& scope);
    bool plainWherePasses(const Callable& c, const Param& p, const Value& arg, ExecContext& tcx);   // callPlainMethod's test of a `where` parameter
    static int whereQuick(const Param& p, const Value& v);   // …and `where * > 0` of a plain Int, without calling it: 1, 0, or -1 (ask the Code)
    static Value binaryFastHandler(Interpreter& I, Expr* e);   // a Binary's compiled fast shape
    static Value unaryNegHandler(Interpreter& I, Expr* e);     // `-$x`'s, on a plain lexical
    bool fusedIntAssign(Binary* b, Value* slot);   // `$x = $a op $b` on Ints, into the slot
    static Value typedTreeHandler(Interpreter& I, Expr* e);    // a Binary's numeric subtree, typed
    bool typedTreeValue(Binary* b, Value& out);    // that subtree's value, or false (nothing evaluated)
    int typedTreeBool(Binary* b);                  // a comparison subtree as a condition: 1/0, or -1
    bool fusedTypedAssign(Binary* b, Value* slot); // `$x = <typed subtree>`, into the slot
    static signed char plainDeclLane(const VarExpr* v, const Expr* rhs);   // `my $x = EXPR` takes a declaration lane: 6, 16 or 0
    template <bool OfType> bool siteMethodCall(MethodCall* mc, const Value& inv, Value& out, ValueList* given = nullptr);   // `$obj.name(…)` by what the site knows of the class (SiteCache.cpp); `given`: a compiled call's arguments
    void siteMethodFill(const MethodCall* mc, const Value& inv, ClassInfo* ci, SiteEntry& e, uint64_t gen);
    friend Value rtSiteMethod(Interpreter& I, MethodCall* site, const Value& inv, ValueList args);   // (a compiled call's site)
    bool siteClassAnswer(MethodCall* mc, const Value& inv, Value& out);   // …its `.defined` and `.isa(T)`
    bool attrReadLane(const VarExpr* ve, ExecContext& tc, Value& out);   // `$!x` / `$.x` read from its slot (SiteCache.cpp)
    // …and as assignment targets, the attribute's slot with lvalue()'s records
    // for the assignment made, or null for lvalue()'s own way (SPEED-PLAN S2)
    Value* selfAttrLvalueLane(const VarExpr* ve, Value& self, bool asInvocant);   // `$!x = V`
    Value* attrLvalueLane(const MethodCall* mc, Value& base);                    // `$obj.name = V`
    Value declCallLane(Assign* a, bool sink);      // …the one for a method call on the right (16): the assignment's value
    static bool packedStoreShape(const Assign* a);   // `@a[$i] = EXPR` may take the packed-store lane
    bool packedElemStore(Assign* a, Value& out);   // …and takes it, when @a is packed (PACKED-ARRAY-PLAN)
    bool quantOpStore(Assign* a, Value& out, bool lane = false);       // `$sh<k> op= v` on one
    void dropNewKeys(Value& h, size_t had);          // a refused store into a typed hash leaves no key behind
    static bool elemStoreShape(const Assign* a);     // `@a[KEY] = EXPR`, `%h{KEY} = EXPR` may take the element-store lane
    bool elemOpLane(Assign* a, Value& out, bool sink);      // `%h{$k} += v`, `@a[$i] //= v`: the same for an OP=
    bool elemStoreLane(Assign* a, Value& out, bool sink);   // …and takes it, when the container and the value are plain
    bool existsLane(struct Index* idx, Value& out);        // `%h{$k}:exists` of a plain Hash
    Value soNotLane(struct Call* c);                       // `so $x`, `not $x`
    static bool hashAssignShape(const struct Assign* a);   // `%h = %g`: hashAssignLane's nodes
    Value* hashAssignLane(struct Assign* a);
    Value* elemLanePlace(Expr* be);                  // the container BASE names there, or null: creates nothing
    void elemStoreHeld(Assign* a, Value&& rhs, const Expr* keyE, Value&& key, Value& out, bool sink);   // …or the full path, with what the lane evaluated
    static bool packedIndexShape(const Index* ix);   // `@a[$i]` / `@a[3]` / `@a[$i + 1]`: the packed lanes' 1-D subscript
    PackedArr* packedWordAt(Index* ix, size_t& at, bool grow = false);   // …the word it names in a still-packed array, or null
    static constexpr long long kPackedGrowGap = 1 << 20;   // how far past its end a store may grow one
    bool packedComputedRead(Index* ix, const Value& base, std::optional<Value>& key, Value& out);   // `@a[$i + 1]` from the words
    Value subscriptKey(Expr* e);   // a subscript's key, evaluated; a Failure throws (detonateFailureKey)
    Value dimKey(Expr* e);         // one dimension of `[;]` / `{;}`: a Whatever of either kind is `*`
    Value curriedSubscript(Index* idx, const Value& inner);   // `*.[2]`: SubscriptCurry.cpp
    Value zenSlice(Value v, bool star);                       // `$x[]`, and `*.[]` when `star`
    bool packedCopy(const Value& rhs, const std::string& keepType, Value& out);   // `my num @c = @b`: the words
    bool packedStep(Unary* u, Value& out);         // `@a[$i]++` on that word (PACKED-ARRAY-PLAN)
    static bool shapedLaneShape(const Index* ix);   // `@m[$i; 2]`: the shaped-array lanes' syntax
    const Value* shapedLeafRow(Index* ix, size_t& at, bool forWrite);   // …the innermost row it names, or null
    bool shapedElemRead(Index* ix, Value& out);    // …and its element, read without the general walk
    bool declLaneRhs(Expr* e, Value& out);         // that EXPR's value, side-effect free, or false
    bool declLaneTernary(Ternary* t, Value& out);
    void immutableCallTarget(MethodCall* mc, const std::string& name, const Value& inv);   // rakudo#1987  // `COND ?? A !! B` the same way (rakudo#1416)
    Value* declLane(Assign* a, int typed = 0);   // the declaration lane: the new slot, or null (`typed`: PadLayout::typed's code)
    static int plainTypedDecl(const VarExpr* v);   // `my Int $x`, nothing more on it: the type's code (PadLayout::typed)
    bool intTypedStore(Assign* a, Value* slot, signed char sv);   // `+=`/`-=`/`*=` into such an Int slot
    int typedStore(Assign* a, Value* slot, int ty, bool sink);   // `=` into such a slot: 0 no, 1 stored, 2 stored by the full path
    int typedStoreValue(Assign* a, Value* slot, int ty, bool sink);       // …once the right side has to be evaluated
    // An assignment's right side, where the full path evaluates it whole: the
    // value a lane already has for it (ExecContext::heldRhs), or its evaluation.
    Value rhsOf(Assign* a) {
        ExecContext& t = tctx();
        if (RAKUPP_UNLIKELY(t.heldRhsFor == a)) { t.heldRhsFor = nullptr; return std::move(t.heldRhs); }
        return eval(a->value.get());
    }
    Value rhsValueOf(Assign* a) {
        ExecContext& t = tctx();
        if (RAKUPP_UNLIKELY(t.heldRhsFor == a)) { t.heldRhsFor = nullptr; return std::move(t.heldRhs); }
        return evalValueOf(a->value.get());
    }
    static bool nativeDeclShape(const VarExpr* v, const Expr* rhs);   // `my int $x = EXPR` takes the native declaration lane
    Value* nativeDeclLane(Assign* a);              // …which answers the new slot, or null before anything ran
    bool typedTreeDecide(Binary* b);               // is it a typed-subtree root (and compiled to one)?
    Value* plainIntStepSlot(VarExpr* ve);           // the slot `$n++` steps in place, or null
    ValueList lazyIndexKeys(Value& iv, long long n);   // a lazy index list, until it leaves the array
    bool typeArgsKnown(const std::string& t, size_t br);   // `Name[…]`: every type between the brackets resolves
    void checkCallArity(Callable& c, const ValueList& args, const std::vector<ExprPtr>* rwArgs,
                        const std::string* writtenName);    // a written call's positionals against the signature
    static void refuseUnknownNamed(const std::vector<Param>* params, const ValueList& as);   // "Unexpected named argument"
    Value* plainIntStepTarget(Expr* e);             // …`@a[$i]++` / `%h{$k}++` / `$!n++`'s, or null
    // The Env a call's own frame hangs from: the callable's `state` frame, made
    // on its first call — or, for a body that can reach none (decideStateFrame,
    // a deep scan), the closure itself. stateEnvOf is then what `state`,
    // `once` and a flip-flop write to: that frame, or null.
    const std::shared_ptr<Env>& stateFrameOf(Callable& c) {
        signed char v = c.ci().stateFrameNeed;
        if (v < 0) v = decideStateFrame(c);
        if (!v) return c.closure ? c.closure : global_;
        std::call_once(c.state.init, [&] {
            c.state.env = makeSlabShared<Env>();
            c.state.env->parent = c.closure ? c.closure : global_;
            c.state.env->stateFrame = true;
        });
        return c.state.env;
    }
    static Env* stateEnvOf(const Callable& c) { return c.ci().stateFrameNeed == 1 ? c.state.env.get() : nullptr; }
    signed char decideStateFrame(Callable& c);
    // `try`/`do`/`quietly { … }` without the call (InterpreterCalls.cpp decides,
    // once per node, whether nothing in the body needs one; InterpreterCore.cpp
    // runs it)
    bool runsInPlace(BlockExpr* be);
    Value runBlockInPlace(BlockExpr* be);
    // `EXPR xx N` — `item` is re-evaluated once per copy (it is a THUNK), so the
    // two operands arrive as AST nodes; `Rxx` hands them over the other way round.
    Value xxRepeat(Expr* item, Expr* count);
    // `&&` / `||` / `//` / `andthen` … — one side may not run at all, so they take
    // AST nodes; the `R` metaop reuses this with the two swapped.
    Value shortCircuitOp(const std::string& op, Expr* lhs, Expr* rhs);
    // apply a binary operator by name, resolving a user `sub infix:<op>` when the
    // operator isn't built-in (so meta-operators work over custom operators).
    Value applyBinOp(const std::string& op, const Value& l, const Value& r);
public:
    // the same dispatch, reachable from the free applyArith (which has no `this`)
    Value applyBinOpPublic(const std::string& op, const Value& l, const Value& r) {
        return applyBinOp(op, l, r);
    }
    Value applyReducePublic(std::string op, ValueList& items) { return applyReduce(std::move(op), items); }
private:
    // `$x does R` (in-place) / `$x but R` (copy) — mix role(s) or an attribute Pair
    // into a value, producing an object that also does R.
    // `presets`: the attribute values `but R(value)` / `but R(:a(1))` supplies,
    // set on a mixed-into object BEFORE the role's BUILD and TWEAK run
    Value mixinValue(Value base, const Value& rhs, bool copy, bool rhsIsLiteralList = true,
                     const std::vector<std::pair<std::string, Value>>* presets = nullptr,
                     bool enumAsRole = false, bool mark = false);
    // …an exception on its way out, marked as what it died in (X::Await::Died,
    // X::React::Died, X::HyperRace::Died): a copy, whose class stays out of
    // classes_ once other threads may be reading it, until something asks the
    // exception about its type (listMark, from methodCall)
    Value markDied(const Value& ex, const char* role) { return mixinValue(ex, Value::typeObj(role), true, true, nullptr, false, true); }
    std::atomic<bool> unlistedMarks_{false};
    std::mutex markMu_;
    void listMark(const Value& ex, const std::string& m);
    Value evalUnary(Unary* u);
    Value postfixI(Value v); // postfix:<i> — multiply by the imaginary unit
public:
    // [op] reduce semantics — public because rtReduce, the entry compiled
    // binaries link, folds through this same implementation (one reduce)
    Value applyReduce(std::string op, ValueList& items);
    // `@a <<+=>> 2` / `($t, $y) »+=« (a, b)` — ONE implementation of hyper
    // compound assignment for the member operator ladders (applyBinOp,
    // evalBinary); the free applyArith ladder shares the predicate and keeps
    // a value-only fold (no Interpreter in reach there). lhsExpr, when the
    // caller has the AST, enables the parenthesised-list write-back.
    static bool isHyperCompoundAssign(const std::string& inner, const Value& l);
    // strictL/strictR — the pointing of the hyper markers (a strict side pins
    // its length): »op=« with unequal lengths throws X::HyperOp::NonDWIM as
    // Rakudo's does, «op=« touches only the first RHS-length elements, and
    // »op=» cycles the RHS (the dwimmy default).
    Value hyperCompoundAssign(const std::string& inner, const Value& l, const Value& r,
                              Expr* lhsExpr, bool strictL, bool strictR);
    // Z / X and their Z<op> / X<op> metaop forms — ONE implementation (one-level
    // element model, lazy-side materialisation, the endless-Z lazy view, and the
    // Z=> / Z, emit rules). Public: the free applyArith ladder reaches it
    // through g_cbInterp, the member ladders call it directly.
    Value zxOp(const std::string& op, Value l, Value r);
    Value zxOpPublic(const std::string& op, Value l, Value r) { return zxOp(op, std::move(l), std::move(r)); }
    // The `.can`/`.^lookup` existence probe — call the method with no args and
    // watch for X::Method::NotFound. One unsafe-names list, one probe dance
    // (it lived as two verbatim copies that had already drifted on guards).
    // Answers: 0 = not probeable (side-effectful name), 1 = found, -1 = not found.
    int probeMethodExists(const Value& inv, const std::string& mn, const char* ioProbePath);
    // …and the value it probes a built-in TYPE object on (`Set.^find_method`):
    // an empty instance of the type, or the type object itself when none is safe.
    Value probeSentinel(const std::string& type);
    int tabledTypeHasMethod(const std::string& tn, const std::string& mn);   // (.can on a Promise, a role …)
    bool isSubsetHow(const Value& v);   // Metamodel::SubsetHOW, a metaclass made from it, or a subset's .HOW
    Value subsetRefinee(const std::string& subset, bool refinement);   // `.^refinee` / `.^refinement`
    Value subsetNewType(const Value& how, const ValueList& args);      // `Metamodel::SubsetHOW.new_type`
    void applySubsetTraits(const struct SubsetDecl& sd, const Value& self, Value* tm);   // `subset S is t`
    Value subsetsHow(const std::string& subset);                       // a subset's own .HOW
    // A bare regex literal as a value, through RegexLit::closedPat (skips the
    // splice copy, the $/@ scans and the obsolete-check memo probe once the
    // node has published its closed pattern).
    Value regexLitValue(RegexLit* rl);
    // The default constructor's attribute walk — providedArgs during the walk,
    // defaults in the declaring scope with `self` bound, sigil twins, native
    // seeds, container traits, the trailing public/`is built` binding. ONE
    // walk; the boxed-builtin constructors used stripped copies.
    void runAttrDefaults(const PRef<ObjectData>& od,
                         const std::shared_ptr<ClassInfo>& ci, ValueList& args);
    struct AttrBuild;   // …and the same walk for a construction whose BUILD/TWEAK chain follows (Construct.h)
    friend struct AttrBuild;
    // $*TOLERANCE (dynamic, then lexical), default 1e-15 — Complex→Real coercions
    static double toleranceDyn();
    static long long tzOffsetDyn(); // $*TZ resolution: user dynamic, else system offset
    double initInstant_ = 0; // process start time ($*INIT-INSTANT)
    // $*INIT-INSTANT is ONE Instant read many times, and an Instant is a
    // reference type — so every read has to hand back the SAME identity token,
    // or `$*INIT-INSTANT === $*INIT-INSTANT` would be False. Both reader sites
    // go through here.
    std::shared_ptr<void> initInstantId_ = identityToken();
    Value initInstantVal() {
        Value v = Value::number(initInstant_);
        v.hashKind = "Instant";
        v.extM() = initInstantId_;
        return v;
    }
    Value defaultScheduler_; // the ONE $*SCHEDULER (copies share .hash(), so attr writes persist)
    void bindAtParam(const Param& p, Value& v, bool lax = false);   // an `@` parameter's argument, as the binder binds it
    [[noreturn]] void refuseNotPositional(const Param& p, const Value& v);   // bindParams' refusal (InterpreterBinding.cpp)
    [[noreturn]] void refuseNotAssociative(const Param& p, const Value& v);  // …a `%` parameter's
    bool notPositionalArg(const Value& v);     // what an `@` parameter refuses
    bool notAssociativeArg(const Value& v);    // …and a `%` one
    std::string podRaku(const Value& v);   // a Pod block's `.raku`: its constructor (MethodCallEntry.cpp)
    [[noreturn]] void refuseNotCallable(const Param& p, const Value& v);     // …and its `&` and `Int %h` ones (the same)
    bool notCallableArg(const Value& v);
    void refuseUntypedHash(const Param& p, const Value& v);   // `Int %h` given an untyped hash
    void toSchedulerUncaught(const RakuError& e);   // a tapper's error on an interval's or a Channel's value
private:
    // `$obj!meth` is legal only lexically inside the declaring class; throws otherwise.
    void requirePrivateCallScope(const std::string& name);
    Value evalCall(Call* c);
    Value dotAmpCurry(Call* c);   // `*.uc.&{ … }`: a `.&` on a written star curries (InterpreterBinding.cpp)
    void refuseWhateverNumeric(const std::string& op);   // `$w + 1` with `$w = *`: no Numeric (…)
    Value evalTempLet(Call* c); // temp/let: snapshot BEFORE arg evaluation
    Value evalIndex(Index* idx);
    // Concrete index tuples for a multi-dimensional subscript — shared by the
    // read path (evalIndex) and the write path (evalAssignInner).
    std::vector<ValueList> expandDimTuples(const Value& root, const ValueList& keys);
    ValueList dimKeysAt(const Value& dv, long long n); // the indices a Range/list dim selects at an n-element level
    Value whateverPos(const Value& code, long long n); // a WhateverCode index against a length: elems once per star
    // Does a `{…}` subscript name MANY keys? See the definition in InterpreterOperators.cpp.
    static bool keySubscriptIsSlice(const Expr* ixExpr, const Value& iv);
    Value evalInterp(InterpStr* s);

    Value makeClosure(BlockExpr* be);
    // bindParams for a routine's own signature, and the routine's own `$_` (InterpreterCore.cpp)
    void bindRoutineParams(const Callable& c, ValueList& args, std::shared_ptr<Env>& env,
                           bool methodCtx, bool blockParams, bool whereVerified);
    void bindParams(const std::vector<Param>& params, ValueList& args, std::shared_ptr<Env>& env,
                    bool methodCtx = false, // methods have an implicit *%_ (extra nameds ignored)
                    // A BLOCK's untyped parameter is Mu-constrained; a Routine's
                    // is Any-constrained, so only a routine refuses Mu. Rakudo:
                    // `sub f($x) {…}; f(Mu)` dies, `(-> $x {…})(Mu)` does not.
                    bool blockParams = false,
                    // Set only by the multi dispatcher: scoreCandidate already
                    // evaluated every `where` on this candidate against the same
                    // values, so re-running them here would fire side effects
                    // twice and double the constraint's cost on the hot path.
                    bool whereVerified = false);
};

// helpers
Value listToArray(const ValueList& items);
Value applyArith(const std::string& op, const Value& l, const Value& r); // binary op dispatch (also used by codegen)
#if RAKUPP_HAS_INT128
bool smallRatLane(char c, const Value& l, const Value& r, Value& out);   // Value.cpp: `+ - * /` over small Rats and Ints
#endif
void pushLoopValue(ValueList& out, const Value& v);   // a 6.e `next`/`last` payload into a loop's values
Value attrTypeValue(const ClassAttr& a);              // an Attribute's .type (Positional[T], Array[T], …)

// Compiled code's half of user-defined operator overloading — see the long note
// on the definitions in Interpreter.cpp. The emitter reaches for these only when
// the program declares the routine, so a program that overloads nothing emits
// exactly what it emitted before.
Value rtUserInfix(Value (*fn)(ValueList), const char* op, const Value& l, const Value& r);
bool  rtUserInfixInto(Value (*fn)(ValueList), Value& lhs, const Value& r);
bool  rtUserPrefix(Value (*fn)(ValueList), const Value& v, Value& out);
// …and every other binding the emitter can name (Interpreter.cpp): a plain
// top-level sub's function, or the Value of a lexical one or a module's export
Value rtUserInfixPlain(Value (*fn)(ValueList), const char* op, const Value& l, const Value& r);
void  rtUserInfixPlainInto(Value (*fn)(ValueList), const char* op, Value& lhs, const Value& r);
Value rtValueInfix(Interpreter& I, const Value& f, const char* op, const Value& l, const Value& r);
void  rtValueInfixInto(Interpreter& I, const Value& f, const char* op, Value& lhs, const Value& r);
bool  rtValuePrefix(Interpreter& I, const Value& f, const Value& v, Value& out);

// -O fast-path binary ops for native codegen: inline the small-int (non-bignum)
// case as native int64, else fall back to the general applyArith. Semantics are
// identical — this only skips the string dispatch + boxing on the hot Int path.
inline bool rtBothInt(const Value& l, const Value& r) { return l.t == VT::Int && r.t == VT::Int && !l.big() && !r.big(); }
// …and the Num lane beside it: a Num, with a Num or a machine Int on the other
// side, neither carrying a tag (an Instant, a Duration or a NumStr is a tagged
// number and keeps the general path). What these answer is applyArithGeneral's
// double arm, operator for operator — which reads a native's value as it reads
// any other, so a native width does not matter here; rtNativeArith tags the
// result. Without them every Num `*` and `<` walked a page of tests first.
inline bool rtNumOperand(const Value& v, double& d) {
    if (!v.hashKind.empty()) return false;
    if (v.t == VT::Num) { d = v.n; return true; }
    if (v.t == VT::Int && !v.big()) { d = (double)v.i; return true; }
    return false;
}
inline bool rtNumPair(const Value& l, const Value& r, double& a, double& b) {
    return (l.t == VT::Num || r.t == VT::Num) && rtNumOperand(l, a) && rtNumOperand(r, b);
}
// -O int lanes (Codegen pass 3): may this box be read as / stored into a raw int64?
// A store additionally requires no enum identity (writing .i under an enumName
// would leave the stale name as the value's stringification).
inline bool rtIntBox(const Value& v)  { return v.t == VT::Int && !v.big(); }
// …and may its int64 be handed on as the whole value (`$t = $x`, a copy): its
// number is all it is. An allomorph (`<5>`, IntStr) and an enum (`b`) are an
// Int with a tag, which a copy keeps and arithmetic drops.
inline bool rtIntCopy(const Value& v) { return rtIntBox(v) && v.hashKind.empty() && v.enumName().empty(); }
// --exe `is rw` params: bind a reference into the (caller-visible) ValueList slot.
inline Value& rtPosRef(ValueList& a, size_t i) {   // positional `i`, past any named argument
    for (Value& v : a) if (!(v.t == VT::Pair && v.namedArg) && i-- == 0) return v;
    a.resize(a.size() + i + 1);
    return a.back();
}
bool rtNativeIntOp(const std::string& op, long long a, long long b, long long& out);   // see nativeIntArith
bool rtHintsOn();                        // --hints / RAKUPP_HINTS
void rtHint(const char* kind, const std::string& msg);   // a performance hint on stderr, once per line and kind
void rtHintsReset();                     // forget what was said (the REPL, per input)
// --exe natives (Interpreter.cpp "natives for the compiling backends")
Value rtNativeValue(const Value& v, const std::string& type, const std::string& name, bool srcNative);
Value rtNativeValueLike(const Value& slot, const Value& v, const std::string& name, bool srcNative);
Value rtNativeArithSlow(const char* op, const Value& l, const Value& r);   // rtNativeArith, below, in full
Value rtNativeNeg(const Value& v);
void nativeAssignCheck(const Value& v, int bits, bool isFloat, const std::string& what, bool sign);
// A native container is a lane slot only at full width: `int` is an int64 the
// lane may hold (it bails on overflow to the boxed code, which wraps), but a
// sized one (`int8`, `uint`) must wrap at its own width on every store.
// (…nor a tagged one: an allomorph `<007>` written through `.i` kept its "007")
inline bool rtIntSlot(const Value& v) {
    return v.t == VT::Int && !v.big() && v.enumName().empty() && v.hashKind.empty() &&
           (!v.natBits() || (v.natBits() == 64 && v.natSigned && !v.natFloat));
}
// -O unboxed LOOP lanes (UNBOX-PLAN.md): the same question for a float slot.
// `natFloat` is excluded because a num32 container truncates on assignment and a
// lane writes `.n` directly; `enumName` for the reason rtIntSlot excludes it.
// Deliberately NOT accepting an Int here: a lane never changes a variable's
// runtime type, so a slot the lane holds as a double must already BE a Num.
inline bool rtNumSlot(const Value& v) {
    return v.t == VT::Num && (!v.natFloat || v.natBits() == 64) && v.enumName().empty() && v.hashKind.empty();   // num, not num32
}
// …and a string slot: a plain Str (no Blob/Buf or other tag, no enum, no
// native width), which a lane holds as a std::string and writes back into `.s`.
inline bool rtStrSlot(const Value& v) {
    return v.t == VT::Str && !v.x_ && v.pk_ == PK::None && !v.natBits() && !v.natSigned && !v.natFloat &&
           !v.b && !v.isList && !v.objKeyed && !v.namedArg && v.enumName().empty() && v.enumType().empty() &&
           v.hashKind.empty();
}
// A Str lane's `~` and `~=`: what the interpreter answers for two plain Strs.
// `~` is NFC(l ~ r), and text that is all ASCII joins to itself; `~=` appends
// an ASCII right side in place and renormalizes the rest where they meet.
inline bool rtAsciiOnly(const std::string& s) {
    for (unsigned char c : s) if (c >= 0x80) return false;
    return true;
}
inline std::string rtLaneCat(const std::string& l, const std::string& r) {
    std::string out;
    out.reserve(l.size() + r.size());
    out += l;
    if (rtAsciiOnly(l) && rtAsciiOnly(r)) { out += r; return out; }
    nfcAppend(out, r);
    return out;
}
inline void rtLaneAppend(std::string& d, const std::string& r) {
    if (rtAsciiOnly(r)) d += r;
    else nfcAppend(d, r);
}
// Non-`-O` codegen emits every value-position operator as `applyArith("+", …)`,
// and the parameter is a std::string — so a one- or two-character literal was
// built into a temporary on every one of fib's 1.6M calls before the dispatcher
// could look at its first byte. This overload takes the literal as it is and
// answers the small-Int case that the string version answers first anyway;
// everything it does not recognise falls through to that same function, so the
// result is identical either way. `op` is a literal at every call site, so the
// switch folds to a single comparison. This is plumbing, not speculation — it
// is on in every mode, like the `rtLtB` condition lane and the cached builtin
// pointers (DISPATCH.md); what `-O` adds on top is emitting `rtAdd` directly.
// The general path's double arm for a one- or two-character op over two
// doubles; false for any other op, and for the cases that arm hands on (a zero
// divisor, which is a Failure; an underflowing `**`).
inline bool rtNumArith(const char* op, double a, double b, Value& out) {
    const char c0 = op[0], c1 = c0 ? op[1] : '\0';
    if (c1 && op[2]) return false;
    switch (c0) {
        case '+': if (c1) return false; out = Value::number(a + b); return true;
        case '-': if (c1) return false; out = Value::number(a - b); return true;
        case '*':
            if (!c1) { out = Value::number(a * b); return true; }
            if (c1 == '*') {
                double res = std::pow(a, b);
                if (res == 0 && a != 0 && !std::isnan(a) && std::isfinite(b)) return false;
                out = Value::number(res);
                return true;
            }
            return false;
        case '/': if (c1 || b == 0.0) return false; out = Value::number(a / b); return true;
        case '<': if (c1 && c1 != '=') return false; out = Value::boolean(c1 ? a <= b : a < b); return true;
        case '>': if (c1 && c1 != '=') return false; out = Value::boolean(c1 ? a >= b : a > b); return true;
        case '=': if (c1 != '=') return false; out = Value::boolean(a == b); return true;
        case '!': if (c1 != '=') return false; out = Value::boolean(a != b); return true;
        default: return false;
    }
}
// `+&` `+|` `+^` `+<` `+>` (c1 is the second character) over two machine Ints:
// what the general path's bitwise arms answer. False for a shift they hand on —
// a negative count, which shifts the other way, or a result past int64.
inline bool rtIntBitOp(char c1, long long a, long long b, long long& z) {
    switch (c1) {
        case '&': z = a & b; return true;
        case '|': z = a | b; return true;
        case '^': z = a ^ b; return true;
        case '<':
            if (b < 0 || b >= 62 || a <= -(1LL << (62 - b)) || a >= (1LL << (62 - b))) return false;
            z = (long long)((unsigned long long)a << b);
            return true;
        case '>':
            if (b < 0) return false;
            z = b >= 63 ? (a < 0 ? -1 : 0) : (a >> b);
            return true;
        default: return false;
    }
}
// `div` `mod` `gcd` `lcm` (by their first two characters) over two machine
// Ints: what the general path's Int arms answer — `div` floors, `mod` takes
// the divisor's sign — and false for what they hand on: a zero divisor (a
// Failure), and an answer past int64 (`-2**63 div -1`, `-2**63 gcd 0`).
inline bool rtIntWordOp(char c0, char c1, long long a, long long b, long long& z) {
    if (c0 == 'd' || (c0 == 'm' && c1 == 'o')) {
        if (b == 0) return false;
        if (b == -1) {   // (-2**63 % -1 is undefined in C++)
            if (c0 == 'm') { z = 0; return true; }
            if (a == LLONG_MIN) return false;
            z = -a; return true;
        }
        const long long q = a / b, m = a % b;
        if (c0 == 'd') z = m && ((a < 0) != (b < 0)) ? q - 1 : q;
        else z = m && ((m < 0) != (b < 0)) ? m + b : m;
        return true;
    }
    if (c0 != 'g' && c0 != 'l') return false;
    const unsigned long long x = rakupp::magU(a), y = rakupp::magU(b);
    unsigned long long g = x, h = y;
    while (h) { const unsigned long long t = g % h; g = h; h = t; }
    if (c0 == 'g') {
        if (g > (unsigned long long)LLONG_MAX) return false;
        z = (long long)g; return true;
    }
    if (!x || !y) { z = 0; return true; }
    const unsigned long long q = x / g;
    if (q > (unsigned long long)LLONG_MAX / y) return false;
    z = (long long)(q * y);
    return true;
}
Value applyArithLit(const char* op, const Value& l, const Value& r);   // its general case (InterpreterCore.cpp)
inline Value applyArith(const char* op, const Value& l, const Value& r) {
    if (rtBothInt(l, r) && op[0] != '\0') {
        long long a = l.i, b = r.i, z;
        if (op[1] == '\0') {
            switch (op[0]) {
                case '+': if (!rakupp::add_ovf(a, b, &z)) return Value::integer(z); break;
                case '-': if (!rakupp::sub_ovf(a, b, &z)) return Value::integer(z); break;
                case '*': if (!rakupp::mul_ovf(a, b, &z)) return Value::integer(z); break;
                case '<': return Value::boolean(a < b);
                case '>': return Value::boolean(a > b);
                default: break;
            }
        }
        else if (op[0] == '+' && op[2] == '\0' && rtIntBitOp(op[1], a, b, z)) return Value::integer(z);
    }
    // (a Num goes on to the string form, whose Num arm answers it: inlined at
    // every call site, a second arm here cost the Int-and-Str code its size)
    return applyArithLit(op, l, r);
}
// A NATIVE operation (codegen: Ast.h nativeNumericStatic). Its common cases
// inline — `+ - *` over two plain Ints, wrapping at 64 bits as rtNativeIntOp
// does, and the Num lane — tagged as rtNativeArithSlow tags them; every other
// case is that function. Each op had gone through a std::string built from the
// literal and a chain of compares, on every evaluation.
inline Value rtNativeArith(const char* op, const Value& l, const Value& r) {
    if (op[0] != '\0' && op[1] == '\0') {
        if (l.t == VT::Int && r.t == VT::Int && !l.big() && !r.big() && l.hashKind.empty() && r.hashKind.empty() &&
            l.enumName().empty() && r.enumName().empty()) {
            const unsigned long long a = (unsigned long long)l.i, b = (unsigned long long)r.i;
            long long x;
            switch (op[0]) {
                case '+': x = (long long)(a + b); break;
                case '-': x = (long long)(a - b); break;
                case '*': x = (long long)(a * b); break;
                default: return rtNativeArithSlow(op, l, r);
            }
            Value out = Value::integer(x); out.setNatBits(64); out.natSigned = true;
            return out;
        }
        double a, b;
        if (Value res; rtNumPair(l, r, a, b) && rtNumArith(op, a, b, res)) {
            if (res.t == VT::Num) { res.setNatBits(64); res.natFloat = true; }
            return res;
        }
    }
    return rtNativeArithSlow(op, l, r);
}
// …and its `+ - * /`, for a codegen site that knows the operator: the same
// answers, without rtNativeArith's dispatch on the operator's text — which
// left it and rtNumArith out of line, so a `num` sub's `$a * $b + 1e0` cost
// three times its untyped twin's rtMul and rtAdd.
inline bool rtNativeIntPair(const Value& l, const Value& r) {
    return l.t == VT::Int && r.t == VT::Int && !l.big() && !r.big() && l.hashKind.empty() && r.hashKind.empty() &&
           l.enumName().empty() && r.enumName().empty();
}
inline Value rtNativeIntOf(unsigned long long x) {   // an int's 64 bits, wrapped
    Value out = Value::integer((long long)x); out.setNatBits(64); out.natSigned = true;
    return out;
}
inline Value rtNativeNumOf(double d) { Value out = Value::number(d); out.setNatBits(64); out.natFloat = true; return out; }
inline Value rtNativeAdd(const Value& l, const Value& r) {
    double a, b;
    if (rtNativeIntPair(l, r)) return rtNativeIntOf((unsigned long long)l.i + (unsigned long long)r.i);
    if (rtNumPair(l, r, a, b)) return rtNativeNumOf(a + b);
    return rtNativeArithSlow("+", l, r);
}
inline Value rtNativeSub(const Value& l, const Value& r) {
    double a, b;
    if (rtNativeIntPair(l, r)) return rtNativeIntOf((unsigned long long)l.i - (unsigned long long)r.i);
    if (rtNumPair(l, r, a, b)) return rtNativeNumOf(a - b);
    return rtNativeArithSlow("-", l, r);
}
inline Value rtNativeMul(const Value& l, const Value& r) {
    double a, b;
    if (rtNativeIntPair(l, r)) return rtNativeIntOf((unsigned long long)l.i * (unsigned long long)r.i);
    if (rtNumPair(l, r, a, b)) return rtNativeNumOf(a * b);
    return rtNativeArithSlow("*", l, r);
}
inline Value rtNativeDiv(const Value& l, const Value& r) {   // (two ints, or a zero divisor: the slow path's)
    double a, b;
    if (!rtNativeIntPair(l, r) && rtNumPair(l, r, a, b) && b != 0.0) return rtNativeNumOf(a / b);
    return rtNativeArithSlow("/", l, r);
}
// `%` and `div` on two ints, floored as rtNativeIntOp has them (`int.min div -1`
// wraps); a zero divisor, and anything not two ints, is the general path's
inline Value rtNativeMod(const Value& l, const Value& r) {
    if (rtNativeIntPair(l, r) && r.i != 0) {
        if (r.i == -1) return rtNativeIntOf(0);
        long long m = l.i % r.i;
        if (m != 0 && ((m < 0) != (r.i < 0))) m += r.i;
        return rtNativeIntOf((unsigned long long)m);
    }
    return rtNativeArith("%", l, r);
}
inline Value rtNativeIntDiv(const Value& l, const Value& r) {
    if (rtNativeIntPair(l, r) && r.i != 0) {
        if (r.i == -1) return rtNativeIntOf(0ULL - (unsigned long long)l.i);
        long long q = l.i / r.i;
        if ((l.i % r.i != 0) && ((l.i < 0) != (r.i < 0))) q--;
        return rtNativeIntOf((unsigned long long)q);
    }
    return rtNativeArithSlow("div", l, r);
}
// The store into a native (codegen): a plain Num into a `num`, or a plain
// machine Int into an `int`, changes only the tags — wrapNative's own fast arms,
// after nativeAssignCheck has nothing to say about either. Anything else takes
// rtNativeValue / rtNativeValueLike, which built two std::strings per store.
RAKUPP_ALWAYS_INLINE bool rtNativeStoreFast(Value& v, bool isFloat) {
    if (v.x_ || v.p_ || !v.enumName().empty() || !v.enumType().empty() || !v.hashKind.empty()) return false;
    if (isFloat ? v.t != VT::Num : v.t != VT::Int) return false;
    v.readonly = v.immutableBind = v.itemized = v.namedArg = v.pairValRO = false;
    v.isList = v.objKeyed = false;
    v.setNatBits(64); v.natFloat = isFloat; v.natSigned = !isFloat;
    return true;
}
// `kind` is the declared type's, decided where the code was generated: 1 a
// full-width float (`num`, `num64`), 2 a full-width int (`int`, `int64`), 0
// anything else. Comparing the type's name instead was two strcmp calls a store
// (out of line, as this was): half the time of a `num` sub's loop.
// …and a native num into a full-width `int`, which converts as wrapNative has
// it (toInt: toward zero, saturating, NaN 0). Only a NATIVE num converts: a
// boxed one is refused (nativeRefusesKind), and takes the general path.
RAKUPP_ALWAYS_INLINE bool rtNativeNumToIntFast(Value& v) {
    if (v.t != VT::Num || !v.natBits() || !v.natFloat || v.x_ || v.p_ || !v.enumName().empty() ||
        !v.enumType().empty() || !v.hashKind.empty())
        return false;
    v = rtNativeIntOf((unsigned long long)v.toInt());
    return true;
}
RAKUPP_ALWAYS_INLINE Value rtNativeStoreK(Value v, int kind, const char* type, const char* name, bool srcNative) {
    if (kind && rtNativeStoreFast(v, kind == 1)) return v;
    if (kind == 2 && rtNativeNumToIntFast(v)) return v;
    return rtNativeValue(v, type, name, srcNative);
}
RAKUPP_ALWAYS_INLINE Value rtNativeStoreLike(const Value& slot, Value v, const char* name, bool srcNative) {
    if (!slot.natBits()) return v;   // not (or no longer) a native container
    if (slot.natBits() == 64 && (slot.natFloat || slot.natSigned) && rtNativeStoreFast(v, slot.natFloat)) return v;
    if (slot.natBits() == 64 && slot.natSigned && !slot.natFloat && rtNativeNumToIntFast(v)) return v;
    return rtNativeValueLike(slot, v, name, srcNative);
}

// `$x *= $y` where the destination IS the left operand. `dst = applyArith("*",
// dst, dst)`-shaped code reads the accumulator, copies it into the operator,
// builds a whole new magnitude, and copies that back into the box — three
// O(limbs) passes around one O(limbs) multiply. When the box provably owns its
// magnitude alone, the multiply can write over it instead. Returns true when it
// did; false leaves `dst` untouched for the general path.
bool rtMulAssignBig(Value& dst, const Value& r);
// The in-place half on its own: true when it multiplied over the destination,
// false when it did nothing at all. A caller that must hold a lock across the
// write uses this rather than the whole thing below, so the general path keeps
// its lock discipline — and the in-place arm itself needs no lock, because
// rtMulAssignBig refuses exactly while worker threads are live.
inline bool applyArithIntoTry(const char* op, Value& dst, const Value& r) {
    return op[0] == '*' && op[1] == '\0' && dst.t == VT::Int && dst.x_ &&
           r.t == VT::Int && !r.big() && rtMulAssignBig(dst, r);
}
// The compound-assign form of applyArith: same result as `dst = applyArith(op,
// dst, r)`, and that is exactly what it falls back to. Returns the destination,
// so it drops into the value position the assignment expression held.
// (an undefined destination starts from the operator's neutral value)
bool opNeutral(const std::string& op, Value& out);   // (InterpreterOperators.cpp)
void rtOpStart(const char* op, Value& dst);
inline bool rtOpUnset(const Value& v) { return v.t == VT::Any || v.t == VT::Nil || v.t == VT::Type; }
// …and for an operator that takes its left side whole, `$x = rtMod($x, v)`
inline Value& rtOpLeft(Value& dst, const char* op) { if (RAKUPP_UNLIKELY(rtOpUnset(dst))) rtOpStart(op, dst); return dst; }
inline Value& applyArithInto(const char* op, Value& dst, const Value& r) {
    if (applyArithIntoTry(op, dst, r)) return dst;
    if (RAKUPP_UNLIKELY(rtOpUnset(dst))) { Value n = dst; rtOpStart(op, n); return dst = applyArith(op, n, r); }
    dst = applyArith(op, dst, r);
    return dst;
}
inline Value& applyArithInto(const std::string& op, Value& dst, const Value& r) { return applyArithInto(op.c_str(), dst, r); }
inline Value rtAdd(const Value& l, const Value& r) { long long z; double a, b; if (rtBothInt(l, r) && !rakupp::add_ovf(l.i, r.i, &z)) return Value::integer(z); if (rtNumPair(l, r, a, b)) return Value::number(a + b); return applyArith("+", l, r); }
inline Value rtSub(const Value& l, const Value& r) { long long z; double a, b; if (rtBothInt(l, r) && !rakupp::sub_ovf(l.i, r.i, &z)) return Value::integer(z); if (rtNumPair(l, r, a, b)) return Value::number(a - b); return applyArith("-", l, r); }
inline Value rtMul(const Value& l, const Value& r) { long long z; double a, b; if (rtBothInt(l, r) && !rakupp::mul_ovf(l.i, r.i, &z)) return Value::integer(z); if (rtNumPair(l, r, a, b)) return Value::number(a * b); return applyArith("*", l, r); }
// prefix `-`: Interpreter::prefixNumeric's machine-Int and Num arms inline, and
// everything else through prefixNumeric itself. It was emitted as `0 - $x`, the
// string-keyed dispatcher on a mixed pair the Num lane never sees — and that
// answered +0 for `-$x` on 0e0, where the interpreter and Rakudo answer -0.
Value rtNegSlow(Interpreter& I, const Value& v);
Value rtFailureFor(Interpreter& I, ValueList& a);             // the Failure `fail` returns (BuiltinsRegister.cpp)
// (`fatal`: the `fail` is written inside a compiled `try`, whose scope is under `use fatal`)
[[noreturn]] Value rtFailRoutine(Interpreter& I, ValueList a, bool fatal = false); // `fail` in a compiled routine
[[noreturn]] Value rtFailFrom(Interpreter& I, ValueList a, uint64_t id, const std::shared_ptr<bool>& live,
                              bool fatal = false);   // …in a block of one
[[noreturn]] Value rtFailAt(Interpreter& I, ValueList a, uint64_t id, const Env* env,
                            bool fatal = false);     // …in a block of a module routine
[[noreturn]] void rtReturnAt(Interpreter& I, Value v, uint64_t id, const Env* env);   // …and its `return`
// A call written inside a compiled `try` that hands back a Failure throws it,
// as the interpreter's `use fatal` call site does (not in a boolean or
// definedness context: the parser's fatalExempt, which the codegen reads)
void rtFatalFailure(Interpreter& I, const Value& v);
void markFailureHandled(const Value& v);   // (InterpreterOperators.cpp)
template <class T> inline T&& rtFatalCall(Interpreter&, T&& v) { return std::forward<T>(v); }
inline Value rtFatalCall(Interpreter& I, Value v) {
    if (RAKUPP_UNLIKELY(v.t == VT::Hash && v.hashKind == "Failure")) rtFatalFailure(I, v);
    return v;
}
inline Value rtNeg(Interpreter& I, const Value& v) {
    if (v.hashKind.empty()) {
        if (v.t == VT::Num) return Value::number(-v.n);
        if (v.t == VT::Int && !v.big() && v.i != LLONG_MIN) return Value::integer(-v.i);
    }
    return rtNegSlow(I, v);
}
Value rtPlus(Interpreter& I, const Value& v);   // prefix `+`, the same way (Interpreter.cpp)
// `/` has no Int case (two Ints make a Rat); a zero divisor is the general path's Failure
inline Value rtSlash(const Value& l, const Value& r) { double a, b; if (rtNumPair(l, r, a, b) && b != 0.0) return Value::number(a / b); return applyArith("/", l, r); }
inline Value rtLt(const Value& l, const Value& r) { double a, b; if (rtBothInt(l, r)) return Value::boolean(l.i <  r.i); if (rtNumPair(l, r, a, b)) return Value::boolean(a <  b); return applyArith("<",  l, r); }
inline Value rtLe(const Value& l, const Value& r) { double a, b; if (rtBothInt(l, r)) return Value::boolean(l.i <= r.i); if (rtNumPair(l, r, a, b)) return Value::boolean(a <= b); return applyArith("<=", l, r); }
inline Value rtGt(const Value& l, const Value& r) { double a, b; if (rtBothInt(l, r)) return Value::boolean(l.i >  r.i); if (rtNumPair(l, r, a, b)) return Value::boolean(a >  b); return applyArith(">",  l, r); }
inline Value rtGe(const Value& l, const Value& r) { double a, b; if (rtBothInt(l, r)) return Value::boolean(l.i >= r.i); if (rtNumPair(l, r, a, b)) return Value::boolean(a >= b); return applyArith(">=", l, r); }
inline Value rtEq(const Value& l, const Value& r) { double a, b; if (rtBothInt(l, r)) return Value::boolean(l.i == r.i); if (rtNumPair(l, r, a, b)) return Value::boolean(a == b); return applyArith("==", l, r); }
// Rakudo's `!=` between a native uint and a NEGATIVE native int is False,
// whatever the other holds (the interpreter's nativeMixedSignNe; Roast's
// S02-types/signed-unsigned-native.t): the Int arms below answered `l.i != r.i`
inline bool rtNativeMixedSignNe(const Value& l, const Value& r) {
    if (!(l.natBits() | r.natBits())) return false;
    auto uns = [](const Value& v) { return v.natBits() && !v.natSigned && !v.natFloat; };
    auto neg = [](const Value& v) { return v.natBits() && v.natSigned && !v.natFloat && v.t == VT::Int && !v.big() && v.i < 0; };
    return (uns(l) && neg(r)) || (neg(l) && uns(r));
}
inline Value rtNe(const Value& l, const Value& r) { double a, b; if (rtBothInt(l, r)) return Value::boolean(l.i != r.i && !rtNativeMixedSignNe(l, r)); if (rtNumPair(l, r, a, b)) return Value::boolean(a != b); return applyArith("!=", l, r); }
// Native-bool comparison for boolean context (if/while/ternary): skips building
// a Bool Value and re-reading it. Int and Num fast paths, else the general operator.
inline bool rtLtB(const Value& l, const Value& r) { double a, b; if (rtBothInt(l, r)) return l.i <  r.i; if (rtNumPair(l, r, a, b)) return a <  b; return applyArith("<",  l, r).truthy(); }
inline bool rtLeB(const Value& l, const Value& r) { double a, b; if (rtBothInt(l, r)) return l.i <= r.i; if (rtNumPair(l, r, a, b)) return a <= b; return applyArith("<=", l, r).truthy(); }
inline bool rtGtB(const Value& l, const Value& r) { double a, b; if (rtBothInt(l, r)) return l.i >  r.i; if (rtNumPair(l, r, a, b)) return a >  b; return applyArith(">",  l, r).truthy(); }
inline bool rtGeB(const Value& l, const Value& r) { double a, b; if (rtBothInt(l, r)) return l.i >= r.i; if (rtNumPair(l, r, a, b)) return a >= b; return applyArith(">=", l, r).truthy(); }
inline bool rtEqB(const Value& l, const Value& r) { double a, b; if (rtBothInt(l, r)) return l.i == r.i; if (rtNumPair(l, r, a, b)) return a == b; return applyArith("==", l, r).truthy(); }
inline bool rtNeB(const Value& l, const Value& r) { double a, b; if (rtBothInt(l, r)) return l.i != r.i && !rtNativeMixedSignNe(l, r); if (rtNumPair(l, r, a, b)) return a != b; return applyArith("!=", l, r).truthy(); }
// `+&` `+|` `+^` `+<` `+>`: the machine-Int case inline (rtIntBitOp), as `%` and `div` have
inline Value rtBitAnd(const Value& l, const Value& r) { if (rtBothInt(l, r)) return Value::integer(l.i & r.i); return applyArith("+&", l, r); }
inline Value rtBitOr(const Value& l, const Value& r)  { if (rtBothInt(l, r)) return Value::integer(l.i | r.i); return applyArith("+|", l, r); }
inline Value rtBitXor(const Value& l, const Value& r) { if (rtBothInt(l, r)) return Value::integer(l.i ^ r.i); return applyArith("+^", l, r); }
inline Value rtShl(const Value& l, const Value& r) { long long z; if (rtBothInt(l, r) && rtIntBitOp('<', l.i, r.i, z)) return Value::integer(z); return applyArith("+<", l, r); }
inline Value rtShr(const Value& l, const Value& r) { long long z; if (rtBothInt(l, r) && rtIntBitOp('>', l.i, r.i, z)) return Value::integer(z); return applyArith("+>", l, r); }
// Floor integer division (`div`) — Raku rounds toward -∞, unlike C++ `/`.
inline Value rtDiv(const Value& l, const Value& r) {
    // (not -2**63 div -1, which overflows: applyArith answers 2**63)
    if (rtBothInt(l, r) && r.i != 0 && r.i != -1) { long long q = l.i / r.i; if ((l.i % r.i) && ((l.i < 0) != (r.i < 0))) q--; return Value::integer(q); }
    return applyArith("div", l, r);
}
// `~`: two plain Strs join as applyArith's Str arm joins them, NFC across the
// seam (nfcConcatStr). The bytes were simply appended, so `"e" ~ "\x[301]"`
// was two code points compiled -O and one interpreted; and a tagged Str (an
// allomorph, a Version, an enum's) took the plain arm too.
inline Value rtConcat(const Value& l, const Value& r) {
    if (l.t == VT::Str && r.t == VT::Str && l.hashKind.empty() && r.hashKind.empty() && l.enumName().empty() &&
        r.enumName().empty())
        return nfcConcatStr(l.s, r.s);
    return applyArith("~", l, r);
}
// Cached-builtin call for native codegen: the per-name pointer is resolved once
// at program start (__rakupp_register → Interpreter::builtinPtr); a null (not a
// registered builtin — e.g. a module-loaded routine) falls back to the full
// by-name callBuiltin path, so semantics are identical.
// A builtin routine walks the elements its arguments hold, so a finite lazy
// one (a map or grep nobody read) is read to its end first, in every tier:
// the interpreter's call (evalCall) and the compiled one below. The two
// routines that take a list as it stands are the exceptions.
// A built-in routine walks the elements it is handed, so a list still being
// produced is read to its end before the call. Not for a routine that hands
// its list on to the method of its name, which reads it as that method does
// (`unique(@x)` is `@x.unique`), nor for `eager` and a lone `list`.
inline bool builtinTakesListAsIs(std::string_view name, size_t nargs) {
    static const std::set<std::string_view> asMethod = {
        "map", "grep", "first", "head", "skip", "flat", "unique", "squish", "repeated", "produce",
        "pairs", "antipairs", "kv", "keys", "values", "zip", "cross", "lazy"};
    return name == "eager" || (name == "list" && nargs == 1) || asMethod.count(name) > 0;
}
void rtBuiltinArgsWhole(Interpreter& I, const char* name, ValueList& args);   // (Interpreter.cpp)
inline Value rtCallB(Interpreter& I, const BuiltinFn* f, const char* name, ValueList args) {
    for (auto& a : args) if (RAKUPP_UNLIKELY(a.t == VT::Array && (a.ext() || a.seqTok()))) { rtBuiltinArgsWhole(I, name, args); break; }
    if (f) return (*f)(I, args);
    return I.callBuiltin(name, std::move(args));
}
// True named builtins (-O direct calls): a small set of hot, pure, fixed-arity
// builtins get a real C++ function — no ValueList, no lambda, and for the
// inline ones no call at all on the hot path. The slow paths preserve the
// exact original semantics (abs delegates back to methodCall so augment /
// user objects / junctions keep working; the inline abs is additionally
// disabled while any `augment` is live).
Value rtBAbsSlow(Interpreter& I, const Value& v);  // full abs (BuiltinsSupply.cpp)
Value rtBChr(Interpreter& I, const Value& v);      // chr: codepoint → Str (BuiltinsSupply.cpp)
// One codepoint of `chrs`, as UTF-8 — or Rakudo's refusal of what is none: the
// sub and the method both encoded whatever integer they were given.
inline std::string chrsCp(const Value& x) {
    const long long cp = x.toInt();
    if (cp < 0) throw RakuError{Value::typeObj("X::AdHoc"), "chr codepoint " + std::to_string(cp) + " cannot be negative"};
    if (cp > 0x10FFFF) {
        char hex[24]; std::snprintf(hex, sizeof hex, "%llX", (unsigned long long)cp);
        throw RakuError{Value::typeObj("X::AdHoc"), "chr codepoint " + std::to_string(cp) + " (0x" + hex + ") is out of bounds"};
    }
    return cpToU8((uint32_t)cp);
}
Value rtBOrd(Interpreter& I, const Value& v);      // ord: Str → first codepoint (BuiltinsSupply.cpp)
inline Value rtBAbs(Interpreter& I, const Value& v) {
    if (v.t == VT::Int && !v.big() && pristineBut(Touch::PlainValue | Touch::Reports) && v.i != std::numeric_limits<long long>::min())
        return Value::integer(v.i < 0 ? -v.i : v.i);   // plain-Int hot path, inlined at the call site (-2**63 takes the slow path: its abs is a BigInt)
    return rtBAbsSlow(I, v);
}
// A method call the PROGRAM makes (native codegen), which is where a Seq is read
// once (SeqToken): what the call does to a Seq it is made on, and a mark of its
// own for a Seq it answers, as the interpreter's MethodCall eval has both.
// methodCall itself does neither: the engine reads through it as well.
Value rtSeqMethod(Interpreter& I, Value inv, const std::string& m, ValueList args);   // (InterpreterCore.cpp)
void rtSeqUse(const Value& v, Interpreter::SeqUse how);   // a `for`, a subscript, a hyper call of one (InterpreterModules.cpp)
inline Value rtSeqMinted(Value r) { if (r.t == VT::Array && r.isList) Interpreter::seqMintList(r, Value()); return r; }
inline Value rtCallMethod(Interpreter& I, const Value& inv, const std::string& m) {
    if (RAKUPP_UNLIKELY(inv.t == VT::Array && inv.isList && inv.seqTok())) return rtSeqMethod(I, inv, m, ValueList{});
    Value r = I.methodCall(inv, m, ValueList{});
    if (r.t == VT::Array && r.isList) Interpreter::seqMintList(r, Value());
    return r;
}
inline Value rtCallMethod(Interpreter& I, const Value& inv, const std::string& m, ValueList&& args) {
    if (RAKUPP_UNLIKELY(inv.t == VT::Array && inv.isList && inv.seqTok())) return rtSeqMethod(I, inv, m, std::move(args));
    Value r = I.methodCall(inv, m, std::move(args));
    if (r.t == VT::Array && r.isList) Interpreter::seqMintList(r, Value());
    return r;
}
// …whose answer only the next call of a chain or a `for` sees (codegenOnlyReads):
// nothing can read it again, so it needs no mark — but to a method the program
// gave a built-in type
inline Value rtCallMethodTemp(Interpreter& I, const Value& inv, const std::string& m, ValueList args = ValueList{}) {
    if (RAKUPP_UNLIKELY(touched(Touch::Ext) || (inv.t == VT::Array && inv.isList && inv.seqTok()))) return rtCallMethod(I, inv, m, std::move(args));
    return I.methodCall(inv, m, std::move(args));
}
// -O method calls with no arguments, inline for the invocant they are nearly
// always asked of — `.key` / `.value` on a Pair (methodCall's Pair arm, in
// MethodCallTail.cpp) and `.Int` on a plain Num inside int64 (truncation) —
// and methodCall for every other invocant, and for all of them while an
// `augment` is live. Through methodCall each was ~300 ns, against ~40 for `[0]`.
inline Value rtMKey(Interpreter& I, const Value& v) {
    if (v.t == VT::Pair && pristineBut(Touch::PlainValue | Touch::Reports)) return v.pairKeyV();
    return rtCallMethod(I, v, "key", ValueList{});
}
inline Value rtMValue(Interpreter& I, const Value& v) {
    if (v.t == VT::Pair && pristineBut(Touch::PlainValue | Touch::Reports)) {
        if (!v.pairVal()) return Value::any();
        Value r = *v.pairVal();
        if (r.t != VT::Pair && r.hasPairKey()) r.pairKeyRawM() = nullptr;   // an object hash's key stays the hash's
        return r;
    }
    return rtCallMethod(I, v, "value", ValueList{});
}
inline Value rtMInt(Interpreter& I, const Value& v) {
    if (v.t == VT::Num && v.hashKind.empty() && v.enumName().empty() && !v.x_ && pristineBut(Touch::PlainValue | Touch::Reports) &&
        v.n > -9.2e18 && v.n < 9.2e18)   // (NaN fails both tests)
        return Value::integer((long long)v.n);   // the cast truncates toward zero, as .Int does
    return rtCallMethod(I, v, "Int", ValueList{});
}
// The tests methodCall's own leading arms make (Builtins.cpp) for `.push` onto
// a plain Array and for the zero-argument queries on a plain value — here, so
// that -O's call-site forms below make the SAME tests. Those arms answer in a
// few ns once reached; reaching one from compiled code cost a std::string, a
// ValueList and the constructor checks in front of it (`@a.elems` ~25 ns).
// A plain untyped Array, no List or Seq or Slip, nothing it must check or wrap:
inline bool rtPushPlainTarget(const Value& inv) {
    return inv.t == VT::Array && inv.noWords() && inv.arr() && !inv.isList && inv.s.empty() && inv.enumName().empty() &&
           inv.enumType().empty() && inv.hashKind.empty() && !inv.ext() &&
           inv.ofType().empty() && !inv.pairVal() && !(inv.shape() && !inv.shape()->empty()) &&
           !inv.holdsContainers();
}
// …and an argument that is one element as it is: an Array is (it is not
// flattened), a List, Seq or Slip is not (a Slip slips, and a parenthesized
// List literal keeps its variables' containers), nor a Nil or a native
inline bool rtPushPlainArg(const Value& a) {
    return !((a.t == VT::Array && (a.isList || !a.s.empty())) || a.t == VT::Nil || a.natBits());
}
// …and the push of one, on those two guards: as the item an element is (elementItem)
inline void rtPushPlain(ValueList& to, Value a) { elementItem(a); to.push_back(std::move(a)); }
// (`CORE::Int $x`: the setting's type whatever the scope made of the name — a scope that binds nothing)
inline Env* const kSettingTypeScope = reinterpret_cast<Env*>(uintptr_t(1));
// While a parameter is checked, a core type name a user class took (Interpreter::ownNamesake) is
// read in the scope its signature was WRITTEN in, not the one that happens to be running.
struct TypeScopeGuard {
    Env* saved; bool on;
    explicit TypeScopeGuard(Env* s) : saved(Interpreter::tctx().typeScope), on(s && touched(Touch::CoreName)) { if (on) Interpreter::tctx().typeScope = s; }
    ~TypeScopeGuard() { if (on) Interpreter::tctx().typeScope = saved; }
};
// …and such a class's registry name, as it prints: the plain name (kOwnTypeMark off)
// (with the number of a type made at run time before it: Interpreter::runtimeTypeKey)
inline std::string plainTypeName(std::string n) {
    if (!n.empty() && n.back() == Interpreter::kOwnTypeMark[0]) {
        n.pop_back();
        while (!n.empty() && (n.back() == '\x1c' || n.back() == '\x1d')) n.pop_back();
    }
    return n;
}
inline std::string withoutOwnMark(const std::string& s) {   // …and a message that names some
    std::string out;
    for (char c : s) {
        if (c != Interpreter::kOwnTypeMark[0]) { out += c; continue; }
        while (!out.empty() && (out.back() == '\x1c' || out.back() == '\x1d')) out.pop_back();
    }
    return out;
}
// A plain value for the zero-argument arms: no enum, allomorph or native tag
inline bool rtQueryPlain(const Value& v) {
    return v.hashKind.empty() && v.enumName().empty() && v.enumType().empty() && !v.natBits() && !v.natFloat;
}
// `.elems` of a plain reified Array: not lazy, packed, shaped or a Seq
inline bool rtElemsPlain(const Value& v) {
    return v.t == VT::Array && v.noWords() && v.arr() && v.s.empty() && !v.ext() &&
           !(v.shape() && !v.shape()->empty());
}
inline Value rtMElems(Interpreter& I, const Value& v) {
    if (rtElemsPlain(v) && rtQueryPlain(v) && pristineBut(Touch::PlainValue)) return Value::integer((long long)v.arr()->size());
    return rtCallMethod(I, v, "elems", ValueList{});
}
// `.defined`: a plain Num, machine Int or Str is (methodCall's arm), and Any
// and Nil are not — neither can carry a method of its own but by `augment`
inline Value rtMDefined(Interpreter& I, const Value& v) {
    if (rtQueryPlain(v) && pristineBut(Touch::PlainValue | Touch::Reports)) {
        if (v.t == VT::Num || (v.t == VT::Int && !v.big()) || v.t == VT::Str) return Value::boolean(true);
        if (v.t == VT::Any || v.t == VT::Nil) return Value::boolean(false);
    }
    return I.methodCall(v, "defined", ValueList{});
}
inline Value rtMPush(Interpreter& I, const Value& inv, Value a) {
    if (rtPushPlainTarget(inv) && rtPushPlainArg(a) && pristineBut(Touch::PlainValue)) {
        Interpreter::ParStripe mutStripe(I, inv.arr());
        rtPushPlain(*inv.arr(), std::move(a));
        return inv;
    }
    return I.methodCall(inv, "push", ValueList{std::move(a)});
}
// A compiled routine's frame is refused where a guarded frame of the
// interpreter is: before the stack runs out (DepthGuard). One compare against
// this thread's floor (t_hot.stackFloor), which rtStackSlow learns.
#if defined(_MSC_VER) && !defined(__clang__)
#define RT_HERE() static_cast<char*>(_AddressOfReturnAddress())
#else
#define RT_HERE() static_cast<char*>(__builtin_frame_address(0))
#endif
void rtStackSlow(char* here);   // (throws X::Recursion below the floor)
[[noreturn]] void rtStackOut();   // …which is this
inline void rtStackGuard(char* here) { if (RAKUPP_UNLIKELY((std::uintptr_t)here <= t_hot.stackFloor)) rtStackSlow(here); }
// A native routine is handed the floor by its caller (reading a thread_local is
// a call on Darwin, a dozen instructions on every level of a recursion): the
// last parameter, `__fl`, which outside a native routine names rtStackFloor.
// That floor is this stack's, learned, so a frame at it is refused with no
// second look: a refusal that cannot return keeps the routine's registers out
// of its prologue (four more instructions on a level of fifteen).
inline std::uintptr_t rtStackFloor(char* here) { if (RAKUPP_UNLIKELY(t_hot.stackFloor == UINTPTR_MAX)) rtStackSlow(here); return t_hot.stackFloor; }
inline void rtStackGuard(char* here, std::uintptr_t floor) { if (RAKUPP_UNLIKELY((std::uintptr_t)here <= floor)) rtStackOut(); }
// -O: a call of a lexical sub straight to its body (Codegen::lexDirect_) — what
// callCallable runs for the Code object, without finding it by name first —
// or, once the scope that held the body has gone, through the env as before
inline Value rtLexCall(Interpreter& I, const std::weak_ptr<std::function<Value(ValueList&)>>& w, ValueList a,
                       const char* amp) {
    rtStackGuard(RT_HERE());   // (callCallable's guard, which this call goes past)
    if (auto f = w.lock()) return (*f)(a);
    return I.callCallable(I.dynVar(amp), std::move(a));
}
// The sweep: every named builtin mirrors its sub form EXACTLY (each body is the
// old registered lambda's 1-arg case, verbatim). Delegators keep full
// methodCall semantics (augment, objects, junctions); the two with bypassing
// fast paths (abs above, sign below) are augment-guarded via builtinExt_.
Value rtBSay(Interpreter& I, const Value& v);      // say/print/put/note, 1-arg forms
Value rtBPrint(Interpreter& I, const Value& v);
Value rtBPut(Interpreter& I, const Value& v);
Value rtBNote(Interpreter& I, const Value& v);
Value rtBUc(Interpreter& I, const Value& v);       // Str case-mapping; anything else is its own method
Value rtBLc(Interpreter& I, const Value& v);
Value rtBTc(Interpreter& I, const Value& v);
Value rtBChars(Interpreter& I, const Value& v);    // grapheme count
Value rtBSqrt(Interpreter& I, const Value& v);     // Complex/Object escapes + langRev negatives
Value rtBSignSlow(Interpreter& I, const Value& v); // full sign via methodCall
Value rtBTruncate(Interpreter& I, const Value& v); // delegators: exact sub behavior
Value rtBIsPrime(Interpreter& I, const Value& v);
Value rtBFlip(Interpreter& I, const Value& v);
Value rtBTrim(Interpreter& I, const Value& v);
Value rtBChomp(Interpreter& I, const Value& v);
Value rtBChop(Interpreter& I, const Value& v);
Value rtBSin(Interpreter& I, const Value& v);      // trig family: Complex/Object → method,
Value rtBCos(Interpreter& I, const Value& v);      // else std:: math on toNum (== numArg)
Value rtBTan(Interpreter& I, const Value& v);
Value rtBAsin(Interpreter& I, const Value& v);
Value rtBAcos(Interpreter& I, const Value& v);
Value rtBAtan(Interpreter& I, const Value& v);
Value rtBSinh(Interpreter& I, const Value& v);
Value rtBCosh(Interpreter& I, const Value& v);
Value rtBTanh(Interpreter& I, const Value& v);
Value rtBAsinh(Interpreter& I, const Value& v);
Value rtBAcosh(Interpreter& I, const Value& v);
Value rtBAtanh(Interpreter& I, const Value& v);
inline Value rtBSign(Interpreter& I, const Value& v) {
    if (v.t == VT::Int && !v.big() && pristineBut(Touch::PlainValue | Touch::Reports))
        return Value::integer(v.i < 0 ? -1 : v.i > 0 ? 1 : 0);
    return rtBSignSlow(I, v);
}
// Pure mirrors of the sub forms (deliberately including their double-precision
// behavior — the SUB form is what call sites hit today, not the exact
// bignum/Rat method forms).
// An INTEGRAL double as an Int — exact past ±2**63, where the (long long) cast
// saturates (arm64) or gives INT64_MIN (x86): `1e19.floor` answered
// 9223372036854775807. Callers floor/ceil/trunc first. Every rounding site —
// the sub forms, the method forms, `.Int` on a Num, `.UInt`, `Num.Rat` — goes
// through this one function.
inline Value numToIntExact(double x) {
    if (std::isnan(x)) return Value::integer(0);
    if (std::isinf(x)) return Value::integer(x > 0 ? 9223372036854775807LL : -9223372036854775807LL - 1);
    if (x < 9223372036854775807.0 && x > -9223372036854775808.0) return Value::integer((long long)x);
    char buf[400]; std::snprintf(buf, sizeof buf, "%.0f", x);
    return Value::bigint(BigInt::fromString(buf));
}
// A Rat/FatRat goes to its METHOD, which divides exactly. Through toNum() a
// wide rational is a double first, and `floor(FatRat.new(10**55-1, 10**55))`
// answered 1 for a number strictly below 1 — the sub form disagreed with the
// method form on the same value (Rat::Precise renders exactly such a FatRat).
// Inf, -Inf and NaN have no integer form and are passed THROUGH as the Nums
// they are — `floor(NaN)` is NaN, not 0, and `floor(Inf)` is Inf, not the int64
// maximum. The method forms already did this; the sub forms went straight to
// numToIntExact and saturated (S32-num/rounders.t, Int-Num-Rat sheet N-13).
// asinh/acosh the way Rakudo computes them — ln(x + sqrt(x² ± 1)) — which
// overflows to Inf once x² does (`asinh(1e200)` is Inf there); below that the
// libm answer is the same number, only more accurate.
inline double rakuAsinh(double x) { return !std::isinf(x) && std::isinf(x * x) ? std::log(x + std::sqrt(x * x + 1)) : std::asinh(x); }
inline double rakuAcosh(double x) {
    if (x < 1) return std::nan("");   // below the domain, however far (-1e200 too)
    return !std::isinf(x) && std::isinf(x * x) ? std::log(x + std::sqrt(x * x - 1)) : std::acosh(x);
}
inline bool rtNonFiniteReal(const Value& v) {
    return v.t == VT::Num && !std::isfinite(v.n);
}
// a NATIVE num stays a num: `ceiling(my num $ = 4.7e0)` is 5e0 (Rakudo's
// `(num --> num)` candidates), where a Num goes to Int
inline Value rtNativeNumOp(const Value& v, double r) {
    Value out = Value::number(r); out.natFloat = true; out.setNatBits(v.natBits()); return out;
}
inline Value rtBFloor(Interpreter& I, const Value& v) {
    if (v.t == VT::Num && v.natFloat) return rtNativeNumOp(v, std::floor(v.n));
    if (v.t == VT::Int) return v;
    if (rtNonFiniteReal(v)) return v;
    if (v.t == VT::Rat) { ValueList none; return I.methodCall(v, "floor", none); }
    return numToIntExact(std::floor(v.toNum()));
}
inline Value rtBCeiling(Interpreter& I, const Value& v) {
    if (v.t == VT::Num && v.natFloat) return rtNativeNumOp(v, std::ceil(v.n));
    if (v.t == VT::Int) return v;
    if (rtNonFiniteReal(v)) return v;
    if (v.t == VT::Rat) { ValueList none; return I.methodCall(v, "ceiling", none); }
    return numToIntExact(std::ceil(v.toNum()));
}
inline Value rtBRound(Interpreter& I, const Value& v) {
    if (v.t == VT::Int) return v;
    if (rtNonFiniteReal(v)) return v;
    if (v.t == VT::Rat) { ValueList none; return I.methodCall(v, "round", none); }
    return numToIntExact(std::floor(v.toNum() + 0.5));
}
// log / log10 / log2 of a NEGATIVE real. Before 6.e the answer is NaN; from 6.e
// on it is the complex logarithm, the same widening 6.e gave sqrt — ln|x| + iπ,
// divided by ln(base) when there is one. Written once here because all three
// entry points (method, sub, and the codegen runtime) come through it.
inline Value rtLogReal(Interpreter& I, double x, double base) {
    auto ln = [&](double v) { return base == 0.0 ? std::log(v) : std::log(v) / std::log(base); };
    if (x < 0 && I.sixE()) {
        std::complex<double> r = std::log(std::complex<double>(x, 0.0));
        if (base != 0.0) r /= std::log(base);
        return Value::complex(r.real(), r.imag());
    }
    return Value::number(ln(x));
}
// (a Complex has a logarithm of its own; a custom Real has no numeric value of its own — ask it, numValueOf)
inline Value rtLogOf(Interpreter& I, const Value& v, const char* m, double base) {
    if (v.t == VT::Complex) { ValueList none; return I.methodCall(v, m, none); }
    return rtLogReal(I, v.t == VT::Object ? numValueOf(I, v) : v.toNum(), base);
}
inline Value rtBLog10(Interpreter& I, const Value& v) { return rtLogOf(I, v, "log10", 10.0); }
inline Value rtBLog2(Interpreter& I, const Value& v)  { return rtLogOf(I, v, "log2", 2.0); }
inline Value rtBExp(Interpreter& I, const Value& v) {
    if (v.t == VT::Complex || v.t == VT::Object) { ValueList none; return I.methodCall(v, "exp", none); }
    return Value::number(std::exp(v.toNum()));
}
inline Value rtBLog(Interpreter& I, const Value& v) { return rtLogOf(I, v, "log", 0.0); }
// Fast-path STRING comparisons: two PLAIN Strs (no Version/IO/Buf hashKind tag,
// no enum identity) compare byte-wise — exactly what applyArith's tail does for
// them (a plain Str's toStr() is its `s`). Anything else falls back to the full
// operator chain (Version part-compare, enum stringification, junction
// autothreading, Whatever-currying, numeric coercions).
inline bool rtPlainStr(const Value& v) { return v.t == VT::Str && v.hashKind.empty() && v.enumName().empty(); }
inline Value rtEqS(const Value& l, const Value& r) { if (rtPlainStr(l) && rtPlainStr(r)) return Value::boolean(l.s == r.s); return applyArith("eq", l, r); }
inline Value rtNeS(const Value& l, const Value& r) { if (rtPlainStr(l) && rtPlainStr(r)) return Value::boolean(l.s != r.s); return applyArith("ne", l, r); }
inline Value rtLtS(const Value& l, const Value& r) { if (rtPlainStr(l) && rtPlainStr(r)) return Value::boolean(l.s <  r.s); return applyArith("lt", l, r); }
inline Value rtGtS(const Value& l, const Value& r) { if (rtPlainStr(l) && rtPlainStr(r)) return Value::boolean(l.s >  r.s); return applyArith("gt", l, r); }
inline Value rtLeS(const Value& l, const Value& r) { if (rtPlainStr(l) && rtPlainStr(r)) return Value::boolean(l.s <= r.s); return applyArith("le", l, r); }
inline Value rtGeS(const Value& l, const Value& r) { if (rtPlainStr(l) && rtPlainStr(r)) return Value::boolean(l.s >= r.s); return applyArith("ge", l, r); }
// Bool-context variants (if/while conditions): skip building the Bool Value.
inline bool rtEqSB(const Value& l, const Value& r) { if (rtPlainStr(l) && rtPlainStr(r)) return l.s == r.s; return applyArith("eq", l, r).truthy(); }
inline bool rtNeSB(const Value& l, const Value& r) { if (rtPlainStr(l) && rtPlainStr(r)) return l.s != r.s; return applyArith("ne", l, r).truthy(); }
inline bool rtLtSB(const Value& l, const Value& r) { if (rtPlainStr(l) && rtPlainStr(r)) return l.s <  r.s; return applyArith("lt", l, r).truthy(); }
inline bool rtGtSB(const Value& l, const Value& r) { if (rtPlainStr(l) && rtPlainStr(r)) return l.s >  r.s; return applyArith("gt", l, r).truthy(); }
inline bool rtLeSB(const Value& l, const Value& r) { if (rtPlainStr(l) && rtPlainStr(r)) return l.s <= r.s; return applyArith("le", l, r).truthy(); }
inline bool rtGeSB(const Value& l, const Value& r) { if (rtPlainStr(l) && rtPlainStr(r)) return l.s >= r.s; return applyArith("ge", l, r).truthy(); }
// In-place `~=` append: mutate the accumulator's buffer instead of building a new
// string each step, turning repeated `$s ~= …` from O(n²) copying into O(n).
// An undefined accumulator (`my Str $s; $s ~= "x"`) starts from the empty
// string, as the interpreter's compound assignment does — not from a
// stringified type object with an "uninitialized" warning.
// A plain Str grows in place by a plain Str, a number or a Bool: ASCII text
// joins as it is (an NFC string stays NFC), anything else is renormalized as
// the interpreter's `~` does — `"e" ~= "\x[301]"` is one character, é. Only a
// plain Str took the in-place path, so `$s ~= $_` over Ints rebuilt the whole
// string every time (issue #130: 40,000 appends 0.7 s), and over Nums or Bools
// still did.
void rtCatAppendText(Value& l, std::string_view r);
void rtCatPrependText(Value& l, std::string_view x);
// `$s = x ~ $s` (native codegen, cnp): in front of a plain Str in place — into a
// shared buffer's free space (APPEND-PLAN.md) — and the ordinary `~` otherwise.
inline void rtCatPrepend(Value& l, const Value& x) {
    if (l.t == VT::Str && l.hashKind.empty() && l.enumName().empty() && !l.natBits() && x.hashKind.empty() &&
        ((x.t == VT::Str && x.enumName().empty()) || x.t == VT::Int || x.t == VT::Num || x.t == VT::Rat ||
         x.t == VT::Bool)) {
        rtCatPrependText(l, x.t == VT::Str ? x.s.str() : x.toStr());
        return;
    }
    l = applyArith("~", x, l);
}
inline void rtCatAssign(Value& l, const Value& r) {
    if (l.t == VT::Str && l.hashKind.empty() && l.enumName().empty() && r.hashKind.empty()) {
        if (r.enumName().empty()) {
            if (r.t == VT::Str) { rtCatAppendText(l, r.s.str()); return; }
            if (r.t == VT::Int && !r.natBits()) { l.s.appendAscii(r.toStr()); return; }   // (digits)
        }
        if (r.t == VT::Int || r.t == VT::Num || r.t == VT::Rat || r.t == VT::Bool) {
            rtCatAppendText(l, r.toStr());   // the text applyArith's `~` takes
            return;
        }
    }
    if ((l.t == VT::Any || l.t == VT::Nil || l.t == VT::Type) && l.hashKind.empty()) {
        l = applyArith("~", Value::str(""), r);
        return;
    }
    l = applyArith("~", l, r);
}
// A value interpolated into a string (native codegen): `"x$obj"` asks the
// interpreter's `.Str` (a user method Str included); plain strings and numbers
// take the direct way.
std::string rtInterpStr(const Value& v);
// `@a[*-1] = v` (native codegen): a Whatever/WhateverCode subscript resolved
// against the array's element count, then the ordinary autovivifying slot.
Value& rtIndexRefW(Value& base, const Value& key);
// …and the subscript it resolves: `*` and a `*-1` against the elements there are
Value rtStarKey(const Value& base, const Value& key);
// `$buf.push(…)` (native codegen): a mutator on a Buf/Blob writes its result
// back into the invocant's variable, as the interpreter's does (AotModules.cpp).
Value rtMutMethod(Interpreter& I, Value& inv, const char* name, ValueList args);
// A native loop run by the interpreter's loop kernel when it takes it, false when it does not (IntKernel.cpp)
bool rtKernelLoop(Interpreter& I, Stmt* st, const char* const* names, Value** slots, std::size_t n, const Value* range,
                  const char* const* cnames = nullptr, const Value* const* cvals = nullptr, std::size_t nc = 0);
Stmt* rtAotStmt(const unsigned char* blob, std::size_t n);   // (AotModules.cpp: the loop's statement, read once)
// …and a `.map`/`.grep` chain over a Range, run by the interpreter's chain kernel into `out` (ChainKernel.cpp)
bool rtKernelChain(Interpreter& I, Expr* e, bool eager, const char* const* names, Value** slots, std::size_t n, Value& out);
Expr* rtAotNode(const unsigned char* blob, std::size_t n);
// A compiled method call on an object, by the interpreter's own site cache (SiteCache.cpp): the site's node, made once
MethodCall* rtSiteNode(const char* name, std::size_t nargs);
Callable* rtMethodTwin(Interpreter& I, const unsigned char* blob, std::size_t n, const char* cls);   // …a compiled method's body, for the kernels (AotModules.cpp)
Value rtSubTwin(Interpreter& I, const unsigned char* blob, std::size_t n);   // …and a compiled sub's (AotModules.cpp)
Value rtSiteMethod(Interpreter& I, MethodCall* site, const Value& inv, ValueList args = ValueList{});
// A compiled class's declaration, as an interpreted class's `decl` (AotModules.cpp)
ClassDecl* rtClassDecl(const char* name, int line, const char* parent, bool parentIsDoes, std::initializer_list<const char*> extraParents,
                       std::initializer_list<const char*> roles, std::initializer_list<const char*> methods);
// `$obj.name = v` (native codegen): through the interpreter's own assignment (AotModules.cpp)
Value rtAccessorAssign(Interpreter& I, const Value& inv, const std::string& name, Value v);
void nativeAttrWidth(Value& v, const std::string& ty);   // what a native attribute holds of `v` (MethodCallPart3.cpp)
bool coreNativeName(const std::string& ty);
// …and of what an operator computes into one: an Int wraps (`$!n++` at int.max)
Value rtNatAttrOp(Value v, const char* ty, char how = 'o');
bool rtAttrAsks(const ClassAttr& at, const Value& held, char how);   // does its declaration ask something of what `op` leaves?
void rtAttrOpSuits(Interpreter& I, const ClassAttr& at, const Value& obj, Value& v, char how);
// `$obj.n++`, `$obj.n /= 2`, `$obj.n //= 3` where the accessor may be a typed
// attribute's: `op` works on the slot, and what it leaves there is checked, a
// refusal putting back what the slot held. `how`: '=' stores as `=` does, '~'
// appends (a Str appended to is one still, and is not copied to be put back).
template <class Base, class Op>
Value rtAttrAccOp(Interpreter& I, Base&& base, const std::string& name, char how, Op&& op) {
    const ClassAttr* at = nullptr;
    const Value& obj = base;
    Value& slot = I.accessorRef(std::forward<Base>(base), name, &at);
    if (!at || !rtAttrAsks(*at, slot, how)) { op(slot); return slot; }
    Value before = slot;
    try { op(slot); rtAttrOpSuits(I, *at, obj, slot, how); }
    catch (...) { slot = std::move(before); throw; }
    return slot;
}
Value nativeArrayAtWidth(Interpreter& I, Value v);       // …and a native array attribute's elements
// What a `for` iterates (native codegen): an ITEMIZED list — `for $x` with an
// array in $x — is ONE item, as the interpreter's `for` has it.
Value rtListVal(const Value& v);   // (the copy that leaves the elements as the source has them)
// What an `@` name BOUND to a value holds (a loop's or a block's parameter): the
// list itself, out of its item, and a Seq as the List it caches into (bindAtParam)
Value rtSeqAsList(Interpreter& I, Value v);   // (InterpreterCore.cpp)
Interpreter* rtCbInterp();
inline Value rtListItself(Value v) {
    if (v.t != VT::Array && v.t != VT::Hash && v.t != VT::Range) return v;
    v.itemized = false;
    return RAKUPP_UNLIKELY(v.t == VT::Array && v.isList && v.s == "Seq") ? rtSeqAsList(*rtCbInterp(), std::move(v)) : v;
}
bool isJunction(const Value& v);   // (InterpreterCore.cpp)
bool rtSigilFits(const Value& av, char sigil);   // may an untyped `@`/`%`/`&` parameter take it?
inline Value rtForList(const Value& v) {
    if ((v.itemized && (v.t == VT::Array || v.t == VT::Hash || v.t == VT::Range)) || v.t == VT::Nil ||   // (`for Nil { }` runs once, as interpreted)
        RAKUPP_UNLIKELY(v.t == VT::Array && !v.enumName().empty() && isJunction(v)))        // (…and over a junction, which is one value)
        { Value a = Value::array(); a.arr()->push_back(v); return a; }
    if (RAKUPP_UNLIKELY(v.t == VT::Array && v.isList && v.seqTok())) rtSeqUse(v, Interpreter::SeqUse::Iterate);
    // A source the interpreter's `for` iterates LIVE (execForStmt's liveSt,
    // walkedLive) stays lazy here as well, and rtForHas grows it a turn at a
    // time: an endless one, a STREAMING one, an unfinished gather, a map or
    // grep nobody has read. rtListVal reads a
    // handle's lines to the end first, so a compiled `for $*IN.lines` answered
    // nothing until stdin was closed, and a gather ran ahead of its loop body.
    if (v.t == VT::Array && v.arr() && v.ext() && !isMultiDimShaped(v)) {
        auto st = std::static_pointer_cast<LazySeqState>(v.ext());
        if (st->walkedLive()) return v;
    }
    return rtListVal(v);
}
// Does element `i` of what a `for` iterates exist (native codegen)? A lazy
// source is grown one element at a time as the loop reaches its end, as the
// interpreter's `for` grows it: `for (1..*).map(…) { last if … }` runs, and
// `for @e { }` over `lazy 1..3` reads it out (and so records it exhausted).
// Walking only the buffer ran no iterations at all for an unpulled source.
// A call's value discarded at statement level (native codegen) is SUNK, as the
// interpreter sinks it: an unhandled Failure detonates (`"abc".Int;` inside a
// `try`, `@lazy.sum;`), a failed Proc throws. Only a Hash-backed value can be
// either, so a plain result costs one compare. Anything that is not a Value
// (a native int kernel's result) has nothing to sink.
template <class T> inline void rtSinkStmt(Interpreter&, const T&) {}
inline void rtSinkStmt(Interpreter& I, const Value& v) {
    if (RAKUPP_UNLIKELY(Interpreter::sinkMatters(v))) I.sinkValue(v);
}
// A CALL's value is sunk only when it did not come out still in a container:
// a block whose last statement reads or assigns a variable hands its Scalar on
// (valContained, which the interpreted callee's statements set), and Rakudo
// does not sink through one — `sub sinker(&b) { b(); … }` with `b` ending in
// `$q = failing-proc()`. The call site clears the flag first (rtUncontained),
// so a native callee, which sets none, is sunk as before.
inline bool rtUncontained() { Interpreter::tctx().valContained = false; return true; }
template <class T> inline void rtSinkCallStmt(Interpreter&, const T&, bool = false) {}
// (`inTarget`: a `.=` statement, whose object went into its target)
inline void rtSinkCallStmt(Interpreter& I, const Value& v, bool inTarget = false) {
    if (RAKUPP_UNLIKELY(Interpreter::sinkMatters(v)) && !Interpreter::tctx().valContained && !(inTarget && v.t == VT::Object))
        I.sinkValue(v);
}
// A subscript's value is its container's, unless the subscript REFUSED in this
// very statement (g_subscriptRefusals): that Failure stands for no element.
template <class T> inline void rtSinkRefusedStmt(Interpreter&, const T&, unsigned long long) {}
inline void rtSinkRefusedStmt(Interpreter& I, const Value& v, unsigned long long before) {
    if (RAKUPP_UNLIKELY(g_subscriptRefusals != before) && v.t == VT::Hash && v.hashKind == "Failure") I.sinkValue(v);
}
bool rtForPull(const Value& lst, size_t i);   // the cold half: grow a lazy source
inline bool rtForHas(const Value& lst, size_t i) {
    return (lst.arr() && i < lst.arr()->size()) || (lst.ext() && rtForPull(lst, i));
}
// What a `$` container stores (native codegen): a list ITEMIZED, as `=` does.
// --exe: what an untyped `$` container stores — a Nil resets it to Any, as `=`
// resets a container to its default (`my $r = try die "x"` holds Any)
Value* boxedElems(Value* p, bool isHash);   // the Hash or Array a `class H is SetHash` instance keeps its elements in (InterpreterCalls.cpp)
Value rtStoredOf(Value v);   // what a Proxy answers, for a store of one (InterpreterCalls.cpp)
RAKUPP_ALWAYS_INLINE Value rtElemValue(Value v) { if (RAKUPP_UNLIKELY(v.t == VT::Hash && !v.hashKind.empty())) return rtStoredOf(std::move(v)); return v; }   // (its Nil is the container's to read: RtElem)
RAKUPP_ALWAYS_INLINE Value rtNilToAny(Value v) {
    if (v.t == VT::Nil) return Value::any();
    if (RAKUPP_UNLIKELY(v.t == VT::Hash && !v.hashKind.empty())) return rtStoredOf(std::move(v));
    return v;
}
RAKUPP_ALWAYS_INLINE Value rtItemized(Value v) {
    if ((v.t == VT::Array || v.t == VT::Hash || v.t == VT::Range) && !v.itemized) v.itemized = true;
    if (v.natBits()) { v.setNatBits(0); v.natSigned = v.natFloat = false; }   // (an untyped container boxes a native)
    return v;
}
// …and what a routine answers with a native's value: the boxed number, as
// the interpreter's routine return has it (Rakudo boxes it, `--> int` too)
inline Value rtBoxedNum(Value v) { if (v.natBits()) { v.setNatBits(0); v.natSigned = v.natFloat = false; } return v; }
// …and what a boxed `$` parameter binds: the item of the value, a native's
// boxed (the interpreter's bindNativeParam; Codegen::bindAs)
// (the tags are bit-fields: tested before they are cleared, as dropNativeTags's callers do)
inline void rtBoxItemIn(Value& v) { if (v.natBits()) { v.setNatBits(0); v.natSigned = v.natFloat = false; } itemizeScalar(v); }
inline Value rtBoxedItem(Value v) { rtBoxItemIn(v); return v; }
// …and what an `int` or `num` one binds (k 'i' or 'n'): the native, tagged as
// wrapNative tags it, where rtTypedFast took a boxed Int or Num as it was
inline void rtNatItemIn(Value& v, char k) {
    if (!v.natBits() && (k == 'n' ? v.t == VT::Num : k == 'i' && v.t == VT::Int && !v.big())) {
        v.setNatBits(64); v.natSigned = k == 'i'; v.natFloat = k == 'n';
    }
    itemizeScalar(v);
}
inline Value rtNatItem(Value v, char k) { rtNatItemIn(v, k); return v; }
// In-place `,=`: `A = A, B`, stored into the container A already holds. One
// definition for the interpreter and both compiling backends — see the
// comment on it in Interpreter.cpp. (Not inline: it needs the coerceArray/
// coerceHash statics that live there.)
void rtCommaAssign(Value& l, const Value& r);
// (a divisor of -1 goes the long way, as in rtDiv: -2**63 % -1 is undefined in C++)
inline Value rtMod(const Value& l, const Value& r) { if (rtBothInt(l, r) && r.i != 0 && r.i != -1) { long long m = l.i % r.i; if (m != 0 && ((m < 0) != (r.i < 0))) m += r.i; return Value::integer(m); } return applyArith("%", l, r); }
// `mod`: the same over two Ints; anything else (a zero divisor throws, where `%` fails softly) is `mod`'s own
inline Value rtModOp(const Value& l, const Value& r) { if (rtBothInt(l, r) && r.i != 0 && r.i != -1) { long long m = l.i % r.i; if (m != 0 && ((m < 0) != (r.i < 0))) m += r.i; return Value::integer(m); } return applyArith("mod", l, r); }
inline Value rtDivides(const Value& l, const Value& r) { if (rtBothInt(l, r) && r.i != 0 && r.i != -1) return Value::boolean(l.i % r.i == 0); return applyArith("%%", l, r); }
// Fast integer power by squaring, with overflow → bignum fallback (matches applyArith).
inline Value rtPow(const Value& l, const Value& r) {
    if (rtBothInt(l, r) && r.i >= 0) {
        long long base = l.i, e = r.i, res = 1; bool ovf = false;
        while (e > 0) {
            if ((e & 1) && rakupp::mul_ovf(res, base, &res)) { ovf = true; break; }
            e >>= 1;
            if (e && rakupp::mul_ovf(base, base, &base)) { ovf = true; break; }
        }
        if (!ovf) return Value::integer(res);
    }
    return applyArith("**", l, r);
}
// The same dispatch for a site where no `*` is WRITTEN. A Whatever, or a
// WhateverCode, that reaches such a site ARRIVED as a value — out of a variable,
// a return, an element — and is an ordinary object: `my $c = * > 100; $c eqv
// True` is False on Rakudo, where currying is syntactic, and not a curry of the
// `eqv`. Native codegen emits this wherever its own walk finds no literal star.
// The one-shot is always consumed: applyArith's Int/Int fast path cannot fire
// with a whateverish operand.
inline Value applyArithValue(const char* op, const Value& l, const Value& r) {
    if (l.t == VT::Whatever || r.t == VT::Whatever ||
        (l.t == VT::Code && l.code() && l.code()->ci().isWhateverCode) ||
        (r.t == VT::Code && r.code() && r.code()->ci().isWhateverCode))
        Interpreter::valueSmartmatch_ = true;
    return applyArith(op, l, r);
}
// Arguments that run left to right, whatever the compiler does with a call's:
// generated code writes `RtInOrder{a, b}([&](auto&& x, auto&& y) { return f(x, y); })`
// (Codegen's inOrder). The temporaries live until the whole expression is done.
template <class... A> struct RtInOrder {
    std::tuple<A&&...> args;
    explicit RtInOrder(A&&... a) : args(static_cast<A&&>(a)...) {}
    template <class F> decltype(auto) operator()(F&& f) && { return std::apply(f, std::move(args)); }
};
template <class... A> RtInOrder(A&&...) -> RtInOrder<A...>;
#define RT_FWD(x) static_cast<decltype(x)>(x)
std::string doSprintf(const std::string& fmt, const ValueList& args, int langRev = 1); // sprintf engine (also used by the Format type)
// indexing helpers used by native codegen (value-level, with autovivification on write)
Value  rtIndexGet(const Value& base, const Value& key, bool isHash);
void   detonateFailureKey(const Value& key);   // a Failure used as a subscript throws (rtIndexGet)
// A subscript that takes every key: `*`, or the type object Whatever, wherever
// it came from. (`**` is another subscript, and an Array's `[Whatever]` dies.)
inline bool isStarKey(const Value& k) {
    return (k.t == VT::Whatever && !k.b) || (k.t == VT::Type && k.s == "Whatever");
}
[[noreturn]] void throwStarKeyStore();   // `%h{*} = …`
[[noreturn]] void throwTypeObjIndex(const Value& key);   // `@a[Int]`
Value  rtParameterizeType(const Value& type, const Value& param);   // `Type[$T]` at run time: Type[param]
bool   isTypeParamList(const Value& v);   // `Hash[v, k]`: two or more type objects, for rtParameterizeType
// `$l ~~ $r` / `$l !~~ $r` once BOTH sides are values. A Callable matcher is
// INVOKED with the topic — the arm that lives in evalBinary, which emitted code
// never runs — and everything else goes to the interpreter's own smartmatch,
// which knows about Regex values, Str/object ACCEPTS, Pair patterns and
// junctions (and that a `*` arriving as a VALUE is a value, not a curry).
Value  rtMetaInfix(Interpreter& I, const char* op, const Value& l, const Value& r);   // `R-` and its kind inside a `*` closure
Value  rtSmartmatch(Interpreter& I, const char* op, const Value& l, const Value& r);
// `when X` == `if $_ ~~ X`: the same rule, as a verdict. The interpreter's
// `when` and the native backend's both run this, so the two cannot drift.
bool   rtWhenMatch(Interpreter& I, const Value& topic, const Value& cond);
std::vector<std::string> computePlaceholders(const std::vector<StmtPtr>& body); // $^a/$^b names, sorted (also used by codegen)
std::string firstOwnPlaceholder(const std::vector<StmtPtr>& body, const std::set<std::string>& paramNames);              // `sub f($a) { %_ }` refuses it
std::vector<std::string> collectAttrRefs(const std::vector<StmtPtr>& body); // $!x/@!x/%!x references in a body
std::string firstBlockPlaceholder(const std::vector<StmtPtr>& body); // first $^/$:/@_ in a signature-less body
void collectPHExprPublic(const Expr* e, std::set<std::string>& out); // expr-level placeholder walk
ValueList pathPartsPairs(const Value& v); // IO::Path::Parts in declaration order
Value  rtTypedDefault(const char* type, char sigil); // `my Int @a` / `my %h{Int}`: the declared empty container
long long nowMicros();              // steady_clock microseconds (the gather probe budget)
Value  rtArrayVal(const Value& v);  // list-assignment semantics for `@a = expr` (splice Lists, keep itemized rows)
Value  rtArrayVal(Value&& v);       // rvalue overload: steal a uniquely-owned Slip-free List's buffer instead of copying it
Value  rtListVal(const Value& v);   // …the same copy for a `for` to walk: the elements as the source has them
Value  rtShapedArray(const ValueList& dims, const std::string& declType); // `my @a[3;2]`
void   rtShapedStore(Value& lv, const Value& rhs, const std::string& keepType); // `@a[3;2] = …`
void   rtSpreadArg(ValueList& as, const Value& v, bool argPos); // |x spread into an arg/list being built
Value  rtHyperMethod(Interpreter& I, const Value& inv, const std::string& m, ValueList args); // >>.method
// `$obj."$name"()` / `$obj.$code` / `self!"$name"()`: the method NAME (or the
// Code/type object to call with the invocant) is a run-time value; `prefix` is
// the call form's dispatch-key prefix ("!" private, "^" meta, "" ordinary).
// `.$var(…)` INVOKES what the variable holds: a Str there is no method name
// (X::Method::NotFound, CALL-ME), as `."$name"()` would make it. Both tiers.
const Value& methodVarInvocable(Interpreter& I, const Value& mv);
Value  rtIndirectMethod(Interpreter& I, const Value& inv, const Value& mv, ValueList args,
                        const char* prefix, bool hyper);
Value  rtBindPositional(Interpreter& I, Value rhs, const std::string& name);   // `my @a := …` compiled
Value  rtCapture(ValueList parts, bool many);   // `\(…)` of values, compiled
bool   rtMutName(const std::string& n);   // a mutator rtMutMethod takes
[[noreturn]] void rtArityFail(const ValueList& a, int req, int max, bool unbounded, bool words);   // a compiled routine's arity, checked inline: a named Pair is no positional
inline void rtArityCheck(const ValueList& a, int req, int max, bool unbounded, bool words) { int pos = 0, pr = 0; for (auto& v : a) if (v.t != VT::Pair) pos++; else pr += !v.namedArg; if (pos + pr < req || (!unbounded && pos > max)) rtArityFail(a, req, max, unbounded, words); }
void rtNamesFail(const ValueList& a, const char* takes, const char* must);   // …its named arguments (codegenNamesCheck): an unknown one, a required one missing
inline void rtNamesCheck(const ValueList& a, const char* takes, const char* must) { bool ask = *must; for (size_t i = 0; !ask && i < a.size(); i++) ask = a[i].t == VT::Pair && a[i].namedArg; if (ask) rtNamesFail(a, takes, must); }
inline Value rtTailContained(Value v) { Interpreter::tctx().valContained = true; return v; }   // a block's value read from a container: not sunk
inline Value rtTailBare(Value v) { Interpreter::tctx().valContained = false; return v; }   // a routine's value: the caller sinks it
// …a subscript that REFUSED in this statement never reached a container (evalStmt's refusalsBefore): its Failure is sunk
inline Value rtTailIndex(Value v, unsigned long long before) {
    Interpreter::tctx().valContained = !(g_subscriptRefusals != before && v.t == VT::Hash && v.hashKind == "Failure");
    return v;
}
Value  rtMiscall(Interpreter& I, const std::string& name, const std::string& sigt, const ValueList& args);   // a call that can never bind
Value  rtSlipVal(const Value& v);   // |x as a list element (a List that splices, pre-spread deep)
Value  rtSlipShallow(const Value& v); // |x in value position (one-level splice marker)
void   rtXxAppend(ValueList& out, Value one, bool held = false); // one `xx` replication: a Slip contributes its elements
void   rtXxCountCheck(const Value& count);   // `xx NaN` / `xx -Inf` name no count: X::Numeric::CannotConvert
long long rtXxCount(const Value& count);     // …and as xxRepeat reads it: `xx "b"` is X::Str::Numeric
bool   rtXxBuildsOnDemand(const Value& count, long long n); // past the build cap, or a big Int: generated as read
Value  rtXxOnDemand(const Value& src, const Value& count, bool callable); // …and so built
Value  rtHashLit(const ValueList& items); // { k => v, … } hash constructor
Value  rtNamedPair(const std::string& k, Value v); // k => v as a NAMED call argument
size_t rtPosCount(const ValueList& a, size_t from = 0); // positional-arg count (named pairs excluded)
Value  rtThrowNext(const std::string& label = ""); Value rtThrowLast(const std::string& label = "");
Value  rtThrowRedo(const std::string& label = ""); // expression-position / labelled loop control
Value  rtIndexAdverb(Value& base, const Value& keyIn, bool isHash, const std::string& adverb); // :exists/:delete/…
Value  rtSliceFrom(const Value& base, long long from, bool exFrom); // @a[$i .. *] tail slice
Value  rtRangeVal(const Value& from, const Value& to, bool exFrom, bool exTo); // from..to (string ranges too)
// A Junction argument autothreads a compiled routine's call, as callCallable
// does an interpreted one's: `mask` marks the positional parameters that take
// a junction apart (codegen/Autothread.cpp). An all/none junction threads first.
bool   rtJunctionArg(const ValueList& a, uint64_t mask);
Value  rtAutothread(ValueList& a, uint64_t mask, const std::function<Value(ValueList&)>& f);
std::function<Value(ValueList&)> rtThreaded(uint64_t mask, std::function<Value(ValueList&)> f);
Value  rtPrefixBitNot(const Value& v);   // prefix `+^` (evalUnary's; a non-numeric Str throws)
Value  rtPrefixUpto(const Value& v);     // prefix `^`  (evalUnary's: `^5.5`, a big bound, a Str throws)
int    rtBigRangeStep(const Value& r, Value& cur, bool first); // a BigInt-ended range's next element (Interpreter.cpp)
// argv -> MAIN args (--opt named, rest positional). `scope`, when given, is the
// interpreter whose symbols decide whether a word NAMES an enum value; without
// one only the spellings that need no scope (Bool's four) convert.
ValueList rtMainArgs(const std::vector<std::string>& argv, bool namedAnywhere = false,
                     Interpreter* scope = nullptr);
Value& rtIndexRef(Value& base, const Value& key, bool isHash, const char* stepOp = nullptr);
Value& rtDerefRef(Value& v, bool isHash);   // `@$h[…] = v`: the Array (Hash) $h holds, or X::Assignment::RO
Value* rtRwSource(Value& v, bool isHash, Value& hold);   // native rw loops (Codegen::forStmt): the source container
Value  rtRwKeys(const Value& src);                       // …its keys (indices for an Array)
Value* rtRwSlot(Value& src, const Value& key);           // …one slot by key, nullptr once gone
Value  rtReduce(Interpreter& I, const std::string& op, const Value& list,
                bool operands = false);  // [+] / [*] / … reduction metaop — folds via applyReduce
                                         // (operands: `[Z] $l, $m` — each element is ONE operand)
// Endless operands — an infinite Range (1..Inf / 1..*, which carries the
// ±LLONG_MAX sentinel in its integer endpoints) or a lazy list with no end.
bool isEndlessRange(const Value& v);
bool isEndlessLazy(const Value& v);
size_t lazyViewSource(Interpreter& I, const Value& src, size_t L, size_t need);   // (MethodCallTail.cpp)
size_t reducerArity(const Value& fn);   // (SeqViews.cpp)
// The limit of an endless Range's arithmetic series, which is what `.sum`
// answers: ±Inf, or NaN when the range runs from -Inf all the way to +Inf.
Value endlessRangeSum(const Value& v);
// A reduce over an endless operand: hands back the answer for the operators
// that have one without the elements, and otherwise throws X::Cannot::Lazy.
// Returns false when `v` is not endless at all (the caller folds as usual).
bool endlessReduce(const std::string& op, const Value& v, Value& out);
std::string reducerOpName(const Value& code);   // the engine operator a reducer is, or ""
Value  rtNqpOp(NqpOpc op, ValueList& args);                 // eager `use nqp` leaf ops (interp + codegen)
// (`name`: the bare one, or "@name" for a twin of another sigil. `owner`: the class whose method says `$!attr`; "" for `$.attr`)
Value  rtAttrGet(const Value& self, const std::string& name, const char* owner = "");   // $!attr / $.attr read (codegen)
Value& rtAttrRef(Value& self, const std::string& name, const char* owner = "");         // $!attr write (codegen)
Value  rtAttrNil(const Value& self, const std::string& name, const char* owner, Value v);   // `$!attr = Nil` resets it (codegen)
// …and a store into a constrained one (a type, a `where`, a smiley): the
// interpreter's check (checkAttrParamStore), a value of the type as it is
Value  rtAttrStore(Interpreter& I, const Value& self, const std::string& name, const char* owner, Value v, int fast);
Value  rtElemSuits(Interpreter& I, const Value& home, bool isHash, const char* name, Value v);   // what an atomic store puts in an element
void   rtAttrParam(Interpreter& I, const Value& self, const std::string& pname, const char* owner, const Value& v, bool passed); // `:$!attr` binds (codegen)
Value  rtPairKeyed(const Value& key, Value value);             // `EXPR => v`: a non-Str key stays itself (codegen)
Value  rtPairCurry(const Value& key, const Value& value, bool keyIsVar, bool valueIsVar); // `* => v` curries (Any if not)
Value  rtPairOf(const Value& key, Value value, bool keyIsVar, bool valueIsVar, const std::string* curryText = nullptr);          // …the curry, else rtPairKeyed
Value  rtPairRO(Value p);   // a Pair of a VALUE, not a container: `.value = …` refuses (markPairValueRO)
bool   rtTypeMatch(const Value& v, const std::string& type);    // nominal type check for multi-dispatch (codegen)
bool   objectIsA(const Value& v, const struct ClassInfo* want);   // (BindPlan.cpp) an instance of that class or of one below it
bool   plainOfType(const Value& v, int ty);   // a value that is one of the five lane types and nothing else (PadLayout::typed's code)
// argument-binding helpers used by native codegen for flexible signatures
Value  rtPos(const ValueList& a, size_t idx);        // idx-th positional (non-Pair) arg, or Any
bool   rtHasPos(const ValueList& a, size_t idx);     // is an idx-th positional present?
Value  rtNamed(const ValueList& a, const std::string& key);    // named arg's value, or Any
bool   rtHasNamed(const ValueList& a, const std::string& key); // is a named arg present?
Value  rtSlurpyPos(const ValueList& a, size_t from, bool boxed = false);   // positional args [from..] as an Array (natives boxed)
Value  rtSlurpyPos(Interpreter& I, const ValueList& a, size_t from, bool boxed, char kind);   // …as a `*@`/`+@`/`**@` binds them
Value  rtSlurpyNamed(const ValueList& a, std::initializer_list<std::initializer_list<const char*>> taken = {});   // the named args no parameter before it took, as a Hash
Value  rtCoerceHash(const Value& v);                           // pair/kv list → Hash (`my %h = a=>1,…`)
Value  rtCodeStore(const Value& v, const char* name, bool routineRef);         // `my &f = …`: a Callable, Nil → (Callable) (#301)
Value  rtObjHash(const Value& v);                              // `:{ … }` → object hash (keys keep their type)
// A compiled routine's signature (RtSigParam, Ast.h): attaches the parameter
// list (built once per `ps` table, program lifetime), the routine's name and
// its return type to the callable `c`, and returns it.
Value  rtSig(Value c, const RtSigParam* ps, size_t n, const char* name, const char* retType, unsigned cflags);
bool   rtManyKeySlow(const Value& k);
// `@b[f()] = …`: is the key a slice (Codegen's runtimeSlice)
inline bool rtManyKey(const Value& k) { return (k.t == VT::Array || k.t == VT::Range) && rtManyKeySlow(k); }
ValueList rtSliceKeys(const Value& k);  // …and its keys, for Interpreter::sliceStore
Value  rtPointyVarSlow(Interpreter& I, Value v, char sigil);   // `if X -> $t`: the binder's value (bindPointyVar)
// …applied to the variable in place, a `$` over a value no container holds
// (no Proxy, Array, Hash or Range) only made read-only here
inline void rtPointyBind(Interpreter& I, Value& v, char sigil) {
    if (sigil == '$' && v.t != VT::Hash && v.t != VT::Array && v.t != VT::Range) { v.readonly = true; return; }
    v = rtPointyVarSlow(I, std::move(v), sigil);
}
// A compiled routine's TYPED parameter, bound as the interpreter binds it:
// rtParamOf builds the Param once from its descriptor (program lifetime), and
// rtBindTyped passes an instance of the core type the parameter names (`fast`,
// an RTB_* code) straight through, asking the interpreter about everything
// else. `rt` hands over the runtime interpreter only on that slow path.
const Param& rtParamOf(const RtSigParam& d);
enum : int { RTB_NONE = 0, RTB_INT, RTB_STR, RTB_NUM, RTB_RAT, RTB_BOOL, RTB_MACHINE_INT };
inline bool rtTypedFast(const Value& v, int fast) {
    if (!v.hashKind.empty()) return false;   // a tagged built-in (an Instant, a Blob, …) is not its storage type
    switch (fast) {
        case RTB_INT: return v.t == VT::Int;
        case RTB_STR: return v.t == VT::Str;
        case RTB_NUM: return v.t == VT::Num;
        case RTB_RAT: return v.t == VT::Rat && !v.fatRat();   // (a FatRat is no Rat)
        case RTB_BOOL: return v.t == VT::Bool;
        case RTB_MACHINE_INT: return v.t == VT::Int && !v.big() && !v.x_;   // into `int`: fits, nothing to wrap
        default: return false;
    }
}
inline Value rtAttrStore(Interpreter& I, const Value& self, const char* name, const char* owner, Value v, int fast) {
    if (rtTypedFast(v, fast)) return v;
    return rtAttrStore(I, self, std::string(name), owner, std::move(v), fast);
}
template <class GetRT>
inline Value rtBindTyped(Value v, const Param& p, int fast, GetRT&& rt) {
    if (rtTypedFast(v, fast)) return v;
    return rt().bindTypedParam(std::move(v), p);
}
// `--> T` on a compiled routine's way out (Codegen::retWrap): a value of T as
// it is (rtTypedFast), anything else as the interpreter's routine call checks
// it, on a Callable carrying the type alone, built once per routine
const Callable& rtRetCallable(const char* retType);
// A module routine's `X[k] = v` (Codegen::assignImpl): through a kept List's
// item for a typed variable, checked as `=` into that variable is
struct KeptItem { const Value* proxy = nullptr; const Value* cell = nullptr; };
extern thread_local KeptItem t_keptItem;
Value& rtKeptAssign(Interpreter& I, Value& ref, Value v);
// …and `X[k] op= v`: the result checked, and on a refusal the old value back
struct RtKept {
    const Value* proxy = nullptr; Value old;
    explicit RtKept(Value& r) { if (t_keptItem.cell == &r) { proxy = t_keptItem.proxy; old = r; } t_keptItem = {}; }
    void check(Interpreter& I, Value& r);
};
// …and a store into a compiled `$` variable declared `want`: what conforms as it
// is, inline; a Nil, and everything else, as Interpreter::rtTypedScalarStore has it
inline Value rtTypedStore(Interpreter& I, Value v, int fast, const char* want, const char* nm) {
    if (rtTypedFast(v, fast)) return v;
    return I.rtTypedScalarStore(std::move(v), want, nm);
}
// …and into a `my str $x`
inline Value rtStrStore(Interpreter& I, Value v) {
    if (v.t != VT::Str || v.x_ || !v.hashKind.empty()) I.nativeStrStore(v);
    return v;
}
// …a `my T:D $x`'s or `my T:U $x`'s, before the type's: an Int into a `:D` inline
inline void rtSmileyCheck(Interpreter& I, const Value& v, char sm, const char* want, const char* nm) {
    if (sm == 'D' && v.t == VT::Int && v.hashKind.empty()) return;
    I.rtSmileyStore(v, sm, want, nm);
}
// …and the one value a `where` inlined from a WhateverCode reads for its `*`
// (Codegen::whereTest), as a WhateverCode's body reads its argument list
struct RtOneArg {
    const Value& v;
    size_t size() const { return 1; }
    const Value& operator[](size_t) const { return v; }
};
// --exe: a compiled routine one of whose BLOCKS says `return`. The return
// leaves the routine, through whatever runs the block (`.map`'s own loop,
// interpreted code), so the routine is an interpreter frame for the length of
// the call — the ReturnEx is aimed at its id, by the rules the interpreter's
// own routines keep — and `live` says whether the call is still running: a
// block that outlives it has nothing to return from (rtReturnFrom).
struct RtRoutineFrame {
    ExecContext& t;
    uint64_t id, rf;
    std::shared_ptr<bool> live;
    explicit RtRoutineFrame(Interpreter& I);
    ~RtRoutineFrame();
};
[[noreturn]] void rtReturnFrom(Value v, uint64_t id, const std::shared_ptr<bool>& live);
// --exe: the scope that holds a compiled routine's `$/` and `$!` for one call,
// in a routine whose body can touch either (codegen/MagicScope.cpp). `env` is
// what its blocks go back to, whenever and from wherever they are called.
struct RtMagicScope {
    ExecContext& t;
    std::shared_ptr<Env> env, saved;
    explicit RtMagicScope(Interpreter& I);
    ~RtMagicScope();
};
// …and one of those blocks running: in `home`, its routine's scope (nullptr:
// the mainline's), unless another thread made that, whose `$/` is not this
// one's to write (magicalTop): then in a scope of its own that reads through.
struct RtMagicIn {
    ExecContext& t;
    std::shared_ptr<Env> env, saved;
    bool own = false;
    RtMagicIn(Interpreter& I, const std::shared_ptr<Env>& home);
    ~RtMagicIn();
};
// --exe: a compiled `try` block's body is running (ExecContext::compiledTry)
struct RtTryScope {
    ExecContext& t;
    explicit RtTryScope(ExecContext& c) : t(c) { t.compiledTry++; }
    ~RtTryScope() { t.compiledTry--; }
};
// …and a block that RETURNS a live Failure: the `try` consumes it, as the
// interpreter's does — `$!` is its exception, it is marked handled, and the
// `try` is Nil. False (nothing done) for any other value, a Failure already
// handled (`.so`, `.defined`) among them: that one is the `try`'s value.
bool rtTryFailure(Interpreter& I, Value& r);
bool rtLiveFailure(const Value& r);   // a Failure nothing has handled yet (the interpreter's `try` asks too)
// --exe: a native array declared and filled (arrayStore), `@a = …` into an
// existing container, and `@a[$i] = v` in statement position: a packed
// array's word when it can take one (rtPackedStore), the element's place
// otherwise, as every element store was
Value rtNativeArrayNew(Interpreter& I, const char* type, const char* name, Value rhs, bool dollarSource);
Value rtArrayAssignTo(Interpreter& I, Value& lv, Value rhs, const char* name, bool dollarSource);
Value rtHashAssignTo(Value& lv, Value h);   // `%h = …` compiled (InterpreterCalls.cpp)
Value rtConstPositional(Interpreter& I, Value v);   // `constant @L = …`: a Positional as it is, the rest a List
bool rtPackedStore(Interpreter& I, Value& base, const Value& key, const Value& v);
Value rtElemStoreN(Interpreter& I, Value& base, const Value& key, Value v, char how);
Value bufElemStep(Interpreter& I, Value& buf, Value key, const std::string& op, bool post);   // `$b[1]++`
// A compiled routine's `@` or `%` parameter: what came (when it came) refused as
// the interpreter's binder refuses it, or handed back
Value rtSigilArg(Interpreter& I, const Value& v, const Param& p, bool passed);
// …and whether an array is native (a routine compiled in module mode asks:
// the name it was told is native may be another array's where it runs). A Buf
// counts: its elements are packed words too, stored by rtElemStoreN.
inline bool rtIsBuf(const Value& b) {
    return b.t == VT::Str && !b.hashKind.empty() && (b.hashKind == "Buf" || b.hashKind == "Blob");
}
inline bool rtNatArr(Interpreter& I, const Value& b) {
    return (b.t == VT::Array && !b.ofType().empty() && !I.nativeElemTypeOf(b).empty()) || rtIsBuf(b);
}
Value& rtIndexRef(Value& base, const Value& key, bool isHash, const char* stepOp);
// Whether a compiled element store may write into the element's place and ask
// nothing: an Array or a Hash with no type, shape, default or kind of its own,
// or an undefined value about to become one. (What has a rule of rtIndexRef's
// own, a List, a Pair, a Range, an Int, refuses there.)
RAKUPP_ALWAYS_INLINE bool rtElemPlain(const Value& b, bool isHash) {
    if (b.t == (isHash ? VT::Hash : VT::Array)) return (!b.x_ || (!isHash && b.isList)) && b.hashKind.empty() && !(isHash && b.objKeyed);
    return b.t != VT::Object && b.t != VT::Type && b.t != VT::Hash && b.t != VT::Array && (b.t != VT::Str || b.hashKind.empty());
}
// (a `*-1` key is resolved against the container first)
RAKUPP_ALWAYS_INLINE bool rtElemKeyPlain(const Value& k, bool isHash) { return isHash || (k.t != VT::Code && k.t != VT::Whatever); }
// Room for a Value made only when a container judges the store: a plain one,
// nearly every store, pays for no temporary
struct RtMaybe {
    alignas(Value) unsigned char room[sizeof(Value)];
    bool made = false;
    RtMaybe() {}
    RtMaybe(const RtMaybe&) = delete;
    Value& operator*() { return *reinterpret_cast<Value*>(room); }
    Value& set(Value v) { if (made) **this = std::move(v); else { new (room) Value(std::move(v)); made = true; } return **this; }
    RAKUPP_ALWAYS_INLINE ~RtMaybe() { if (RAKUPP_UNLIKELY(made)) (**this).~Value(); }
};
// `C[k] = v` compiled: `rtElem(RT, C, k, hash?, "C's name") = v`, the value first
struct RtElem {
    Interpreter& I; Value& base; const Value& key; bool isHash; const char* name; RtMaybe out;
    RAKUPP_ALWAYS_INLINE RtElem(Interpreter& i, Value& b, const Value& k, bool h, const char* n) : I(i), base(b), key(k), isHash(h), name(n) {}
    // (a Nil and a Proxy are judged too)
    RAKUPP_ALWAYS_INLINE bool plain(const Value& v) const {
        return rtElemPlain(base, isHash) && v.t != VT::Nil && !(v.t == VT::Hash && !v.hashKind.empty()) && rtElemKeyPlain(key, isHash);
    }
    RAKUPP_ALWAYS_INLINE Value& operator=(Value&& v) {
        if (plain(v)) return rtIndexRef(base, key, isHash, nullptr) = std::move(v);
        return out.set(I.rtElemStore(base, key, isHash, std::move(v), name));
    }
    Value& operator=(const Value& v) { return *this = Value(v); }
    // …in a module routine, through a List's kept item (rtKeptAssign)
    Value& kept(Value v) {
        if (v.t == VT::Nil && rtElemPlain(base, isHash)) v = Value::any();   // (the kept variable's default: keptTypedStore)
        if (!plain(v)) return out.set(I.rtElemStore(base, key, isHash, std::move(v), name));
        t_keptItem = {};
        return rtKeptAssign(I, rtIndexRef(base, key, isHash, nullptr), std::move(v));
    }
};
RAKUPP_ALWAYS_INLINE RtElem rtElem(Interpreter& I, Value& base, const Value& key, bool isHash, const char* name) { return RtElem(I, base, key, isHash, name); }
// …and `C[k] op= v`, `C[k]++`: `r` is the place, or, for a container that
// judges its stores, the element's value, stored by done() or when this goes
struct RtKeyFirst {};
struct RtElemRw {
    Interpreter& I; Value& base; bool isHash; const char* name; bool held = false, direct = false; int live = 0; RtMaybe key, tmp; Value& r;
    RAKUPP_ALWAYS_INLINE RtElemRw(Interpreter& i, Value& b, const Value& k, bool h, const char* n, const char* stepOp = nullptr)
        : I(i), base(b), isHash(h), name(n), r(rtElemPlain(b, h) && rtElemKeyPlain(k, h) ? rtIndexRef(b, k, h, stepOp) : hold(k)) {}
    // (the key first, when making it is code that could move the container:
    // a braced list runs left to right)
    RAKUPP_ALWAYS_INLINE RtElemRw(Interpreter& i, RtKeyFirst, const Value& k, Value& b, bool h, const char* n, const char* stepOp = nullptr)
        : RtElemRw(i, b, k, h, n, stepOp) {}
    RtElemRw(const RtElemRw&) = delete;
    Value& hold(const Value& k);                // (out of line: InterpreterCalls.cpp)
    Value& store();
    RAKUPP_ALWAYS_INLINE Value& done() { return RAKUPP_UNLIKELY(held) ? store() : r; }   // the store now, and what the element then is
    RAKUPP_ALWAYS_INLINE ~RtElemRw() noexcept(false) { if (RAKUPP_UNLIKELY(held) && std::uncaught_exceptions() == live) store(); }
};
// `C[k] op= EXPR` where EXPR is code that may reach C: grow it, clear it, put
// another in its place, or never come back. The key is taken first, and a
// handle on the container; then EXPR runs; only then is the element looked up,
// and what the operator made of it stored through the container. An element
// EXPR took away is not put back. (InterpreterCalls.cpp)
struct RtElemOp {
    Interpreter& I; const char* op; const char* name; bool isHash, had = false, held = false; Value& key; Value home;
    RtElemOp(Interpreter& i, const char* o, const Value& base, Value& k, bool h, const char* n);   // (a `*-1` in k is resolved there)
    Value get(const Value& base);
    Value put(Value& base, Value v);
    Value arith(Value& base, const Value& v);
    bool keeps(const Value& base, Value& cur);   // `//=`, `||=`, `&&=`: the element stays as it is
};
void rtOpApply(const char* op, Value& dst, const Value& v);
// A number or a Str, whose definedness and truth nothing of the program's decides
RAKUPP_ALWAYS_INLINE bool rtOwnTruth(const Value& v) { return (v.t == VT::Int || v.t == VT::Str || v.t == VT::Num || v.t == VT::Bool) && v.pk_ == PK::None && v.hashKind.empty(); }
RAKUPP_ALWAYS_INLINE bool rtDefinedQ(Interpreter& I, const Value& v) { return rtOwnTruth(v) || (v.t != VT::Any && I.topicDefined(v)); }
// The element a container with nothing to ask has under the key, or null
Value* rtPlainSlot(const Value& b, const Value& key, bool isHash);
// The container an inner subscript names, read and not made: an undefined
// value when there is none yet, null when only the place itself can say
const Value* rtElemPeek(const Value* base, const Value& key, bool isHash);
template<class P, class F> Value rtElemOp(Interpreter& I, const char* op, const Value* peek, P&& place, Value& key, bool isHash, const char* name, F&& rhs) {
    RtElemOp e(I, op, peek ? *peek : place(), key, isHash, name);
    Value v = rhs();
    if (RAKUPP_UNLIKELY(v.t == VT::Hash)) v = rtElemValue(std::move(v));
    return e.arith(e.held ? e.home : place(), v);
}
template<class P, class F> Value rtElemCond(Interpreter& I, const char* op, const Value* peek, P&& place, Value& key, bool isHash, const char* name, F&& rhs) {
    if (peek)   // (the memo's hit: no more than the look)
        if (const Value* p = rtPlainSlot(*peek, key, isHash); p && rtOwnTruth(*p) && (op[0] == '/' || I.boolify(*p) == (op[0] == '|'))) return *p;
    RtElemOp e(I, op, peek ? *peek : place(), key, isHash, name);
    Value v;
    if (e.keeps(e.held ? e.home : peek ? *peek : place(), v)) return v;
    v = rtItemized(rtElemValue(rhs()));
    return e.put(e.held ? e.home : place(), std::move(v));
}
// `@a[ix()] .= m` where ix() answers a list: `apply` over the slice, stored a value
// an element (sliceTake's rule). False when the key is one element's. (InterpreterOperators.cpp)
bool rtSliceTake(Interpreter& I, Value& base, const Value& key, bool isHash, const char* name, const std::function<void(Value&)>& apply, Value& out);
// …through `apply(element, right side)`: the program's own operator, `.= m`
template<class P, class F, class G> Value rtElemVia(Interpreter& I, const char* op, const Value* peek, P&& place, Value& key, bool isHash, const char* name, F&& rhs, G&& apply) {
    if (RAKUPP_UNLIKELY(key.t == VT::Array || key.t == VT::Range) && op[0] == '.')
        if (Value out; rtSliceTake(I, place(), key, isHash, name, [&](Value& s) { apply(s, Value()); }, out)) return out;
    RtElemOp e(I, op, peek ? *peek : place(), key, isHash, name);
    const Value v = rhs();
    Value cur = e.get(e.held ? e.home : place());
    apply(cur, v);
    return e.put(e.held ? e.home : place(), std::move(cur));
}
// …and `@a[$i; $j] op= EXPR`, through AT-POS and ASSIGN-POS
template<class F> Value rtDimsOp(Interpreter& I, const char* op, Value base, ValueList at, F&& rhs) {
    const bool cond = op[0] == '|' || op[0] == '&' || (op[0] == '/' && op[1]);
    Value v, cur;
    if (!cond) v = rtElemValue(rhs());
    cur = I.methodCall(base, "AT-POS", at);
    if (!cond) rtOpApply(op, cur, v);
    else if (op[0] == '/' ? rtDefinedQ(I, cur) : I.boolify(cur) == (op[0] == '|')) return cur;
    else cur = rtItemized(rtElemValue(rhs()));
    at.push_back(cur);
    I.methodCall(base, "ASSIGN-POS", std::move(at));
    return cur;
}
// A variable on the right of an `op=`: itself, or what its Proxy answers
inline const Value& rtFetched(const Value& v, RtMaybe& room) { return RAKUPP_UNLIKELY(v.t == VT::Hash && !v.hashKind.empty()) ? room.set(rtStoredOf(v)) : v; }
inline void rtIndexStore(Interpreter& I, Value& base, const Value& key, Value v) {
    if (base.pk_ == PK::Packed && rtPackedStore(I, base, key, v)) return;
    rtElemStoreN(I, base, key, std::move(v), '=');
}
// …and `@a[$i]` read from one: the word, while the array is packed and the
// subscript a machine Int in range (the Value the element unpacks to,
// PackedArr::at), without unpacking it, which sends every read after it the
// long way; anything else as rtIndexGet. (Codegen asks for these two only
// for an array declared native: an ordinary one pays nothing for them.)
Value rtIndexGet(const Value& base, const Value& key, bool isHash);
Value junctionSubscript(Interpreter& I, const Value& base, const Value& key, bool isHash);   // (InterpreterCore.cpp)
bool  rtScalarAsListBase(const Value& base);   // (InterpreterBinding.cpp)
Value rtUndefBoundIndex(const Value& base, const Value& key);   // (InterpreterBinding.cpp)
// …of a subscript whose base is a variable or an element: an undefined type
// object there is an empty container, every index (Any), as the interpreter's
// scalarAsListIndex has it for such a base (`my Int $x; $x[0]`)
inline Value rtIndexGetC(const Value& base, const Value& key, bool isHash) {
    if (!isHash && base.t == VT::Type && base.enumName().empty()) return rtIndexGet(Value::any(), key, false);
    return rtIndexGet(base, key, isHash);
}
// …and of one whose base is a read-only variable, a value BOUND (a parameter,
// a pointy block's variable): an undefined one is the one-item list a bare
// type object is, `sub f($x) { $x[1] }; f(Any)` a Failure
inline Value rtIndexGetB(const Value& base, const Value& key, bool isHash) {
    if (!isHash && (base.t == VT::Any || (base.t == VT::Type && base.enumName().empty())))
        return rtUndefBoundIndex(base, key);
    return rtIndexGet(base, key, isHash);
}
// `my @a = …` compiled: an untyped Array of plain Nums packs itself (selfPack).
// One of plain Ints does not, here: compiled code has no lane for an Int word.
inline Value rtSelfPack(Value v) { selfPack(v, false); return v; }
// …`@a[$i] = v;` into one: the word, when v is a plain Num in range (rtPackedStore)
inline bool rtSelfPackedStore(Interpreter& I, Value& base, const Value& key, const Value& v) {
    return base.pk_ == PK::Packed && base.packedLive() && base.packed()->selfPacked && rtPackedStore(I, base, key, v);
}
// -O unboxed loop lanes: a packed Num array's words, read (and with `write`
// stored) in place while a lane runs. Nothing in a lane calls out, so nothing
// there can unpack, grow or replace the array; a worker thread could, so none
// may be running.
inline bool rtNumWords(Interpreter& I, const Value& a, int64_t*& p, size_t& n, bool write) {
    if (a.t != VT::Array || a.pk_ != PK::Packed || !a.packedLive() || !a.hashKind.empty() || a.elemDefault() ||
        (write && a.readonly) || (I.parallelMode_ && I.liveWorkers_.load(std::memory_order_acquire) > 0))
        return false;
    PackedArr* pa = a.packed();
    if (!pa->isNum) return false;
    p = pa->w.data(); n = pa->w.size();
    return true;
}
inline double rtWordN(const int64_t* p, long long i) { double d; std::memcpy(&d, p + i, 8); return d; }
inline void rtSetWordN(int64_t* p, long long i, double d) { std::memcpy(p + i, &d, 8); }
// …and what a lane's stores overwrote, for a bail to put back before the boxed
// loop runs from the lane's entry: a log of words until it holds a sixteenth as
// many entries as the arrays it covers hold words, then a copy of each as it was
// at the entry (IntKernel's undo has the same two forms). Copying a word costs
// a fraction of logging one, so the copy pays well before the log matches the
// arrays: a loop storing each of 10M elements once logged all of them and never
// switched (32 ms a pass; 30 switching at half; 16-22 at a sixteenth), while a
// loop storing a few elements of a big array still only logs.
struct RtWordUndo {
    struct Arr { int64_t* p; size_t n; std::vector<int64_t> saved; };
    std::vector<Arr> arrs;
    std::vector<std::pair<int64_t*, int64_t>> log;
    size_t cap = 0;
    bool whole = false;
    void add(int64_t* p, size_t n) { arrs.push_back({p, n, {}}); cap += n; }
    void note(int64_t* w) {
        if (whole) return;
        log.emplace_back(w, *w);
        if (log.size() * 16 <= cap) return;
        if (arrs.size() > 8) {   // (a shaped array's rows, a loop kernel's: taken back, copied and done again, as a search of them all for each entry would not end)
            for (auto it = log.rbegin(); it != log.rend(); ++it) std::swap(*it->first, it->second);
            for (auto& a : arrs) a.saved.assign(a.p, a.p + a.n);
            for (auto& e : log) *e.first = e.second;
            log.clear();
            whole = true;
            return;
        }
        for (auto& a : arrs) a.saved.assign(a.p, a.p + a.n);
        for (auto it = log.rbegin(); it != log.rend(); ++it)
            for (auto& a : arrs) if (it->first >= a.p && it->first < a.p + a.n) a.saved[it->first - a.p] = it->second;
        log.clear();
        whole = true;
    }
    void undo() {
        if (whole) { for (auto& a : arrs) std::copy(a.saved.begin(), a.saved.end(), a.p); return; }
        for (auto it = log.rbegin(); it != log.rend(); ++it) *it->first = it->second;
    }
};
inline Value rtIndexGetP(const Value& base, const Value& key) {
    if (base.pk_ == PK::Packed && key.t == VT::Int && base.t == VT::Array && base.packedLive() && !key.big() &&
        key.hashKind.empty() && key.enumName().empty() && base.hashKind.empty() && !base.elemDefault()) {
        const PackedArr* pa = base.packed();
        if (key.i >= 0 && key.i < (long long)pa->w.size()) return pa->at((size_t)key.i);
    }
    return rtIndexGet(base, key, false);
}
// --exe multi dispatch (Codegen's multiDef and method dispatchers): a NATIVE
// parameter's guard — the argument is a native of the parameter's family, 'i'
// a signed int, 'u' an unsigned one, 'n' a num, and a boxed value is none, as
// scoreCandidate has it
inline bool rtNatArg(const Value& v, char k) {
    if (k == 'n') return v.t == VT::Num && v.natBits() && v.natFloat;
    return v.t == VT::Int && v.natBits() && !v.natFloat && v.natSigned == (k == 'i');
}
// …and an element of a native array handed to a routine, or kept by a List
// literal: the native it holds, as the interpreter's nativeIndexTag gives it
inline Value rtNatElem(Interpreter& I, const Value& arr, Value v) {
    if ((v.t == VT::Int || v.t == VT::Num) && !v.natBits())
        if (const Value* a = arr.deref(); a && a->t == VT::Array && !a->ofType().empty()) I.nativeElemsTag(*a, v);
    return v;
}
// --exe `++` / `--`: a plain Int steps inline, anything else as the interpreter
// steps it (Interpreter::stepValue: a Str's succ, Bool, a class's succ/pred)
// --exe multi dispatch guards: the idx-th positional argument by reference
// (rtPos copies it), and a literal parameter's test, inline for the plain Int
// or Str it usually is and `eqv` for anything else
inline const Value& rtPosC(const ValueList& a, size_t idx) {
    static const Value kAny = Value::any();
    size_t p = 0;
    for (auto& v : a) { if (v.t == VT::Pair && v.namedArg) continue; if (p++ == idx) return v; }
    return kAny;
}
// (a literal parameter takes what conforms to the literal's type and equals
// it: `multi h(1)` takes True and <1>, not 1.0 — Interpreter::literalAccepts)
template <class GetRT>
inline bool rtLitInt(const Value& v, long long n, GetRT&& rt) {
    if (v.t == VT::Int && !v.big() && v.enumName().empty() && v.hashKind.empty() && !v.natBits()) return v.i == n;
    if (v.t == VT::Bool) return (v.b ? 1 : 0) == n;
    return rt().literalAccepts(Value::integer(n), v);
}
template <class GetRT>
inline bool rtLitStr(const Value& v, const std::string& s, GetRT&& rt) {
    if (v.t == VT::Str && v.enumName().empty() && v.hashKind.empty()) return v.s.str() == s;
    return rt().literalAccepts(Value::str(s), v);
}
// …and what a POSTFIX one yields for an undefined Bool or Num: the type's
// zero (S03), not the type object
inline Value rtStepOld(Value o) {
    if (o.t == VT::Type && o.s == "Bool") return Value::boolean(false);
    if (o.t == VT::Type && o.s == "Num") return Value::number(0.0);
    return o;
}
// --exe: after a write into an element of a list of an Array's elements
// (ElemView), the list copied back into the array (Codegen's viewSyncWrap)
void rtViewSyncSlow(const Value& base);
// (the assignment's own result passes straight through — no copy of it)
template <class T>
inline T&& rtViewSync(const Value& base, T&& r) {
    if (base.elemView()) rtViewSyncSlow(base);
    return std::forward<T>(r);
}
// Applies, when it goes out of scope, the ElemView mirror an element write
// left (ExecContext::viewMirrorArr): whatever the target holds by then.
struct ViewMirrorWrite {
    PRef<ValueList> arr; size_t idx = 0; const Value* lv = nullptr;
    ~ViewMirrorWrite() { if (arr && lv && idx < arr->size()) (*arr)[idx] = *lv; }
};
template <class GetRT>
inline Value rtStep(const Value& v, bool up, GetRT&& rt) {
    long long z;
    if (v.t == VT::Int && !v.big() && !v.natBits() && v.enumName().empty() &&
        !(up ? rakupp::add_ovf(v.i, 1, &z) : rakupp::sub_ovf(v.i, 1, &z)))
        return Value::integer(z);
    return rt().stepValue(v, up);
}

// IO::Spec::{Unix,QNX,Win32,Cygwin} class-method dispatch — pure path-string
// algorithms. Returns true (and sets `out`) when (cls, m) is handled.
bool ioSpecMethod(Interpreter& I, const std::string& cls, const std::string& m, ValueList& args, Value& out);

// Proleptic-Gregorian day count <-> civil date (for Date arithmetic).
long long civilToDays(long long y, long long m, long long d);
void daysToCivil(long long z, long long& y, long long& m, long long& d);
// Build a Date hash (hashKind="Date") from a day count. `from`, when given, is
// the Date this one is DERIVED from (.succ, .later, `+ 1`, Range iteration, …)
// and donates its `:formatter` — Rakudo carries the formatter across every such
// step, so a formatted Date stays formatted for its whole walk.
Value makeDate(long long days, const Value* from = nullptr);
// Numeric value of a Date (daycount) / DateTime (posix instant) — how Dateish
// numifies in Rakudo, and what `==`/`<`/`+` on them compare.
double dateNumeric(const Value& v);

} // namespace rakupp
