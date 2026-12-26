#pragma once
// Helpers shared between Builtins.cpp and the method-dispatch segments split out
// of it (MethodCallTail.cpp, …). They were file-static in Builtins.cpp; splitting
// that file is what forced them into a header. Internal to the implementation —
// nothing outside src/ should include this.
#include "Value.h"
#include "RaceDetector.h"   // RaceMutex: the Supplier mutex is a sync edge
#if !defined(_WIN32)
#include <sys/wait.h>
#include <fcntl.h>   // AT_FDCWD, for the statx(2) birth time below
#include <unistd.h>
#endif
#if defined(__linux__)
#include <sys/syscall.h>   // SYS_statx, ditto
#endif
#include <sys/stat.h>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <set>

namespace rakupp {
class Interpreter;
// $*KERNEL.total-memory / .free-memory (bytes) and .cpu-usage (µs) — HostResources.cpp
long long hostTotalMemory();
long long hostFreeMemory();
long long processCpuMicros();
void processRUsage(long long (&f)[18]);
// Rakudo's own methods of Kernel, Distro and VM: 1 one of them, -1 not, 0 not one of these types
int systemicHasMethod(const std::string& type, const std::string& method);
const std::set<std::string>* systemicMethods(const std::string& type);   // null: not one of them
std::string hostMachine(bool arch);   // $*KERNEL.hardware (uname -m) / .arch (uname -p)
// A promise's `.then` continuations, taken from its state under that state's
// lock and run when this goes out of scope. Declared BEFORE any lock the
// settler takes, they run once every lock is let go. A `react`'s
// `whenever $p` is one of them: a Channel's `.closed` that only set `done`
// and woke the condition variable reached `await`, never `whenever`
// (rakudo#4853).
struct ThensAfter {
    std::vector<std::function<void()>> v;
    void take(std::vector<std::function<void()>>& thens) {
        for (auto& f : thens) v.push_back(std::move(f));
        thens.clear();
    }
    ~ThensAfter() { for (auto& f : v) { try { f(); } catch (...) {} } }
};
// A `:w`/`:a` file handle's descriptor: `.close` closes it, and so does the
// last Value holding it, for a handle that is dropped unclosed
struct WriteFd {
    int fd;
    explicit WriteFd(int f) : fd(f) {}
#if !defined(_WIN32)
    ~WriteFd() { if (fd >= 0) ::close(fd); }
#endif
};
// A custom Real numifies through its own `.Bridge`/`.Numeric` — see BuiltinsSupply.cpp.
double numValueOf(Interpreter& I, const Value& v);

// An Instant in this engine is POSIX plus the ten pre-1972 leap seconds:
// `Instant.from-posix` adds them and `.to-posix` takes them back off. Every
// producer of an Instant — `now`, `DateTime.Instant` — has to add them too, or
// the pair does not round-trip (BSON::Simple encodes datetimes through exactly
// that pair, and every timestamp came out ten seconds early).
inline constexpr double kInstantEpochOffset = 10.0;

// …and every leap second since. An Instant is TAI: POSIX + 10 + the leap
// seconds inserted before it, as Rakudo keeps it. These are the POSIX times of
// the midnight FOLLOWING each inserted second — the one POSIX reading two UTC
// moments share (Rakudo::Internals' leap-second-posix list).
inline constexpr long long kLeapSecondPosix[] = {
      78796800,   94694400,  126230400,  157766400,  189302400,  220924800,
     252460800,  283996800,  315532800,  362793600,  394329600,  425865600,
     489024000,  567993600,  631152000,  662688000,  709948800,  741484800,
     773020800,  820454400,  867715200,  915148800, 1136073600, 1230768000,
    1341100800, 1435708800, 1483228800 };

// TAI − POSIX for the POSIX second `p` (Instant.from-posix). A `p` that IS one
// of the shared readings means the midnight after the leap second, unless
// `preferLeap` asks for the leap second itself (23:59:60).
inline long long taiOffsetForPosix(long long p, bool preferLeap = false) {
    long long off = 10;
    for (long long lp : kLeapSecondPosix) {
        if (lp < p) { off++; continue; }
        if (lp == p && !preferLeap) off++;
        break;
    }
    return off;
}

// The inverse (Instant.to-posix) for a TAI whose floor is `n`: the offset to
// take off, and whether that instant falls inside a leap second.
inline long long posixOffsetForTai(long long n, bool& inLeap) {
    long long off = 10; inLeap = false;
    for (long long lp : kLeapSecondPosix) {   // `lp + off`, not `n - off`: n may be near LLONG_MIN
        if (lp + off < n) { off++; continue; }
        inLeap = (n == lp + off);
        return off;
    }
    return off;
}

// floor() of a seconds count as a long long, clamped: the leap table only needs
// to know which side of 1972..2017 a far-away instant falls on
inline long long floorSecsLL(double x) {
    if (!(x == x)) return 0;
    if (x <= -9.2e18) return -9200000000000000000LL;
    if (x >= 9.2e18) return 9200000000000000000LL;
    return (long long)std::floor(x);
}

// Is `y-m-d` a day that ended in a leap second (23:59:60 UTC exists on it)?
inline bool isLeapSecondDate(long long y, long long m, long long d) {
    // days-from-civil (Howard Hinnant), inlined to keep this header free-standing
    long long yy = y - (m <= 2);
    long long era = (yy >= 0 ? yy : yy - 399) / 400;
    long long yoe = yy - era * 400;
    long long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long next = (era * 146097 + doe - 719468 + 1) * 86400;   // the following midnight
    for (long long lp : kLeapSecondPosix) if (lp == next) return true;
    return false;
}

// Seconds since the epoch, on the same clock the `now` term reads (so timer
// promises and `now` arithmetic can't disagree — by a truncated fraction, or by
// the offset above: `sleep-until(now - 5)` compares against this).
inline double epochNowSecs() {
    double p = std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
    return p + (double)taiOffsetForPosix((long long)std::floor(p));
}

// Seconds on that same clock for a user-supplied POINT IN TIME — the argument of
// `sleep-until`, `Promise.at`, `Scheduler.cue(:at)`. An Instant already carries
// the offset (it is what `now` returned); a DateTime's numeric value is raw
// POSIX, and only `.Instant` adds it. Comparing a DateTime straight against
// epochNowSecs() therefore put every DateTime target kInstantEpochOffset seconds
// in the PAST: `sleep-until(DateTime)` returned False without waiting and
// `Promise.at(DateTime)` fired immediately, while the Instant spelling of the
// same moment worked — so the two disagreed by ten seconds with nothing to show
// which was wrong. Roast caught the first (S29-context/sleep.t); the second is
// covered by t/regression/datetime-timer-clock.raku.
inline double instantSecsOf(const Value& v) {
    double s = v.toNum();
    if (v.hashKind == "DateTime") s += (double)taiOffsetForPosix((long long)std::floor(s));
    return s;
}

// Remaining delay, in seconds, of a timer Promise (hashKind "Promise", kind
// "timer"). Negative means the fire time has passed. Promise.in/.at stamp the
// absolute fire time as `fires_at` at CREATION, so a timer consumed late (a
// `whenever` armed after the promise was made, an `await` reached mid-program)
// waits only the remainder — and Promise.at's absolute instant is never
// mistaken for a relative delay. `seconds` (relative, from consumption) is the
// fallback for a timer hash made without a stamp.
inline double timerRemainingSecs(const Value& p) {
    auto f = p.hash()->find("fires_at");
    if (f != p.hash()->end()) return f->second.toNum() - epochNowSecs();
    auto s = p.hash()->find("seconds");
    return s != p.hash()->end() ? s->second.toNum() : 0.0;
}

// A file's BIRTH time in raw POSIX seconds, or false where there is none to
// read. `struct stat` has no field for it on Linux — only statx(2) carries it —
// and the `.created` method papered over that by reading st_mtim, which made
// `.created` a second name for `.modified`: it moved every time the file was
// written. nqp::stat's CREATETIME answered 0 on that same platform, so the two
// spellings of one question disagreed with each other. Both read this now.
// `st` is the caller's already-taken stat, used where the birth time rides in it
// — a template because Windows hands us a `struct ::_stat64` and POSIX a
// `struct stat`, and this is called with both.
template <class StatT>
inline bool fileBirthSecs(const std::string& path, const StatT& st, double& out) {
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__)
    (void)path;
    if (st.st_birthtimespec.tv_sec <= 0) return false; // a filesystem that keeps none
    out = (double)st.st_birthtimespec.tv_sec + (double)st.st_birthtimespec.tv_nsec / 1e9;
    return true;
#elif defined(__OpenBSD__)
    // OpenBSD keeps it in the reserved namespace: __st_birthtime is the one alias
    // its headers define under EVERY feature-test combination (plain st_birthtime
    // does not exist there), and it carries seconds only.
    (void)path;
    if (st.__st_birthtime <= 0) return false;
    out = (double)st.__st_birthtime;
    return true;
#elif defined(__linux__) && !defined(__EMSCRIPTEN__) && defined(STATX_BTIME) && defined(SYS_statx)
    (void)st;
    // The system call, not glibc's statx() wrapper: the wrapper is glibc 2.28's,
    // and it was the one symbol that held the Linux release at a 2.28 floor —
    // without it the binary needs 2.18 (tools/floor-gate.raku). A kernel older
    // than 4.11 answers ENOSYS, the same "no birth time" as a filesystem that
    // keeps none; the wrapper's own fallback came to that answer too.
    struct statx stx;
    if (::syscall(SYS_statx, AT_FDCWD, path.c_str(), AT_STATX_SYNC_AS_STAT, STATX_BTIME, &stx) != 0) return false;
    // ext4/xfs/btrfs keep a birth time; older filesystems and NFS do not, and say
    // so by leaving the bit out of the answered mask rather than by failing.
    if (!(stx.stx_mask & STATX_BTIME)) return false;
    out = (double)stx.stx_btime.tv_sec + (double)stx.stx_btime.tv_nsec / 1e9;
    return true;
#elif defined(_WIN32)
    // The CRT spells the creation time st_ctime on Windows — there is no change
    // time there — so unlike Linux the birth time does ride in the caller's stat.
    (void)path;
    if (st.st_ctime <= 0) return false;
    out = (double)st.st_ctime;
    return true;
#else
  #if defined(__linux__) && !defined(__EMSCRIPTEN__)
    // Reaching here on Linux means <sys/stat.h> offered no STATX_BTIME (or
    // <sys/syscall.h> no SYS_statx), so
    // `.created` degrades to 0 everywhere on this build. That is a legal answer,
    // which is exactly why it needs saying out loud: the regression case for the
    // birth time accepts 0 (a filesystem may genuinely keep none), so a build
    // that lost statx would go green while testing nothing.
    #warning "no statx(2) STATX_BTIME here: IO::Path.created will answer 0 on this build"
  #endif
    (void)path; (void)st; (void)out;
    return false;
#endif
}

// The next LOGICAL NEWLINE in a UTF-8 string at or after `from`, as (offset,
// length), or (npos, 0) when there is none. Raku's `.lines` breaks on the whole
// Unicode set — LF, CR, CRLF, FF, VT, NEL, LS, PS — not just "\n" and "\r\n";
// a FILE's `.lines` does not (its nl-in is ["\n", "\r\n"]), so this is for the
// Str/Supply side only.
std::pair<size_t, size_t> nextLogicalNewline(const std::string& s, size_t from);
// How many trailing bytes of `s` might still grow into a newline if more text
// arrives: a lone "\r" (could become "\r\n"), or a truncated NEL/LS/PS lead.
// A stream splitter must hold these back; 0 when the tail is unambiguous.
size_t danglingNewlinePrefix(const std::string& s);

std::shared_ptr<Value> baggyKey(const Value& v);
size_t graphemeToByte(const std::string& s, long long chars);   // byte offset of grapheme `chars`
void refuseStrOnlyOnBlob(Interpreter& I, const Value& inv, const std::string& m); // `$buf.uc` dies (MethodCallPart3.cpp)
Value inetSocketRead(Interpreter& I, const Value& sock, const std::string& m, const ValueList& args); // INET .recv/.read (BuiltinsSupply.cpp)
size_t codeArity(const Value& code);
std::string cpToUtf8(uint32_t cp);
std::string joinValues(const ValueList& items, const std::string& sep);
Value makeInfArray(long long start);
std::string markFold(const std::string& in);
ValueList toList(const Value& v);
bool opaqueHashKind(const IStr& k); // an engine object kept in a hash: one item (Value.cpp)
// NativeCall's types live in NativeCall::Types, and their `.^name` and a type
// object's `.raku` say so; typeName() keeps the short name every check uses
inline std::string ncQualifiedName(const std::string& n) {
    if (n == "Pointer" || n.rfind("Pointer[", 0) == 0 || n == "CArray" || n.rfind("CArray[", 0) == 0)
        return "NativeCall::Types::" + n;
    return n;
}
// A HOLE of an `is default(v)` array reads as v, and one of a TYPED array as
// its element type (`my Int @a; @a[2] = 1` lists Int, Int, 1): replace the
// unset slots of a snapshot `items` taken from `arr`.
Value typedElemDefault(const Value& base);
inline void fillArrayHoles(const Value& arr, ValueList& items) {
    if (arr.t != VT::Array) return;
    if (arr.elemDefault()) {
        for (auto& e : items) if (e.isHole()) e = *arr.elemDefault();
        return;
    }
    if (arr.ofType().empty() || !std::isupper((unsigned char)arr.ofType()[0])) return;
    Value d; bool have = false;
    for (auto& e : items)
        if (e.isHole()) { if (!have) { d = typedElemDefault(arr); have = true; } e = d; }
}
// A Nil STORED into an element is the container's default: `is default(v)`, else
// the element type's own (a type object, a native's zero), else Any. EVERY route
// that stores into an Array asks this (InterpreterCore.cpp): assignment, a slice,
// push/unshift/append/prepend as methods and as subs, ASSIGN-POS, Array.new,
// `.Array`, an attribute. (t/siblings/families/stored-nil-elements.txt.)
Value nilElemDefault(const Value& v, const Value& container);
inline void nilElemsToDefault(ValueList& items, const Value& container) {   // (…and an Array or a Hash is an item there: elementItem)
    for (auto& e : items) { if (e.t == VT::Nil) e = nilElemDefault(e, container); else elementItem(e); }
}
// A negative (or int64-overflowing) START POSITION for a string search is out of
// range: a returned X::OutOfRange Failure naming the method (Str sheet ST-27).
Value outOfRangePos(Interpreter& I, const std::string& method, const Value& got,
                    const std::string& subject);
Value outOfRangePos(Interpreter& I, const std::string& method, const Value& got, long long chars);
std::vector<uint32_t> utf8cp(std::string_view s);
long long strDistance(const std::string& before, const std::string& after);
// Leading ASCII bytes of `s`, capped at `limit`; over such a run a codepoint
// index and a byte index are the same thing, so utf8cp() can be skipped.
size_t asciiRun(std::string_view s, size_t limit);
bool allAscii(std::string_view s);
// True when a byte index into `s` is also a grapheme index — ASCII and CR-free,
// so Raku's grapheme-indexed string methods can work on bytes without decoding.
bool byteIsGraphemeIndex(std::string_view s);
bool atGraphemeBoundary(std::string_view s, size_t p);                       // Builtins.cpp
size_t graphemeFind(std::string_view hay, std::string_view ndl, size_t from); // find on cluster boundaries
// The GRAPHEME offset of byte `b` in a Match's subject (its ext(), the string
// every Match of one parse or one :g search shares) — what .from/.to/.pos say.
// Past a short prefix the subject's table is built once and kept per thread,
// so reading .from on every node of a parse is not quadratic (#140).
long long subjectGraphemeOffset(const std::shared_ptr<void>& subject, size_t b);
// The subject a Match of `s` reports as its .orig, WITHOUT a copy of the text:
// a long string's body is shared and immutable, so the Match holds the body.
// One per thread is remembered, so every Match of one string shares a subject
// (and subjectGraphemeOffset's table for it). Nobody writes through it.
std::shared_ptr<std::string> sharedSubject(const CowStr& s);
// The cached forms: same answers, memoized on a long string's immutable body.
// The scanning ops call these once per character examined, so the difference
// between memoized and not is the difference between a linear tokenizer and a
// quadratic one. See the definitions in Builtins.cpp.
// One stripe per Supplier, serializing emit/done/quit and tap registration.
// Shared so `Supply.wait` can read the supplier's completion state without
// racing an emit on another thread. Defined in Builtins.cpp.
RaceMutex& supplierMutex(const void* key);
// The lock a Supplier-fed tap record is read under: its supplier's
// (supplierMutex), named by the key tapSupply stamps on the record. Empty for a
// record no supplier feeds. Every write to such a record, and every read of it
// off the emit fan-out, holds this — an unlocked insert can rehash the record
// under a fan-out on another thread. Defined in BuiltinsSupply.cpp.
std::unique_lock<RaceMutex> lockTapRecord(const ValueMap& rec);
// Stamp that key on a record about to join `sup`'s taps (before it is shared).
void stampTapRecord(ValueMap& rec, const ValueMap* sup);

bool cowAllAscii(const CowStr& s);
bool cowByteIsGraphemeIndex(const CowStr& s);
long long cowGraphemeCount(const CowStr& s);
// Byte-offset tables for positional ops on non-ASCII promoted strings (one
// entry per codepoint / per grapheme, +end sentinel), cached on the body.
// nullptr for short (unpromoted) strings — rescanning those is free.
const std::vector<uint32_t>* cowCpIndex(const CowStr& s);
const std::vector<uint32_t>* cowGraphemeIndex(const CowStr& s);
uint32_t cpAtByte(std::string_view s, size_t b); // decode ONE codepoint at byte b

bool deepEq(const Value& a, const Value& b);
bool matcherAccepts(Interpreter& I, const Value& v, const Value& mt);
bool whichIsObjAt(const Value& v);   // .WHICH is an ObjAt (identity) rather than a ValueObjAt
// What an element ASSIGNMENT stores: an Array or a Hash goes into the slot's
// Scalar, so it reads back itemized — `@a[$i] = [1]` and `%h<k> = [1]` have
// always done this, and the method spellings ASSIGN-POS / ASSIGN-KEY do too
// (Hash::Ordered stores every value through them). A Proxy names a container
// and is left as it is.
inline Value rtElementItem(Value v) { elementItem(v); return v; }   // (Value.h: the one rule for a stored element)
bool exprNamesContainer(const Expr* e); // does this expression name a container? (Pair value binding)
std::string objHashIndex(const Value& k); // payload index for one key of an object hash
bool predAnswerTruthy(Interpreter& I, const Value& res, const Value& elem);
uint32_t toLowerCp(uint32_t c);
// `:smartcase` (6.e) folds case only when the needle carries none of its own:
// a needle spelled in lower case matches either case, one with a capital in it
// means that spelling exactly. "Does it carry case" is "does folding change it",
// which is the same question the fold already answers.
bool strHasNoUpper(std::string_view s);
// Unicode whitespace, the `\s` set: category Z plus the ASCII controls Raku
// counts (tab, LF, VT, FF, CR) and NEL. `.words` and friends split on this —
// `std::istream >>` only knows the C locale's ASCII notion of it.
bool uniIsSpaceCp(uint32_t cp);
// A Junction value: an Array tagged with its kind. Declared here because both the
// interpreter and the method dispatcher have to ask.
bool isJunction(const Value& v);
bool isEnumTypeObject(const Value& v); // an enum's type object (its tagged pair list)
std::string typeOfVal(const Value& v);
// hashEntryKey: the real key of a hash entry — pairKey, object-hash key type,
// or the plain Str. Defined in Builtins.cpp; see the comment there.
Value hashEntryKey(const Value& h, const std::string& k, const Value& stored);
std::string objHashKeyType(const Value& h);

std::string lubType(const std::string& a, const std::string& b);

// Real synchronization state behind a Lock / Semaphore, shared by every copy of the
// Value via Value::ext. Only populated in parallel mode (RAKUPP_PARALLEL): under the
// cooperative GIL these primitives stay no-ops (the GIL already serialises), and a
// real lock held across a GIL-yield could deadlock the cooperative scheduler.
struct SemaphoreState { std::mutex m; std::condition_variable cv; long count = 0; };
struct LockState { std::recursive_mutex m; };            // Raku Lock (used reentrantly by protect)
// `$lock.condition`: a condition variable over the Lock's own mutex
struct LockCondState { std::shared_ptr<LockState> lock; std::condition_variable_any cv; };
bool isBlobTypeName(const std::string& t);   // `Buf`, `blob8`, … (DeclaredContainer.cpp)
bool classFindsByHow(ClassInfo* ci, Value*& meta);   // (CustomHow.cpp)
Value coerceToSigil(Value v, char sigil, bool objKeyed = false);   // (objKeyed: a `%` attribute declared `{KeyType}`)
// Set by the Interpreter (it takes calling a user method to answer): the values
// an OBJECT contributes when it lands in a `%` container — its own `.list` or
// `.iterator`. See Interpreter::objListItems.
extern std::function<bool(const Value&, ValueList&)> g_objListItems;
bool defined(const Value& v);
bool isCoreTypeName(const std::string& n);
Value makeSignature(const Callable* c);
std::shared_ptr<Param> signatureParamCopy(const Param& p);
const std::vector<std::string>& typeAncestry(const std::string& t);
// The X:: exception hierarchy (src/exception_ancestry_gen.cpp, generated from
// Rakudo's own metamodel): what a name conforms to beyond itself/Exception/
// Any/Mu, which of those names are roles rather than classes, and whether a
// name is one of Rakudo's at all.
const char* exceptionExtraAncestry(const std::string& n);
bool isExceptionRole(const std::string& n);
bool isRakudoExceptionName(const std::string& n);

// G1 (GRAMMAR-PLAN): the last FAILED grammar parse's highwater on this
// thread — CHARACTER position plus the rule that was trying there. valid is
// false when the last parse on this thread succeeded (or none ran). Written
// by grammarParse, read by the `rakupp-parse-diagnosis` builtin.
struct GrammarParseDiag { bool valid = false; long pos = 0; std::string rule; };
GrammarParseDiag& grammarParseDiag();

// The grammar-service shim source baked into the library (GrammarShim.cpp,
// generated — see tools/grammar/gen-shim-src.raku). Served to hosts by
// rk_grammar_shim().
const char* grammarShimSource();
extern std::function<Value(const Value&)> g_deproxy; // reads a Proxy container
// An object's OWN `method Str`, for the stringifying paths that live outside
// the interpreter and so only ever saw a Value's raw rendering: `sprintf("%s")`
// and the key of a hash built from an object. Answers false when the value has
// no user Str, leaving the existing rendering in place.
extern std::function<bool(const Value&, std::string&)> g_userStr;
extern std::function<bool(const Value&, std::string&, bool&)> g_userWhich; // an object's own `method WHICH`
std::string rakuRepr(const Value& v, int depth, std::set<const void*>& seen);
std::string rakuRepr(const Value& v);
// `errOut`/`errInherit`/`outMode` as in spawnCapture: capture, inherit ours, or
// discard, per stream. The defaults are what a bare pipe-and-read wants.
void spawnWithInput(const std::vector<std::string>& argv, const std::string& input,
                           std::string& out, int& exitCode, Interpreter* gil = nullptr,
                           const std::vector<std::string>* envKV = nullptr,
                           const std::string& cwd = "",
                           std::string* errOut = nullptr, bool errInherit = false,
                           int outMode = 1);
// Copy a finished child's stream into its `:out($fh)` / `:err($fh)` handle and
// flush it (BuiltinsRegister.cpp); nothing when `have` is false.
void procDrainToSink(Interpreter& I, Value& sink, bool have, const std::string& text);

// A child's wait status folded into ONE int, the shape every spawn caller
// already stores: 0..255 a normal exit, 256+N death by signal N, −1 never ran
// (or timed out). storeProcStatus() splits it the way Rakudo reports it —
// exitcode 0 and signal N for a signalled child. Both spawn finishers fold,
// every Proc store splits: `.signal` used to be a hard-coded 0 and a killed
// child answered exitcode −1.
inline int procStatusFold(int status) {
#if defined(_WIN32)
    return status;
#else
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 256 + WTERMSIG(status);
    return -1;
#endif
}
inline void storeProcStatus(const Value& proc, int code) {
    (*proc.hash())["exitcode"] = Value::integer(code >= 256 ? 0 : code);
    (*proc.hash())["signal"]   = Value::integer(code >= 256 ? code - 256 : 0);
}
// run(:in/:out/:err) over LIVE pipes (Builtins.cpp): a child still running,
// keyed by the "live-tok" its Proc and IO::Pipe handles carry. POSIX only —
// on Windows nothing carries a live-tok, and these are inert stubs.
// A read took the process's stdin to its end (`slurp()`, `words()`): from
// now on `$*IN.eof` is True (MethodCallPart3.cpp keeps the flag).
void noteStdinAtEnd();
// …and has the program closed it (`$*IN.close`)? Then `lines()` and `words()`
// refuse, as `$*IN` does.
bool stdinClosed();
// Read the process's stdin a block at a time, not a character per call as
// std::cin does (MethodCallPart3.cpp): one line, as std::getline(std::cin, …)
// takes it, and everything left, as `ss << std::cin.rdbuf()` does.
bool stdinGetLine(std::string& line);
std::string stdinReadAll();
bool liveProcReadLine(Interpreter* I, long long tok, bool err, std::string& line, bool chomp);
std::string liveProcRead(Interpreter* I, long long tok, bool err, size_t n);
std::string liveProcReadAll(Interpreter* I, long long tok, bool err);
bool liveProcEof(Interpreter* I, long long tok, bool err);
bool liveProcWrite(Interpreter* I, long long tok, const std::string& data);
void liveProcCloseIn(long long tok);
int liveProcTakeFd(long long tok, bool err);
bool liveProcFinish(Interpreter* I, long long tok, int& code);
// A Proc whose child still runs over live pipes is SETTLED before anything
// reads its status: stdin closed, the rest of its output buffered for its
// handles, the exit status stored. A no-op for every other Proc. Value.cpp
// reaches it through g_procSettle (a Proc's truth and numeric value).
void procSettleLive(Interpreter* I, const Value& proc);
extern void (*g_procSettle)(const Value&);

bool isBuiltinRole(const std::string& n);
const std::vector<const char*>* coreTypeRoles(const std::string& tn, bool transitive); // `.^roles` of a core type

Value complexSqrt(double re, double im);
// Parse a JSON document into a Value (the codec lives in Builtins.cpp); returns
// Any when the text is not valid JSON.
Value jsonParseDoc(const std::string& text);
const char* quantValueType(const std::string& kind);
void rejectNulPath(const std::string& path);

long long graphemeCount(std::string_view s);
[[noreturn]] void throwFailedOpen(const std::string& path);

// The canonical spelling of an encoding name, as the registry answers it:
// `latin1` and `iso_8859-1` are both `iso-8859-1`, `utf-8` is `utf8`. A name
// no encoding answers to at all sets *known false, and the caller raises
// X::Encoding::Unknown, so `open :enc<nope>` says so at the open and not at
// the first character that decodes oddly. "bin" maps to "" — binary mode.
std::string canonEncodingName(const std::string& name, bool* known = nullptr);

long long cpCount(const std::string& s);
std::string mapCase(const std::string& s, int kind, int tcMode);
bool substSelectKnowsAdverb(const std::string& k);
uint32_t toUpperCp(uint32_t c);

} // namespace rakupp
