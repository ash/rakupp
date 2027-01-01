#include "CNumeric.h"
#include "RatNum.h"
#include "Value.h"
#include "IntOps.h"
#include <set>

#include <cstring>
#include "Interpreter.h" // RakuError (zero-denominator Rat Str-coercion throws)
#include "BuiltinsShared.h" // g_deproxy — a container gists as what it holds
#if !defined(_WIN32)
#include <dlfcn.h>      // the packed census names its image's load address
#endif
#include <cstdio>
#include <cstdlib>
#include <map>

#ifdef RAKUPP_IN_AUDIT
#include <dlfcn.h>
#include <atomic>
#include <mutex>
#include <map>
#include <tuple>
namespace rakupp {
// Every caller that read `i` or `n` while the OTHER was written last and a
// shared slot would have given different bits. Keyed by (return address,
// which); dumped at exit to $RAKUPP_IN_AUDIT_OUT (append), symbolized later
// with atos against the audit binary.
static std::mutex g_inAuditMu;
using InAuditKey = std::tuple<void*, void*, int>;   // (reader, last writer, which)
static std::map<InAuditKey, unsigned long long>* g_inAudit = nullptr;
void inAuditHit(void* caller, void* writer, int which) {
    std::lock_guard<std::mutex> g(g_inAuditMu);
    if (!g_inAudit) g_inAudit = new std::map<InAuditKey, unsigned long long>();
    (*g_inAudit)[{caller, writer, which}]++;
}
// the writer's address rides on BOTH proxies, so the reader of either finds it
void InAuditI::put(long long x) { v = x; last = 1; wr = __builtin_return_address(0); sib().last = 1; sib().wr = wr; }
void InAuditN::put(double x) { v = x; last = 2; wr = __builtin_return_address(0); sib().last = 2; sib().wr = wr; }
long long InAuditI::get() const {
    if (last == 2) {
        double nv = reinterpret_cast<const InAuditPair*>(this)->n.v;
        long long bits; std::memcpy(&bits, &nv, sizeof bits);
        if (bits != v) inAuditHit(__builtin_return_address(0), wr, 1);
    }
    return v;
}
double InAuditN::get() const {
    if (last == 1) {
        long long iv = reinterpret_cast<const InAuditPair*>(
            reinterpret_cast<const char*>(this) - offsetof(InAuditPair, n))->i.v;
        long long bits; std::memcpy(&bits, &v, sizeof bits);
        if (bits != iv) inAuditHit(__builtin_return_address(0), wr, 2);
    }
    return v;
}
struct InAuditDump {
    ~InAuditDump() {
        std::lock_guard<std::mutex> g(g_inAuditMu);
        if (!g_inAudit) return;
        const char* path = getenv("RAKUPP_IN_AUDIT_OUT");
        FILE* f = fopen(path ? path : "/dev/stderr", "a");
        if (!f) return;
        Dl_info di{};
        // addresses relative to the image, so atos -l 0x100000000 works
        auto rel = [&](void* a) {
            uintptr_t off = (uintptr_t)a;
            if (a && dladdr(a, &di) && di.dli_fbase) off = off - (uintptr_t)di.dli_fbase + 0x100000000ULL;
            return (unsigned long long)off;
        };
        for (auto& [k, c] : *g_inAudit)
            fprintf(f, "%s\t0x%llx\t0x%llx\t%llu\n", std::get<2>(k) == 1 ? "read-i" : "read-n",
                    rel(std::get<0>(k)), rel(std::get<1>(k)), c);
        fclose(f);
    }
};
static InAuditDump g_inAuditDump;
} // namespace rakupp
#endif
#ifdef RAKUPP_PTR_CENSUS
#include <atomic>
namespace rakupp {
// One counter per combination of live pointers (2^11). Written from every
// thread, so the counters are atomic and relaxed — an exact total is not the
// point, the SET of combinations that ever occurs is.
static std::atomic<unsigned long long> g_ptrCensus[2048];
Value::~Value() { g_ptrCensus[ptrMask()].fetch_add(1, std::memory_order_relaxed); }
// Dumped at exit by a static destructor, one line per observed combination.
struct PtrCensusDump {
    ~PtrCensusDump() {
        static const char* kName[11] = {"arr","hash","code","pairVal","pairKey",
                                        "obj","ext","big","ratN","ratD","shape"};
        FILE* f = fopen("/tmp/ptr-census.txt", "a");
        if (!f) return;
        for (unsigned m = 0; m < 2048; m++) {
            unsigned long long n = g_ptrCensus[m].load(std::memory_order_relaxed);
            if (!n) continue;
            fprintf(f, "%llu\t", n);
            if (!m) fprintf(f, "(none)");
            for (int b = 0; b < 11; b++) if (m & (1u << b)) fprintf(f, "%s ", kName[b]);
            fprintf(f, "\n");
        }
        fclose(f);
    }
};
static PtrCensusDump g_ptrCensusDump;
} // namespace rakupp
#endif
#ifdef RAKUPP_STR_CENSUS
#include <atomic>
#include <cstdlib>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#endif
namespace rakupp {
// Six length bands: empty, 1-7, 8-15, 16-22, 23-63 (shared bodies from 23 on),
// 64 and over. Atomic and relaxed: written from every thread.
static int strBand(size_t n) { return n == 0 ? 0 : n < 8 ? 1 : n < 16 ? 2 : n < 23 ? 3 : n < 64 ? 4 : 5; }
static std::atomic<unsigned long long> g_strTake[6], g_strCopyInline[6], g_strCopyShared[6], g_strLife[6], g_strLit[6];
static thread_local int t_strCenLit = 0;
StrCenLit::StrCenLit() { t_strCenLit++; }
StrCenLit::~StrCenLit() { t_strCenLit--; }
void strCensusLife(size_t n) { g_strLife[strBand(n)].fetch_add(1, std::memory_order_relaxed); }
void strCensusTake(size_t n) {
    g_strTake[strBand(n)].fetch_add(1, std::memory_order_relaxed);
    if (t_strCenLit) g_strLit[strBand(n)].fetch_add(1, std::memory_order_relaxed);
}
void strCensusCopy(size_t n, bool shared) {
    (shared ? g_strCopyShared : g_strCopyInline)[strBand(n)].fetch_add(1, std::memory_order_relaxed);
}
// One line per run, appended to $RAKUPP_STR_CENSUS_OUT (stderr without it):
// the pid (to join a per-process malloc count on), the label in
// $RAKUPP_STR_CENSUS_LABEL or else the last argument, then made / copied-inline /
// copied-shared / inline texts written (one per body design B would make) /
// made by a string literal's evaluation, six bands each.
struct StrCensusDump {
    ~StrCensusDump() {
        const char* out = std::getenv("RAKUPP_STR_CENSUS_OUT");
        FILE* f = out ? std::fopen(out, "a") : stderr;
        if (!f) return;
        const char* lab = std::getenv("RAKUPP_STR_CENSUS_LABEL");
#ifdef __APPLE__
        if (!lab && *_NSGetArgc() > 1) lab = (*_NSGetArgv())[*_NSGetArgc() - 1];
#endif
        std::fprintf(f, "%d\t%s", (int)getpid(), lab ? lab : "-");
        for (auto* a : {g_strTake, g_strCopyInline, g_strCopyShared, g_strLife, g_strLit})
            for (int b = 0; b < 6; b++) std::fprintf(f, "\t%llu", a[b].load(std::memory_order_relaxed));
        std::fprintf(f, "\n");
        if (out) std::fclose(f);
    }
};
static StrCensusDump g_strCensusDump;
} // namespace rakupp
#endif
#include "Unicode.h"     // uniGeneralCategory (magic-increment window over non-ASCII)
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <functional>
#include <cstdlib>
#include <cerrno>
#include <limits>
#include <sstream>

namespace rakupp {

extern Interpreter* g_revInterp;   // a typed exception's attributes (Str of a zero-denominator Rat)

// ---- strings that share a growable buffer (StrBuf in Value.h) -------------
namespace {
// Shorter results stay flat: a view costs a body, a view record and a later
// flatten, which only pays for itself on text worth not copying.
constexpr size_t kViewMin = 256;
// …and a slice of a big buffer that keeps only a small part of it is copied
// out, so a short `.substr` of a huge string does not keep the huge one alive.
constexpr size_t kRetainMin = 64 * 1024;

bool cleanBytes(const char* p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)p[i];
        if (c >= 0x80 || c == '\r') return false;
    }
    return true;
}
// A view of [off, off+len) of `buf`. A clean buffer makes its every view
// ASCII without CR, so the grapheme count is the byte count: `.chars` and the
// substr fast lane answer without reading (or flattening) the text.
Ref<const StrBody> viewBody(Ref<StrBuf> buf, size_t off, size_t len) {
    const bool clean = buf->clean.load(std::memory_order_acquire);
    Ref<const StrBody> b = makeRef<const StrBody>(new StrView(std::move(buf), off, len));
    if (clean) {
        b->allAscii.store(1, std::memory_order_relaxed);
        b->crFree.store(1, std::memory_order_relaxed);
        b->nGraphemes.store((long long)len, std::memory_order_relaxed);
    }
    return b;
}
// A new buffer holding a then b, with as much free space again split over both
// sides — so growing either way is O(1) on average.
Ref<const StrBody> freshView(const char* a, size_t na, const char* b, size_t nb) {
    const size_t need = na + nb, cap = 2 * need + 64, lo = (cap - need) / 2;
    Ref<StrBuf> buf = makeRef<StrBuf>(cap, lo, lo + need);
    if (na) std::memcpy(buf->data + lo, a, na);
    if (nb) std::memcpy(buf->data + lo + na, b, nb);
    if (!cleanBytes(a, na) || !cleanBytes(b, nb)) buf->clean.store(false, std::memory_order_release);
    return viewBody(std::move(buf), lo, need);
}
// Claim n bytes of free space just past [off, off+len): the region must end
// exactly there (nobody claimed it before), and the claim is one CAS.
bool claimBack(StrBuf& B, size_t end, const char* x, size_t n) {
    size_t expect = end;
    if (n > B.cap - end || !B.hi.compare_exchange_strong(expect, end + n, std::memory_order_acq_rel)) return false;
    std::memcpy(B.data + end, x, n);
    if (!cleanBytes(x, n)) B.clean.store(false, std::memory_order_release);
    return true;
}
bool claimFront(StrBuf& B, size_t start, const char* x, size_t n) {
    size_t expect = start;
    if (n > start || !B.lo.compare_exchange_strong(expect, start - n, std::memory_order_acq_rel)) return false;
    std::memcpy(B.data + start - n, x, n);
    if (!cleanBytes(x, n)) B.clean.store(false, std::memory_order_release);
    return true;
}
Ref<const StrBody> viewAppend(const StrView& v, const char* x, size_t n) {
    if (claimBack(*v.buf, v.off + v.len, x, n)) return viewBody(v.buf, v.off, v.len + n);
    return freshView(v.buf->data + v.off, v.len, x, n);
}
Ref<const StrBody> viewPrepend(const char* x, size_t n, const StrView& v) {
    if (claimFront(*v.buf, v.off, x, n)) return viewBody(v.buf, v.off - n, v.len + n);
    return freshView(x, n, v.buf->data + v.off, v.len);
}
} // namespace

const std::string& StrBody::flatView() const {
    const std::string* f = view->flat.load(std::memory_order_acquire);
    if (f) return *f;
    auto* mine = new std::string(view->buf->data + view->off, view->len);
    const std::string* expect = nullptr;
    if (view->flat.compare_exchange_strong(expect, mine, std::memory_order_acq_rel)) return *mine;
    delete mine;
    return *expect;
}

bool g_strViewsForced = [] {
    const char* e = std::getenv("RAKUPP_APPEND");
    return e && std::strcmp(e, "force") == 0;
}();
Ref<const StrBody> CowStr::forcedView(const std::string& x) { return freshView(x.data(), x.size(), nullptr, 0); }

void CowStr::appendTextSlow(const char* x, size_t n) {
    if (!isBody()) { append(x, n); return; }
    const StrBody* b = bodyRaw();
    if (b->view) {
        const StrView& v = *b->view;
        // a view nothing else holds grows where it is, without a new body
        if (b->refs_.load(std::memory_order_acquire) == 1 && claimBack(*v.buf, v.off + v.len, x, n)) {
            StrBody* w = const_cast<StrBody*>(b);
            w->invalidate();
            delete w->view->flat.exchange(nullptr, std::memory_order_acq_rel);
            w->view->len += n;
            if (v.buf->clean.load(std::memory_order_acquire)) {
                w->allAscii.store(1, std::memory_order_relaxed);
                w->crFree.store(1, std::memory_order_relaxed);
                w->nGraphemes.store((long long)w->view->len, std::memory_order_relaxed);
            }
            return;
        }
        setBody(viewAppend(v, x, n));
        return;
    }
    if (b->refs_.load(std::memory_order_acquire) == 1) {   // the flat case, as `+=` has it
        StrBody* w = const_cast<StrBody*>(b);
        w->invalidate();
        w->text.append(x, n);
        return;
    }
    // a body others hold keeps its text for them
    if (b->text.size() + n >= kViewMin) { setBody(freshView(b->text.data(), b->text.size(), x, n)); return; }
    std::string t;
    t.reserve(b->text.size() + n);
    t.append(b->text).append(x, n);
    RAKUPP_STR_CEN(cenWrite();)
    store(std::move(t));
}

void CowStr::spliceTail(size_t keep, const std::string& mid, const char* x, size_t n) {
    if (isBody() && !bodyRaw()->view && bodyRaw()->refs_.load(std::memory_order_acquire) == 1) {
        StrBody* b = const_cast<StrBody*>(bodyRaw());
        b->invalidate();
        b->text.resize(keep);
        b->text += mid;
        b->text.append(x, n);
        return;
    }
    std::string t;
    t.reserve(keep + mid.size() + n);
    t.append(bytes(), keep);
    t += mid;
    t.append(x, n);
    take(std::move(t));
}

void CowStr::prependText(const char* x, size_t n) {
    if (!isBody()) {
        const size_t l = ilen();
        if (l + n < kViewMin) {
            std::string t;
            t.reserve(l + n);
            t.append(x, n).append(raw_, l);
            RAKUPP_STR_CEN(cenWrite();)
            store(std::move(t));
            return;
        }
        RAKUPP_STR_CEN(cenEnd();)
        setBody(freshView(x, n, raw_, l));
        return;
    }
    const StrBody* b = bodyRaw();
    if (b->view) {
        const StrView& v = *b->view;
        if (b->refs_.load(std::memory_order_acquire) == 1 && claimFront(*v.buf, v.off, x, n)) {
            StrBody* w = const_cast<StrBody*>(b);
            w->invalidate();
            delete w->view->flat.exchange(nullptr, std::memory_order_acq_rel);
            w->view->off -= n;
            w->view->len += n;
            if (v.buf->clean.load(std::memory_order_acquire)) {
                w->allAscii.store(1, std::memory_order_relaxed);
                w->crFree.store(1, std::memory_order_relaxed);
                w->nGraphemes.store((long long)w->view->len, std::memory_order_relaxed);
            }
            return;
        }
        setBody(viewPrepend(x, n, v));
        return;
    }
    setBody(freshView(x, n, b->text.data(), b->text.size()));
}

bool CowStr::joinPrepend(CowStr& out, const char* x, size_t n, const CowStr& r) {
    const StrBody* b = r.body();
    if (!b || b->size() + n < kViewMin) return false;
    Ref<const StrBody> nb = b->view ? viewPrepend(x, n, *b->view) : freshView(x, n, b->text.data(), b->text.size());
    RAKUPP_STR_CEN(out.cenEnd();)
    out.setBody(std::move(nb));
    return true;
}

bool CowStr::joinAppend(CowStr& out, const CowStr& l, const char* x, size_t n) {
    const StrBody* b = l.body();
    if (!b || !b->view || b->view->len + n < kViewMin) return false;
    Ref<const StrBody> nb = viewAppend(*b->view, x, n);
    RAKUPP_STR_CEN(out.cenEnd();)
    out.setBody(std::move(nb));
    return true;
}

bool CowStr::sub(CowStr& out, const CowStr& s, size_t off, size_t len) {
    const StrBody* sb = s.body();
    if (!sb || len < kViewMin) return false;
    const StrBody& b = *sb;
    if (off > b.size() || len > b.size() - off) return false;
    Ref<const StrBody> nb;
    if (b.view) {
        const StrBuf& B = *b.view->buf;
        const size_t used = B.hi.load(std::memory_order_acquire) - B.lo.load(std::memory_order_acquire);
        if (B.cap > kRetainMin && len * 4 < used) return false;   // copy it out: let the buffer go
        nb = viewBody(b.view->buf, b.view->off + off, len);
    }
    else {
        // a flat source: a buffer is worth it when the slice is most of it — the
        // copy is the one `.substr` makes anyway, and the next slice is free
        if (len * 4 < b.text.size()) return false;
        nb = freshView(b.text.data() + off, len, nullptr, 0);
    }
    RAKUPP_STR_CEN(out.cenEnd();)
    out.setBody(std::move(nb));
    return true;
}

Value strLitBuild(const StrLit* s) {
    RAKUPP_STR_CEN(StrCenLit lit_;)
    unsigned char state = 0;
    if (!s->evalState.compare_exchange_strong(state, 1, std::memory_order_acquire)) {
        if (state == 2) return *std::launder(reinterpret_cast<const Value*>(s->evalStore));
        return s->numWord ? valAllomorph(Value::str(s->v)) : Value::str(s->v);   // another thread is building it: this one makes its own
    }
    const Value* v;
    try { v = ::new (static_cast<void*>(s->evalStore)) Value(s->numWord ? valAllomorph(Value::str(s->v)) : Value::str(s->v)); }
    catch (...) { s->evalState.store(0, std::memory_order_release); throw; }
    s->evalState.store(2, std::memory_order_release);
    return *v;
}
StrLit::~StrLit() {
    if (evalState.load(std::memory_order_acquire) == 2) std::launder(reinterpret_cast<Value*>(evalStore))->~Value();
}

// A packed array unpacks once (PACKED-ARRAY-PLAN): the first arr()/arrS() on
// it builds the Values every element would have been stored as — a plain Int
// or Num — under one lock, since two threads may ask at once, and from then on
// the shared body answers with that list.
static std::mutex g_packedMu;
extern std::atomic<uint32_t> g_arrayReaders;   // InterpreterCalls.cpp (ArrayReader)
void arrayReadersUnpacked(const void* packed, const ValueList* list);
static bool packedUnpackBody(PackedArr* p) {   // true: this call unpacked it
    if (p->unpacked.load(std::memory_order_acquire)) return false;
    std::lock_guard<std::mutex> lk(g_packedMu);
    if (p->unpacked.load(std::memory_order_relaxed)) return false;
    auto l = makePayload<ValueList>();
    // (each Value built in its slot: through push_back an element cost ~60
    // instructions, which an Array that packs itself and unpacks pays in full)
    l->appendConstructed(p->w.size(), [p](Value* first, size_t k) {
        const int64_t* w = p->w.data();
        if (p->isNum)
            for (size_t i = 0; i < k; i++) { double d; std::memcpy(&d, &w[i], 8); ::new (static_cast<void*>(first + i)) Value(Value::number(d)); }
        else
            for (size_t i = 0; i < k; i++) ::new (static_cast<void*>(first + i)) Value(Value::integer(w[i]));
    });
    p->boxed = l;
    if (g_arrayReaders.load(std::memory_order_relaxed) != 0) arrayReadersUnpacked(p, l.get());   // (a `for` over its words)
    // The words stay: a reader on another thread may be past its packedLive()
    // test and reading them (parallel mode is the default), and they cost 8
    // bytes an element beside the 80 just built.
    p->unpacked.store(true, std::memory_order_release);
    return true;
}
// The census of what unpacks (PACKED-ARRAY-PLAN): with RAKUPP_PACKED_CENSUS
// set, each unpack counts the return address it was asked from, and the
// table goes to stderr at exit beside the image's load address, for
// `atos -o build/rakupp -l BASE ADDR…` (addr2line on Linux) to name them.
#if (defined(__GNUC__) || defined(__clang__)) && !defined(_WIN32)
static std::map<void*, std::pair<size_t, size_t>>* g_packedCensus = nullptr;   // ra -> (arrays, elements)
static void packedCensusDump() {
    std::lock_guard<std::mutex> lk(g_packedMu);
    Dl_info di{};
    void* base = nullptr;
    if (!g_packedCensus->empty() && dladdr(g_packedCensus->begin()->first, &di)) base = di.dli_fbase;
    std::fprintf(stderr, "packed census: %zu call sites (image base %p)\n", g_packedCensus->size(), base);
    for (auto& kv : *g_packedCensus)
        std::fprintf(stderr, "  %p  %zu unpacks, %zu elements\n", kv.first, kv.second.first, kv.second.second);
}
static void packedCensusNote(void* ra, size_t n) {
    static const bool on = std::getenv("RAKUPP_PACKED_CENSUS") != nullptr;
    if (!on) return;
    std::lock_guard<std::mutex> lk(g_packedMu);
    if (!g_packedCensus) { g_packedCensus = new std::map<void*, std::pair<size_t, size_t>>(); std::atexit(packedCensusDump); }
    auto& c = (*g_packedCensus)[ra];
    c.first++; c.second += n;
}
#define RAKUPP_PACKED_NOTE(p) packedCensusNote(__builtin_return_address(0), (p)->w.size())
#else
#define RAKUPP_PACKED_NOTE(p) ((void)0)
#endif
ValueList* Value::packedUnpack() const {
    PackedArr* p = pv<PackedArr>();
    if (packedUnpackBody(p)) { RAKUPP_PACKED_NOTE(p); whichCarryUnpacked(*this); }
    return p->boxed.get();
}
PRef<ValueList> Value::packedUnpackS() const {
    PackedArr* p = pv<PackedArr>();
    if (packedUnpackBody(p)) { RAKUPP_PACKED_NOTE(p); whichCarryUnpacked(*this); }
    return p->boxed;
}

// Self-packing Arrays (JSC-VALUES-2026-11-07, a prototype). JavaScriptCore
// keeps a JS array whose every element is a double as raw doubles
// (ArrayWithDouble) and converts it, once, when anything else is stored. An
// untyped Raku Array of plain Nums does the same here, on the packed body a
// `my num @a` uses: the lanes that read and write its words serve both, and
// whatever asks for an element as a Value (a bind, an rw element, a store of
// anything but a plain Num, every path that knows nothing of words) unpacks it
// through arr() into exactly the Array it would have been.
bool selfPackOn() {
    static const bool on = std::getenv("RAKUPP_NO_SELFPACK") == nullptr;
    return on;
}
static size_t selfPackMin() {
    static const size_t m = [] {
        const char* e = std::getenv("RAKUPP_SELFPACK_MIN");
        return e && *e ? (size_t)std::strtoul(e, nullptr, 10) : (size_t)8;
    }();
    return m;
}
static bool selfPackIntOn() {
    static const bool on = std::getenv("RAKUPP_NO_SELFPACK_INT") == nullptr;
    return on;
}
// plainWordValue(v, asNum), asked of every element of a list: a plain Int
// (Num) is `Value::integer(0)` (`number(0)`) with another first word, so one
// comparison of the rest answers yes. Where a Value is not laid out that way
// (wordFirst), or the bytes differ, plainWordValue has the last word.
static const bool g_wordFirst = [] {
    const Value a = Value::integer(0), b = Value::integer(0x5a5a5a5a5a5a5a5aLL);
    return static_cast<const void*>(&a.i) == static_cast<const void*>(&a) && sizeof a.i == 8 &&
           std::memcmp(reinterpret_cast<const char*>(&a) + 8, reinterpret_cast<const char*>(&b) + 8, sizeof(Value) - 8) == 0;
}();
static inline bool plainWordLike(const Value& v, const Value& proto, bool asNum) {
    return (g_wordFirst && std::memcmp(reinterpret_cast<const char*>(&v) + 8, reinterpret_cast<const char*>(&proto) + 8,
                                       sizeof(Value) - 8) == 0) ||
           plainWordValue(v, asNum);
}
bool selfPackInts(size_t n) { return selfPackOn() && selfPackIntOn() && n >= selfPackMin(); }
// `a`, a fresh Array no container shares yet: when it has nothing beside its
// elements (no type, default, shape, laziness, bound element or tag) and
// those are at least selfPackMin() plain Nums, or as many plain machine Ints
// (JSC's ArrayWithInt32; a big Int is none), its payload becomes their words
bool selfPack(Value& a, bool ints) {
    if (!selfPackOn() || a.t != VT::Array || a.pk_ != PK::List || a.isList || a.itemized || !a.hashKind.empty() ||
        !a.s.empty() || !a.enumName().empty() || !a.enumType().empty() || a.ext() || a.shape() || !a.ofType().empty() ||
        a.elemDefault() || a.holdsContainers())
        return false;
    const ValueList* l = a.arr();
    if (!l || l->empty() || l->size() < selfPackMin()) return false;
    const bool asNum = (*l)[0].t == VT::Num;
    if (!asNum && !(ints && selfPackIntOn())) return false;
    const Value proto = asNum ? Value::number(0) : Value::integer(0);
    // (the first elements decide for most lists that will not pack, before a word is allocated)
    const size_t n = l->size(), lead = n < 8 ? n : 8;
    const Value* e = l->data();
    for (size_t i = 0; i < lead; i++)
        if (!plainWordLike(e[i], proto, asNum)) return false;
    auto pa = makePayload<PackedArr>();
    pa->isNum = asNum;
    pa->selfPacked = true;
    pa->w.resize(n);
    int64_t* w = pa->w.data();
    for (size_t i = 0; i < n; i++) {
        if (!plainWordLike(e[i], proto, asNum)) return false;
        w[i] = e[i].i;   // (`i` and `n` share one word)
    }
    a.setPacked(pa);
    return true;
}
// …and `my @v = @u` from a packed array, @u's own or a `my num` / `my int` one: the
// words, into a fresh self-packed Array, where the general copy reads @u's
// Values and so unpacks it for good
bool selfPackCopy(const Value& src, Value& out, bool ints) {
    if (!selfPackOn() || src.t != VT::Array || src.itemized || src.isList || !src.packedLive() ||
        !src.hashKind.empty() || src.ext() || src.shape())
        return false;
    const PackedArr* sp = src.packed();
    if ((!sp->isNum && !(ints && selfPackIntOn())) || sp->w.size() < selfPackMin()) return false;
    auto pa = makePayload<PackedArr>();
    pa->isNum = sp->isNum;
    pa->selfPacked = true;
    pa->w = sp->w;
    out = Value::array();
    out.setPacked(pa);
    return true;
}

const CallableCold kNoCallableCold{};   // what a Callable without a cold block reads (Value.h)
CodeInfo kNoCodeInfo;   // …and what one with no code of its own reads

RakuReprFn g_rakuRepr = nullptr; // installed by Builtins.cpp (see Value.h)
ObjMethodStrFn g_objMethodStr = nullptr; // installed by InterpreterCalls.cpp (see Value.h)
ObjCmpFn g_objCmp = nullptr;             // installed by InterpreterOperators.cpp (see Value.h)
TypeDispNameFn g_typeDispName = nullptr; // installed by InterpreterBinding.cpp (see Value.h)
ApplyArithFn g_applyArith = nullptr; // installed by Interpreter.cpp (see Value.h)
ForceLazyFn g_forceLazy = nullptr; // installed by InterpreterBinding.cpp (see Value.h)
MakeTypedExFn g_makeTypedEx = nullptr; // installed by InterpreterBinding.cpp (see Value.h)
EndlessLazyFn g_endlessLazy = nullptr; // installed by InterpreterBinding.cpp (see Value.h)
DeclLazyLiveFn g_declLazyLive = nullptr; // likewise
// Pull a lazy sequence up to n elements (materializeLazy), for the one reader
// here that needs a bounded number: Bool, which asks for a first element.
// Installed by InterpreterBinding.cpp beside g_forceLazy.
void (*g_pullLazy)(const Value&, size_t) = nullptr;
void (*g_procSettle)(const Value&) = nullptr;   // Builtins.cpp: a live run() child settles first
// Interpreter.cpp: has a Promise settled, in whichever shape it keeps its state
bool (*g_promiseSettled)(const Value&) = nullptr;
// InterpreterBinding.cpp: a CArray's elements, decoded and space-joined
std::string (*g_carrayStr)(const Value&) = nullptr;
DateFormatFn g_dateFormat = nullptr; // installed by InterpreterBinding.cpp (see Value.h)

// Recursion depth backstop for gist()/toStr() over nested containers. A
// self-referential array/hash (`@a[0] = @a`) would otherwise recurse until it
// exhausts memory; bail with an ellipsis once absurdly deep. (`.raku` has its own
// pointer-based cycle detection in Builtins.cpp; this is the render-side backstop.)
static thread_local int g_reprDepth = 0;
struct ReprDepthGuard {
    ReprDepthGuard() { ++g_reprDepth; }
    ~ReprDepthGuard() { --g_reprDepth; }
    bool tooDeep() const { return g_reprDepth > 512; }
};
// …and the POINTER-based one beside it, because the depth backstop alone turns a
// cycle into 512 levels of rendered nesting before it gives up: `say @a` on a
// self-referential array printed two kilobytes of brackets. `.raku` has detected
// this all along (rakuRepr in Builtins.cpp) and prints `[...]`; the gist and Str
// renderers now stop at the same place. `@a ,= 3` builds exactly such an array
// — on Rakudo too, which names the cycle instead of nesting it — which is how
// this was found (issue #85).
static thread_local std::set<const void*> g_reprSeen;
struct ReprCycleGuard {
    const void* p; bool cyc;
    explicit ReprCycleGuard(const void* q) : p(q), cyc(q && !g_reprSeen.insert(q).second) {}
    ~ReprCycleGuard() { if (p && !cyc) g_reprSeen.erase(p); }   // a cycle's entry belongs to the frame that made it
};

std::string dateGist(const ValueMap& h, bool isDate) {
    auto f = [&](const char* k) { auto it = h.find(k); return it != h.end() ? it->second.toInt() : 0; };
    char buf[64];
    // ISO 8601: years past 9999 carry a leading +, and a negative year keeps
    // four digits AFTER its sign (`-0001`, where %04lld made it `-001`)
    char ybuf[32];
    long long yr = f("year");
    if (yr < 0) std::snprintf(ybuf, sizeof ybuf, "-%04lld", -yr);
    else std::snprintf(ybuf, sizeof ybuf, "%s%04lld", yr > 9999 ? "+" : "", yr);
    const char* ys = ybuf;
    if (isDate) std::snprintf(buf, sizeof buf, "%s-%02lld-%02lld", ys, f("month"), f("day"));
    else {
        long long tz = f("timezone");
        char suf[12];
        if (tz == 0) std::snprintf(suf, sizeof suf, "Z");
        else std::snprintf(suf, sizeof suf, "%c%02lld:%02lld", tz < 0 ? '-' : '+',
                           (tz < 0 ? -tz : tz) / 3600, ((tz < 0 ? -tz : tz) % 3600) / 60);
        auto sit = h.find("second");
        double sd = sit != h.end() ? sit->second.toNum() : 0.0;
        if (sd != (double)(long long)sd)
            cnum::snprintf(buf, sizeof buf, "%s-%02lld-%02lldT%02lld:%02lld:%09.6f%s",
                          ys, f("month"), f("day"), f("hour"), f("minute"), sd, suf);
        else
            std::snprintf(buf, sizeof buf, "%s-%02lld-%02lldT%02lld:%02lld:%02lld%s",
                          ys, f("month"), f("day"), f("hour"), f("minute"), f("second"), suf);
    }
    return buf;
}

// A CONTAINER (a Proxy: a bound hash value, `%h<k> := $v` or `my $x := %h<k>`)
// converts as what it HOLDS, as it gists (Value::gist): `%h.Str`, `%h.Bag`
// read its own FETCH/STORE keys instead. False when there is nothing to read.
bool proxyHeld(const Value& v, Value& out) {
    if (!(v.hashKind == "Proxy" && v.hash() && g_deproxy)) return false;
    out = g_deproxy(v);
    return !(out.t == VT::Hash && out.hashKind == "Proxy");
}
bool Value::truthy() const {
    switch (t) {
        case VT::Nil:
        case VT::Any:  return false;
        case VT::Bool: return b;
        case VT::Int:  return big() ? !big()->isZero() : i != 0;
        case VT::Num:  return n != 0.0;
        case VT::Complex: return n != 0.0 || im() != 0.0;
        case VT::Rat:  return ratN() && !ratN()->isZero();
        case VT::Str:  return !s.empty(); // Raku: any non-empty string is true (incl. "0")
        case VT::Array:
            seqTouch();   // a Seq's Bool caches it (SeqToken)
            // a Junction collapses by its kind — since comparisons autothread
            // into PRESERVED junctions, every truthiness site must collapse
            if (arr() && (enumName() == "any" || enumName() == "all" ||
                        enumName() == "one" || enumName() == "none")) {
                JunctionCollapse jc(enumName());      // short-circuits; see Value.h
                for (auto& e : *arr()) { jc.feed(e.truthy()); if (jc.done()) break; }
                return jc.verdict();
            }
            // an enum's TYPE OBJECT is its pair list here, and undefined: False
            if (!enumType().empty() && isEnumTypeObject(*this)) return false;
            // A non-empty buffer is true without asking anything else. Only an
            // EMPTY one has to check whether it is merely unpulled: a LAZY list
            // is True whether or not it has reified anything, because its Bool
            // asks whether there is a first element and an endless source always
            // has one (sheet LA-27). Ordering it this way keeps `if @a` free.
            if (arr() && !arr()->empty()) return true;
            // …and an unpulled one (a gather) is asked for that first element
            if (arr() && ext() && g_pullLazy) { g_pullLazy(*this, 1); if (!arr()->empty()) return true; }
            return endlessLazy(*this);
        case VT::Hash:
            if (Value held; proxyHeld(*this, held)) return held.truthy();
            // A Proc / Proc::Async is true iff it exited successfully: exit code 0
            // AND no signal (a SIGKILLed child has exitcode 0 — Rakudo's split).
            if ((hashKind == "Proc" || hashKind == "Proc::Async") && hash()) {
                if (g_procSettle && hash()->count("live-tok")) g_procSettle(*this);
                auto it = hash()->find("exitcode"), sg = hash()->find("signal");
                return (it == hash()->end() || it->second.toInt() == 0) &&
                       (sg == hash()->end() || sg->second.toInt() == 0);
            }
            if (hashKind == "Failure") return false; // a Failure boolifies False (soft failure)
            // A Promise boolifies True only once it is Kept/Broken (a Planned
            // promise is False) — IO::Socket::Async::SSL's handshake pump relies
            // on `elsif $!connected-promise` being false while still negotiating.
            if (hashKind == "Promise" && hash()) {
                // A start promise keeps its state in its PromiseState, a timer or a
                // combinator in no field at all: the hash's status is only the
                // answer for a promise kept or broken by hand.
                if (g_promiseSettled && (ext() || hash()->count("kind"))) return g_promiseSettled(*this);
                auto it = hash()->find("status");
                if (it != hash()->end()) return it->second.toStr() != "Planned";
            }
            // A NativeCall Pointer/CArray boolifies by its ADDRESS: NULL is
            // false. Without this it fell through to "a hash with keys in it",
            // so `if $ptr` passed a null pointer straight to C.
            if ((hashKind == "Pointer" || hashKind == "CArray") && hash()) {
                auto it = hash()->find("addr");
                if (it != hash()->end()) return it->second.toInt() != 0;
            }
            // (a Lock keeps its state outside the map, which is empty: rak's
            // `$lock.protect(&next-phaser) if $lock` never ran a NEXT phaser)
            return (hashKind == "Raku" || hashKind == "Compiler" ||
                    hashKind == "Mu" || hashKind == "Any" || hashKind == "Lock" ||
                    hashKind == "Lock::Async" || hashKind == "Lock::ConditionVariable") // object-like: always defined/true
                            || (hash() && !hash()->empty());
        case VT::Range: return true;
        case VT::Code:  return true;
        case VT::Pair:  return true; // a Pair object is always true (one-key-hash() semantics)
        case VT::Type:  return false;
        case VT::Whatever: return true;
        case VT::Object: return true;
        case VT::Regex: return true;
        case VT::Match: return !(md() && md()->failed);   // (a failed .subparse's is false)
    }
    return false;
}

// The numeric value of a Date (its daycount, days since the MJD epoch) or of a
// DateTime (its posix instant, fractional seconds kept). Rakudo gives Dateish a
// Numeric this way, so `$date == $other`, `$date < $other` and `+$date` all
// answer by the DAY, not by whatever fields the hash happens to carry.
double dateNumeric(const Value& v) {
    if (!v.hash()) return 0.0;
    auto fld = [&](const char* k) -> double {
        auto it = v.hash()->find(k);
        return it != v.hash()->end() ? it->second.toNum() : 0.0;
    };
    if (v.hashKind == "Date")   // days since 1858-11-17 (the civil epoch is 40587 days later)
        return (double)(civilToDays((long long)fld("year"), (long long)fld("month"),
                                    (long long)fld("day")) + 40587);
    double sec = fld("second");
    return fld("posix") + (sec - std::floor(sec)); // DateTime: the instant it names
}

// StrDistance's number: the Levenshtein distance between .before and
// .after, by codepoint — what Rakudo computes on demand (tr/// used to
// store a substitution count, which made is-deeply against
// StrDistance.new(:before, :after) see an extra key)
long long strDistance(const std::string& before, const std::string& after) {
    auto a = utf8cp(before), b = utf8cp(after);
    std::vector<long long> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); j++) row[j] = (long long)j;
    for (size_t i = 1; i <= a.size(); i++) {
        long long diag = row[0]; row[0] = (long long)i;
        for (size_t j = 1; j <= b.size(); j++) {
            long long up = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, diag + (a[i - 1] == b[j - 1] ? 0 : 1)});
            diag = up;
        }
    }
    return row[b.size()];
}

long long Value::toInt() const {
    switch (t) {
        case VT::Bool: return b ? 1 : 0;
        case VT::Int:  return big() ? big()->toLL() : i;
        case VT::Num:
            // Casting ±Inf/NaN to integer is UB (x86 gives LLONG_MIN for +Inf!) —
            // saturate instead, so `0..Inf` becomes 0..LLONG_MAX and is recognised
            // as an infinite range by the lazy-range handling.
            if (std::isnan(n)) return 0;
            if (n >= 9223372036854775807.0) return 9223372036854775807LL;
            if (n <= -9223372036854775808.0) return -9223372036854775807LL - 1;
            return (long long)n;
        // a Range is as many as it has: `@a[$r] = 9` with $r = 1..3 is `@a[3]`
        case VT::Range: {
            if (rNum() || big()) return (long long)flatten().size();
            const long long lo = rFrom(), hi = rTo();
            if (hi >= 9000000000000000000LL) return 9223372036854775807LL;
            const long long n1 = hi - lo + 1 - (rExFrom() ? 1 : 0) - (rExTo() ? 1 : 0);
            return n1 > 0 ? n1 : 0;
        }
        // a Complex with a zero imaginary part is its real part (`sprintf "%d",
        // 3+0i` answered 0); a non-zero one has no integer — the method arm's error
        case VT::Complex:
            // (the primitive does not throw — `+(3i)` and `===` reach it and keep
            // the Complex; the METHOD arms `.Int`/`.Num` raise X::Numeric::Real)
            if (im() != 0) return 0;
            return n >= 9223372036854775807.0 ? 9223372036854775807LL
                 : n <= -9223372036854775808.0 ? -9223372036854775807LL - 1 : (long long)n;
        case VT::Rat:  { if (!ratN() || !ratD() || ratD()->isZero()) return 0; BigInt q, r; BigInt::divmod(*ratN(), *ratD(), q, r); return q.toLL(); }
        case VT::Str:  {
            // a Blob/Buf numifies to its ELEMENT COUNT (Rakudo: `8 * $msg` is
            // bits, `blob32 $M where $M == 16` counts words), never by parsing
            // its bytes as text
            if (hashKind == "Blob" || hashKind == "Buf") return blobElems();
            // strtoll, not stoll: the throw/catch on a non-numeric string costs
            // ~7 µs per call (same fix toNum already carries — see strToNumOr0)
            const char* p0 = s.c_str(); char* end = nullptr;
            errno = 0;
            long long v = std::strtoll(p0, &end, 10);
            if (end == p0 || errno == ERANGE) return 0; // no digits / overflow: stoll-catch parity
            size_t pos = (size_t)(end - p0);
            // the string is a wider numeric literal ("3.14", "1.23E4", "1/3"):
            // numify the whole thing, then truncate — like .Int on the numeric
            if (pos < s.size() && (s[pos] == '.' || s[pos] == 'e' || s[pos] == 'E' || s[pos] == '/')) {
                try {
                    double d = s[pos] == '/' ? (cnum::stod(s.substr(pos + 1)) == 0.0 ? 0.0
                                                : (double)v / cnum::stod(s.substr(pos + 1)))
                                             : cnum::stod(std::string(s));
                    if (std::isnan(d)) return 0;
                    if (d >= 9223372036854775807.0) return 9223372036854775807LL;
                    if (d <= -9223372036854775808.0) return -9223372036854775807LL - 1;
                    return (long long)d;
                } catch (...) {}
            }
            return v;
        }
        case VT::Match: { // matched text as a number (strtoll: no exception cost)
            const char* p0 = s.c_str(); char* end = nullptr;
            errno = 0;
            long long v = std::strtoll(p0, &end, 10);
            return (end == p0 || errno == ERANGE) ? 0 : v;
        }
        // A gather nothing has pulled from yet has an empty buffer: its number
        // is its length once read (`2 * gather { take 1; take 2 }` is 4), so
        // fill it first — forceLazy leaves an endless source alone.
        case VT::Array: forceLazy(*this); seqTouch(); return arr() ? (long long)arr()->size() : 0;
        case VT::Hash:
            if (Value held; proxyHeld(*this, held)) return held.toInt();
            // A tr/// StrDistance numifies to the substitution count.
            if (hash() && hashKind == "StrDistance") {
                auto b = hash()->find("before"), a = hash()->find("after");
                return strDistance(b != hash()->end() ? b->second.toStr() : std::string(),
                                   a != hash()->end() ? a->second.toStr() : std::string());
            }
            // A Proc / Proc::Async numifies to its exit status (+$proc), like Rakudo.
            if (hash() && (hashKind == "Proc" || hashKind == "Proc::Async")) {
                if (g_procSettle && hash()->count("live-tok")) g_procSettle(*this);
                auto it = hash()->find("exitcode");
                return it != hash()->end() ? it->second.toInt() : 0;
            }
            // A Bag/Mix numifies to its .total (sum of counts), not its .elems.
            if (hash() && (hashKind.rfind("Bag", 0) == 0 || hashKind.rfind("Mix", 0) == 0)) {
                double t = 0; for (auto& kv : *hash()) t += kv.second.toNum();
                return (long long)t;
            }
            // +$ptr is the ADDRESS. A Pointer holds { addr, of }, so the
            // generic "size of the hash" below made every pointer numify to 2.
            if ((hashKind == "Pointer" || hashKind == "CArray") && hash()) {
                auto it = hash()->find("addr");
                if (it != hash()->end()) return it->second.toInt();
            }
            // A Date numifies to its DAYCOUNT and a DateTime to its Instant
            // (Rakudo: Dateish does Numeric that way, and `$date == $n` compares
            // daycounts). Counting the hash's fields instead made two Dates of
            // the same day compare unequal whenever they held different fields.
            if (hashKind == "Date" || hashKind == "DateTime")
                if (hash()) return (long long)dateNumeric(*this);
            return hash() ? (long long)hash()->size() : 0;
        // A class deriving a built-in (`class Int64 is Int`) or a `but`/`does`
        // mixin over a value numifies to the value it BOXES — `toStr` has always
        // done this, and a numeric context has the same answer to give. Without
        // it BSON::Simple's `$buf.write-int64($pos, $_)` on an Int64 wrote 0.
        case VT::Object:
            return obj() && obj()->hasBoxed ? obj()->boxed().toInt() : 0;
        default: return 0;
    }
}

// Parse a leading number the way `std::stod` does, but WITHOUT throwing: an
// unparseable string is 0.0, which is what every caller here wanted anyway.
// (`p` ends in a NUL at p[n], as a CowStr's c_str() and a std::string's do:
// strtod reads to the first byte that is not part of a number)
static double strToNumOr0(const char* p, size_t n) {
    if (n == 0) return 0.0;
    // A leading Unicode MINUS SIGN (U+2212) counts as a minus, the way the full
    // numeric-string grammar already treats it — strtod stops dead at it, so
    // `"−0".Num` came back as +0e0 where `"-0".Num` was -0e0 and Roast tells
    // the two zeros apart through atan2 (S32-num/negative-zero.t).
    if (n >= 3 && std::memcmp(p, "\xE2\x88\x92", 3) == 0) {
        std::string ascii = "-" + std::string(p + 3, n - 3);
        return strToNumOr0(ascii.c_str(), ascii.size());
    }
    char* end = nullptr;
    errno = 0;
    double d = cnum::strtod(p, &end);
    if (end == p) return 0.0;   // nothing numeric at the front — stod would throw
    return d;
}

double Value::toNum() const {
    switch (t) {
        case VT::Bool: return b ? 1.0 : 0.0;
        case VT::Int:  return big() ? big()->toDouble() : (double)i;
        case VT::Num:  return n;
        case VT::Complex: // (see toInt) — the primitive answered 0 for every Complex;
            // a non-zero imaginary part has no Real value: NaN, never a silent 0
            return im() != 0 ? std::numeric_limits<double>::quiet_NaN() : n;
        case VT::Rat:
            if (ratN() && ratD() && ratD()->isZero()) // zero-denominator Rat numifies to ±Inf / NaN
                return ratN()->isZero() ? std::numeric_limits<double>::quiet_NaN()
                     : ratN()->sign > 0 ? std::numeric_limits<double>::infinity()
                                      : -std::numeric_limits<double>::infinity();
            if (ratN() && ratD()) {
                // both parts exactly representable → one division, one rounding
                auto dblExact = [](const BigInt& b) {
                    return b.mag.size() <= 1 ||
                           (b.fitsLL() && std::llabs(b.toLL()) <= (1LL << 53));
                };
                if (!(dblExact(*ratN()) && dblExact(*ratD()))) {
                    // Wide parts: two BigInt→double conversions and a division
                    // round three times. This used to long-divide to 19 decimal
                    // digits and let strtod round, which TRUNCATED first: a value
                    // halfway between two doubles, or just past halfway, came out
                    // an ulp low where Rakudo and IEEE round up (ORACLE-PLAN P2).
                    // ratioToDouble rounds once, in binary, ties to even.
                    double d = BigInt::ratioToDouble(*ratN(), *ratD());
                    return ratN()->sign < 0 ? -d : d;
                }
                return ratN()->toDouble() / ratD()->toDouble();
            }
            return 0.0;
        // `std::stod` THROWS on a non-numeric string, and numifying a string that
        // turns out not to be one is routine in an interpreter — the invocant of
        // every `"ab".method` call reaches here. A C++ exception per method call
        // cost ~7 microseconds each; `strtod` reports the same failure by leaving
        // `end == data()` and costs nothing.
        case VT::Str:
            if (hashKind == "Blob" || hashKind == "Buf") return (double)blobElems(); // element count, like .Int
            return strToNumOr0(s.c_str(), s.size());
        case VT::Match: return strToNumOr0(s.c_str(), s.size());
        // a DateTime's instant keeps its fractional seconds — toInt would truncate them
        case VT::Hash:
            if ((hashKind == "Date" || hashKind == "DateTime") && hash()) return dateNumeric(*this);
            // a (handled) Failure is NaN as a number, as Rakudo's; an unhandled
            // one has thrown before it is read (prefixNumeric, applyArith)
            if (hashKind == "Failure") return std::numeric_limits<double>::quiet_NaN();
            if (Value held; proxyHeld(*this, held)) return held.toNum();
            return (double)toInt();
        case VT::Object:   // as in toInt: a boxed built-in numifies as its box
            return obj() && obj()->hasBoxed ? obj()->boxed().toNum() : 0.0;
        default: return (double)toInt();
    }
}

// The last significant digit rounded UP, with carry — the tie candidate printf
// does not produce, since it breaks ties to even. Answers false when the carry
// would run past the leading digit (9.99… → 10.0), which needs an exponent
// change; the caller then simply tries a longer precision, as it did before.
static bool bumpLastDigit(char* s) {
    char* e = std::strchr(s, 'e');
    char* p = e ? e - 1 : s + std::strlen(s) - 1;
    for (; p >= s; p--) {
        if (*p == '.') continue;
        if (*p >= '0' && *p <= '8') { (*p)++; return true; }
        if (*p == '9') { *p = '0'; continue; }
        return false;                       // a sign, or something unexpected
    }
    return false;                           // carried off the front
}

static std::string numToStr(double n) {
    if (std::isinf(n)) return n < 0 ? "-Inf" : "Inf";
    if (std::isnan(n)) return "NaN";
    if (n == 0.0 && std::signbit(n)) return "-0"; // negative zero keeps its sign (Rakudo)
    // Rakudo's integer-form boundary is 1e16 (`1e15` prints 1000000000000000);
    // the range test runs FIRST — the cast is undefined past 2^63
    if (std::fabs(n) < 1e16 && n == (long long)n) {
        return std::to_string((long long)n);
    }
    // shortest decimal that round-trips to the same double (matches Rakudo's
    // Num.Str). cnum, not ostringstream: a host's std::locale::global would
    // put a comma in a stream, and a host's setlocale would break the
    // round-trip check — both corrupt the output for embedders only.
    // A subnormal carries fewer than 15 significant digits, so its shortest form
    // can be shorter than 15 (Rakudo: 3e-320 * 3 is 9e-320, not
    // 8.99989980464415e-320); search it from one digit up.
    char buf[40];
    for (int prec = std::fabs(n) < DBL_MIN ? 1 : 15; prec <= 17; prec++) {
        cnum::snprintf(buf, sizeof buf, "%.*g", prec, n);
        if (cnum::strtod(buf, nullptr) == n) return buf;
        // A value whose decimal expansion ENDS exactly halfway — every power of
        // two does, 2**-24 among them — is a tie, and printf breaks ties to
        // even. That can hand back the one neighbour which does NOT round-trip,
        // and this loop then went to a longer precision than Rakudo needs:
        // 5.9604644775390625e-08 where Rakudo prints 5.960464477539063e-08
        // (CBOR::Simple's half-float diagnostic asserts the shorter one).
        // The other tie candidate is the same digits with the last one rounded
        // UP instead of to even. It is accepted only if it round-trips, so this
        // can never widen the error — it only shortens the string.
        char alt[40];
        std::memcpy(alt, buf, sizeof alt);
        if (bumpLastDigit(alt) && cnum::strtod(alt, nullptr) == n) return alt;
    }
    cnum::snprintf(buf, sizeof buf, "%.17g", n);
    return buf;
}

static std::string ratToStr(const BigInt& num, const BigInt& den, bool fat) {
    if (den.isZero()) return "0";
    bool neg = (num.sign < 0) != (den.sign < 0);
    std::string sign = neg ? "-" : "";
    BigInt n = num.abs(), d = den.abs();
    BigInt whole;
    { BigInt rem; BigInt::divmod(n, d, whole, rem);
      if (rem.isZero()) return whole.isZero() ? "0" : sign + whole.toString(); // integer-valued
      // A Rat (not a FatRat) looks at its fraction as a Num first: one that is
      // 1e0 there is the next whole number (0.999999999999999999 is "1"), and
      // one too small for a Num (a denominator past 64 bits) is no fraction
      // (with a 64-bit denominator the fraction can only be 1e0 when what it
      // lacks of 1 is under a 2**53th of it: anything else skips the look)
      if (!fat && (!d.fitsU64() || d.toU64Wrap() - rem.toU64Wrap() <= (d.toU64Wrap() >> 52))) {
          const double f = BigInt::ratioToDouble(rem, d);
          if (f == 1.0) whole = whole + BigInt(1);
          if (f == 1.0 || (f == 0.0 && !d.fitsU64())) return whole.isZero() ? "0" : sign + whole.toString();
      } }
    // Rakudo Rational.Str: 6 fractional digits below a denominator of 100000;
    // from there a Rat gets #digits(denominator) + 1 and a FatRat
    // #digits(denominator) + #digits(whole part) + 5 — 6.019220737414433984,
    // not the Rat's 6.0192207374144 (issue #173). The value is rounded to
    // that many places, then trailing zeros are trimmed.
    long long denDigits = (long long)d.toString().size();
    long long fracDigits = denDigits < 6 ? 6
                         : fat ? denDigits + (long long)whole.toString().size() + 5
                               : denDigits + 1;
    BigInt scaled = n * BigInt(10).pow(fracDigits);
    BigInt q, r; BigInt::divmod(scaled, d, q, r);
    if ((r * BigInt(2) - d).sign >= 0) q = q + BigInt(1); // round half up
    std::string digits = q.toString();
    while ((long long)digits.size() <= fracDigits) digits = "0" + digits;
    std::string ipart = digits.substr(0, digits.size() - fracDigits);
    std::string fpart = digits.substr(digits.size() - fracDigits);
    while (!fpart.empty() && fpart.back() == '0') fpart.pop_back();
    std::string res = sign + ipart + (fpart.empty() ? "" : "." + fpart);
    return res == "-0" ? "0" : res;
}

// The elements of a Set, Bag or Mix, each with its weight (a 1 goes unsaid), in
// the order of what they say — the hash's own order is of no meaning, and the
// key an element is kept under is for looking up alone.
template <class Say>
static std::string quantText(const Value& q, const char* sep, bool isSet, Say say) {
    std::vector<std::pair<std::string, const Value*>> els;
    if (q.hash()) {
        els.reserve(q.hash()->size());
        for (auto& kv : *q.hash()) {
            const auto el = quantElem(*q.hash(), kv.first, kv.second);
            els.emplace_back(el ? say(*el) : kv.first, &kv.second);
        }
    }
    std::stable_sort(els.begin(), els.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::string out; bool first = true;
    for (auto& [text, weight] : els) {
        if (!first) out += sep;
        first = false;
        out += text;
        if (!isSet && !(weight->isNumeric() && weight->toNum() == 1.0)) out += "(" + weight->gist() + ")";
    }
    return out;
}

std::string Value::toStr() const {
    // (…but a list lazy BY DECLARATION is not read out to be stringified: it
    // Strs as its reified prefix and `...`, in the Array arm below)
    if (!declLazyLive(*this)) forceLazy(*this);   // an unpulled gather stringifies as its ELEMENTS, not as ()
    // (a Blob/Buf uses enumName() for its ENCODING, and a flavored IO::Path for its
    // OS grammar — neither is an enum key)
    if (!enumName().empty() && hashKind != "Blob" && hashKind != "Buf" && hashKind != "IO") {
        // a CArray built here (enumName() is its element type) Strs as its
        // elements, space-joined, as Rakudo's does
        if (t == VT::Str && hashKind == "CArray" && g_carrayStr) return g_carrayStr(*this);
        // a Str-VALUED member stringifies to its value (`enum E (x => "val")`:
        // ~x is "val"), an Int-valued one to its key — Rakudo-verified both ways
        if (t == VT::Int && pairVal() && pairVal()->t == VT::Str) return pairVal()->s.copyText();
        return enumName();
    }
    // …and the enum's TYPE OBJECT, undefined, is "" (the interpreter's strOf
    // warns about it first)
    if (t == VT::Array && !enumType().empty() && isEnumTypeObject(*this)) return "";
    if (isAllomorph()) return std::string(s); // the allomorph's source string ("0123", "1/3", …)
    // an Instant says what it is: `say now` and `~now` are "Instant:1704067274"
    // in Rakudo, both .Str and .gist (its number is .Numeric / .tai / .to-posix)
    if ((t == VT::Int || t == VT::Rat || t == VT::Num) && hashKind == "Instant") {
        Value bare = *this; bare.hashKind = "";
        return "Instant:" + bare.toStr();
    }
    // a BacktraceFrame stringifies as its backtrace line (newline included),
    // so joining frames gives the backtrace text again
    if (t == VT::Hash && hash() && hashKind == "BacktraceFrame") {
        auto get = [&](const char* k) -> const Value* {
            auto it = hash()->find(k); return it == hash()->end() ? nullptr : &it->second;
        };
        const Value* c = get("code");
        std::string kind = "block", name = "<unit>";
        if (c && c->t == VT::Code && c->code()) {
            name = c->code()->ci().name;
            kind = c->code()->ci().isMethod ? "method" : c->code()->ci().isBlock || name.empty() ? "block" : "sub";
        }
        const Value* f = get("file");
        const Value* l = get("line");
        return "  in " + kind + (name.empty() ? std::string() : " " + name) + " at " +
               (f ? f->toStr() : std::string()) + " line " + (l ? l->toStr() : std::string("0")) + "\n";
    }
    // $*KERNEL / $*DISTRO / $*VM stringify as their NAME (`$*KERNEL eq 'darwin'`)
    if (t == VT::Hash && hash() && (hashKind == "Kernel" || hashKind == "Distro" || hashKind == "VM")) {
        auto it = hash()->find("name");
        if (it != hash()->end()) return it->second.toStr();
    }
    // a Pod block stringifies as any object does, `Pod::Block::Named<id>`, as
    // Rakudo's; a declarator block is the text of its contents (`~&f.WHY`)
    if (t == VT::Hash && hashKind == "Pod" && hash() && hash()->count("podclass") &&
        hash()->at("podclass").s.str() != "Pod::Block::Declarator")
        return hash()->at("podclass").s.copyText() + "<" + std::to_string((uintptr_t)hash()) + ">";
    if (t == VT::Hash && hashKind == "Pod" && hash() && hash()->count("contents")) {
        std::string o;
        const Value& c = hash()->at("contents");
        if (c.t == VT::Array && c.arr()) for (auto& x : *c.arr()) o += x.toStr();
        else o = c.toStr();
        return o;
    }
    switch (t) {
        case VT::Nil:
        case VT::Any:  return "";
        case VT::Bool: return b ? "True" : "False";
        case VT::Int:  return big() ? big()->toString() : std::to_string(i);
        case VT::Num:  return numToStr(n);
        case VT::Complex: {
            std::string r = numToStr(n);
            std::string i2 = numToStr(im());
            // an Inf/NaN imaginary part is written `Inf\i`: `Infi` would read back
            // as a name, not a number
            return r + (im() < 0 || i2[0] == '-' ? "" : "+") + i2 + (std::isfinite(im()) ? "i" : "\\i");
        }
        case VT::Rat:
            // Rakudo dies on Str-coercing a zero-denominator Rat, naming the
            // numerator (normalised to 1 or -1) unless it is 0 — and the
            // exception carries it, as `$!.numerator` (S32-num/rat.t)
            if (ratN() && ratD() && ratD()->isZero()) {
                std::string msg = "Attempt to divide " + (ratN()->isZero() ? std::string() : ratN()->toString() + " ") +
                                  "by zero when coercing Rational to Str";
                throw RakuError{g_revInterp ? g_revInterp->makeTypedEx("X::Numeric::DivideByZero",
                                                                       {{"numerator", Value::bigint(*ratN())}}, msg)
                                            : Value::typeObj("X::Numeric::DivideByZero"), msg};
            }
            return (ratN() && ratD()) ? ratToStr(*ratN(), *ratD(), fatRat()) : "0";
        case VT::Str:  return std::string(s);
        // IterationEnd is a SENTINEL, not a type object — it stringifies bare.
        //
        // A type object STRINGIFIES EMPTY (Rakudo warns and yields ""); the
        // parenthesised `(Int)` form is its GIST, which is a different question —
        // `~Int`, `"{Int}"`, `put Int` and `.join` all want the empty string.
        //
        // This was tried once and backed out, because quanthash keys were built
        // straight from toStr: every type object then keyed on the SAME empty
        // string and `Set (|) Set` rendered `Set.new("(Set)")` against Rakudo's
        // `Set.new("")`, costing 48 assertions across the four set-operator
        // files. baggyKeyStr now opens with its own `v.t == VT::Type` arm that
        // keys on the gist, which is exactly the "give makeBaggy its own key
        // function first" the old note asked for — so the blocker is gone.
        case VT::Type: return s == "IterationEnd" ? std::string(s) : std::string();
        case VT::Pair: return s + "\t" + (pairVal() ? pairVal()->toStr() : "");
        case VT::Range: {
            // a finite Range stringifies to its elements (`put 1..5` → 1 2 3 4 5);
            // an ENDLESS one has no end to lay out, so it keeps the endpoint form
            // with the runaway side written `*` — `(1..Inf).Str` is "1..*" and
            // `(-Inf..0).Str` is "*..0", the same as Rakudo. (The stored endpoint
            // objects keep their own spelling on the finite side: 1.5..*.)
            if ((rTo() >= 9000000000000000000LL || rFrom() <= -9000000000000000000LL ||
                 (rNum() && (std::isinf(n) || std::isinf(im())))) && ofType() != "Str") {
                const RangeEnds* re = rangeEnds(*this);
                auto side = [&](bool high) {
                    bool inf = rNum() ? std::isinf(high ? im() : n)
                                    : (high ? rTo() >= 9000000000000000000LL
                                            : rFrom() <= -9000000000000000000LL);
                    if (inf) return std::string("*");
                    if (re) return (high ? re->to : re->from).toStr();
                    if (rNum()) return Value::number(high ? im() : n).toStr();
                    return std::to_string(high ? rTo() : rFrom());
                };
                return side(false) + (rExFrom() ? "^" : "") + ".." + (rExTo() ? "^" : "") + side(true);
            }
            if (ofType() == "Str" && isStrEndsRange(*this) && g_strRangeElems) {
                std::string out2;
                for (auto& e : g_strRangeElems(*this)) { if (!out2.empty()) out2 += " "; out2 += e.s.str(); }
                return out2;
            }
            if (ofType() == "Str") { // Str range: space-join the chars
                long long lo = rFrom() + (rExFrom() ? 1 : 0), hi = rTo() - (rExTo() ? 1 : 0);
                std::string out2;
                for (long long k2 = lo; k2 <= hi; k2++) { if (k2 != lo) out2 += " "; out2 += cpToU8((uint32_t)k2); }
                return out2;
            }
            if (rNum()) { // fractional: space-join the stepped elements
                std::string out2; bool first = true;
                double lo = n + (rExFrom() ? 1.0 : 0.0);
                for (double x = lo; rExTo() ? x < im() - 1e-9 : x <= im() + 1e-9; x += 1.0) {
                    if (!first) out2 += " "; first = false; out2 += Value::number(x).toStr();
                }
                return out2;
            }
            long long lo = rFrom() + (rExFrom() ? 1 : 0), hi = rTo() - (rExTo() ? 1 : 0);
            std::string out2;
            for (long long k2 = lo; k2 <= hi; k2++) { if (k2 != lo) out2 += " "; out2 += std::to_string(k2); }
            return out2;
        }
        case VT::Array: {
            seqTouch();   // …as does its Str (SeqToken)
            ReprDepthGuard g; if (g.tooDeep()) return "...";
            ReprCycleGuard cg(arr()); if (cg.cyc) return "...";
            // a Uni / NFC / NFD / NFKC / NFKD stringifies back to its TEXT, not to
            // the codepoint numbers — `"$u"` is Ḍ, not "68 803"
            if (s == "Uni" || s == "NFC" || s == "NFD" || s == "NFKC" || s == "NFKD") {
                std::string out;
                if (arr()) for (auto& c : *arr()) out += cpToU8((uint32_t)c.toInt());
                return out;
            }
            std::string out;
            if (arr()) for (size_t k = 0; k < arr()->size(); k++) {
                if (k) out += " ";
                out += (*arr())[k].toStr();
            }
            // a LAZY list Strs as what it has reified and `...` for the rest —
            // `my @e = lazy 1..3; @e[1]; ~@e` is "1 2 ...", an unread one "..."
            if (ext() && (endlessLazy(*this) || declLazyLive(*this)))
                return out.empty() ? std::string("...") : out + " ...";
            return out;
        }
        case VT::Hash: {
            if (Value held; proxyHeld(*this, held)) return held.toStr();
            // (an unhandled Failure throws before it is asked for its text)
            if (hashKind == "Failure" && hash()) return gist();
            // a bare `Mu.new` / `Any.new` instance has no attributes to show
            if (hashKind == "Mu" || hashKind == "Any") return hashKind + ".new";
            if (hashKind == "Label" && hash()) {   // `FOO -e:1`
                auto f = [&](const char* k) { auto it = hash()->find(k); return it != hash()->end() ? it->second.toStr() : std::string(); };
                return f("name") + " " + f("file") + ":" + f("line");
            }
            // an Attribute Strs as its declaration ("Int $!private"), like its
            // gist — the key\tvalue dump below leaked into Data::Dump's output
            if (hashKind == "Attribute" && hash()) {
                std::string tn = hash()->count("type") ? hash()->at("type").toStr() : "";
                std::string nm = hash()->count("name") ? hash()->at("name").toStr() : "";
                return (tn.empty() ? "" : tn + " ") + nm;
            }
            // "$ptr" is the pointer's own text, not the key\tvalue dump —
            // interpolating one produced a two-line "addr\t140…\nof\t".
            if ((hashKind == "Pointer" || hashKind == "CArray") && hash() && hash()->count("addr")) {
                // the element type lives in the "of" ENTRY (as .gist reads it),
                // not in the ofType field
                std::string of = hash()->count("of") ? hash()->at("of").toStr() : "";
                return ncPointerText(hashKind.str(), of, hash()->at("addr").toInt());
            }
            if (hashKind == "Format" && hash() && hash()->count("fmt")) return hash()->at("fmt").toStr();
            // An IO::Handle Strs as its PATH — `"foo".IO.open.Str` is "foo".
            // Without this it fell through to the key\tvalue dump below.
            if (hashKind == "CompUnit" && hash() && hash()->count("short-name")) return hash()->at("short-name").toStr();
            if (hashKind == "FileHandle" && hash() && hash()->count("path"))
                return hash()->at("path").toStr();
            // a standard handle has no path field — it Strs as the name of the
            // IO::Special its `.path` answers, not as a dump of its slots
            if (hashKind == "FileHandle" && hash() && hash()->count("std")) {
                const std::string w = hash()->at("std").toStr();
                return w == "err" ? "<STDERR>" : w == "in" ? "<STDIN>" : "<STDOUT>";
            }
            // …and a PIPE has no path at all: it Strs as nothing
            if (hashKind == "FileHandle" && hash() && hash()->count("proc-owner")) return "";
            if (hashKind == "StrDistance" && hash() && hash()->count("after"))
                return hash()->at("after").toStr(); // "$dist" is the resulting string
            if ((hashKind == "Date" || hashKind == "DateTime") && hash()) {
                // a stored `:formatter` is THE stringifier: `$d eq '29/12/2015'`
                // and `"$d"` have to agree, and Test's `is` compares here
                std::string fd;
                if (hash()->count("formatter") && g_dateFormat && g_dateFormat(*this, fd)) return fd;
                return dateGist(*hash(), hashKind == "Date");
            }
            // Setty/Baggy .Str is the elements space-joined — `elem(weight)`
            // for a non-1 Bag/Mix weight — NOT the generic key\tvalue dump
            // (`say ([(^)] @words).Str` prints "orange", not "orange\tTrue")
            if (hashKind == "Set" || hashKind == "SetHash" ||
                hashKind == "Bag" || hashKind == "BagHash" ||
                hashKind == "Mix" || hashKind == "MixHash") {
                ReprDepthGuard g; if (g.tooDeep()) return "...";
                bool isSet = hashKind[0] == 'S';
                return quantText(*this, " ", isSet, [](const Value& el) { return el.toStr(); });
            }
            ReprDepthGuard g; if (g.tooDeep()) return "...";
            ReprCycleGuard cg(hash()); if (cg.cyc) return "...";
            std::string out;
            if (hash()) {
                std::vector<const std::pair<const std::string, Value>*> ents;
                ents.reserve(hash()->size());
                for (auto& kv : *hash()) ents.push_back(&kv);
                std::sort(ents.begin(), ents.end(),
                          [](auto* a, auto* b) { return a->first < b->first; });
                bool first = true;
                for (auto* kvp : ents) {
                    if (!first) out += "\n"; first = false;
                    // an object hash indexes by identity; print the key itself
                    const Value* ok = hash()->objKey(kvp->first);
                    if (!ok && kvp->second.elemKey()) ok = kvp->second.elemKey().get();
                    out += (ok ? ok->toStr() : kvp->first) + "\t" + kvp->second.toStr();
                }
            }
            return out;
        }
        // a NAMED routine gists as its `&`-reference; an anonymous block keeps
        // the generic form (Rakudo prints an address there, which is not
        // reproducible and not worth reproducing)
        // …and a METHOD as its bare name: `C.^methods` says (foo bar)
        case VT::Code: return code() && !code()->ci().name.empty() &&
                              code()->ci().name.rfind("anon", 0) != 0
                            ? (code()->ci().isMethod ? std::string() : std::string("&")) + code()->ci().name
                            : "sub { ... }";
        case VT::Whatever: return "*";
        case VT::Object:
            if (obj() && obj()->hasBoxed) return obj()->boxed().toStr(); // but/does mixin over a value
            if (obj() && obj()->cls && obj()->cls->name.rfind("X::", 0) == 0) { // exceptions stringify to their message
                auto it = obj()->attrs.find("message");
                if (it != obj()->attrs.end() && it->second.t == VT::Str) return it->second.s.copyText();
            }
            // Rakudo's default Mu.Str is `Name<identity>` — DISTINCT per object.
            // `isnt $a, $a.clone` is a string compare and must see two objects.
            return obj() && obj()->cls
                ? obj()->cls->shown() + "<" + std::to_string((uintptr_t)obj()) + ">"
                : "Object";
        case VT::Regex: return std::string(s);
        case VT::Match: return std::string(s);
    }
    return "";
}

std::string Value::gist() const {
    // a Tap is an opaque handle: Rakudo shows `Tap.new`, not its record
    if (t == VT::Hash && hashKind == "Tap") return "Tap.new";
    // …and a tr/// StrDistance its constructor, as its `.raku` (Rakudo's Mu.gist)
    if (t == VT::Hash && hashKind == "StrDistance" && g_rakuRepr) return g_rakuRepr(*this);
    // `Unicode.new` (#252) shows its constructor, as Mu.gist does in Rakudo
    if (t == VT::Hash && hashKind == "Unicode" && hash() && hash()->count("version") && hash()->count("NFG"))
        return "Unicode.new(version => " + hash()->at("version").gist() + ", NFG => Bool::" +
               (hash()->at("NFG").truthy() ? "True)" : "False)");
    // …and a Pointer is its package and address: `NativeCall::Types::Pointer<0x10>`
    if (t == VT::Hash && hashKind == "Pointer" && hash() && hash()->count("addr"))
        return "NativeCall::Types::" + ncPointerText("Pointer", "", hash()->at("addr").toInt());
    // an enum's TYPE OBJECT is its pair list here, and gists as the type it is,
    // nested too: `say (Color, 1)` is ((Color) 1), by its short name as a class
    // is: `B::Idx` is (Idx)
    if (t == VT::Array && !enumType().empty() && isEnumTypeObject(*this)) {
        std::string n = enumType().str();
        auto sep = n.rfind("::");
        return "(" + (sep == std::string::npos ? n : n.substr(sep + 2)) + ")";
    }
    // an object of a class with its OWN `.gist` renders by it, nested too (and a Pod block)
    if ((t == VT::Object || t == VT::Type || (t == VT::Hash && hashKind == "Pod")) && g_objMethodStr) {
        std::string o; if (g_objMethodStr(*this, "gist", o)) return o;
    }
    // …and the DEFAULT gist of an object is its `.raku` (Mu.gist): `[Bar.new(:1x)]`
    // shows `[Bar.new(x => 1)]`, not an address
    if (t == VT::Object && obj() && obj()->cls && !obj()->hasBoxed && g_rakuRepr &&
        obj()->cls->name.rfind("X::", 0) != 0 && !obj()->attrs.count("__native_ptr"))
        return g_rakuRepr(*this);
    // A CONTAINER gists as what it HOLDS — `.raku` already does (rakuRepr), and
    // without the same here a bound slot rendered as its own FETCH/STORE pair:
    // `say ('k' => my $v)` printed the closures instead of `k => (Any)`.
    if (t == VT::Hash && hashKind == "Proxy" && hash() && g_deproxy) {
        Value held = g_deproxy(*this);
        if (!(held.t == VT::Hash && held.hashKind == "Proxy")) return held.gist();
    }
    // a list lazy BY DECLARATION gists as one before anything pulls it whole
    // (`my @e = lazy 1..3; say @e` is [...]), as an endless one does below
    if (declLazyLive(*this)) return isList ? "(...)" : "[...]";
    forceLazy(*this);   // …and gists as them too: `say gather { take 1 }` is (1)
    // an ENDLESS sequence must not pass its cached prefix off as the whole
    // list: a Seq gists as Rakudo's "(...)", a lazy Array shows what is
    // reified and marks the rest — nested elements included (this is the one
    // renderer every container's gist recurses through)
    if (endlessLazy(*this)) {
        // Neither form shows what happens to be reified: Rakudo prints `(...)`
        // for a lazy Seq or List and `[...]` for a lazy Array, whatever has
        // been pulled (sheet LA-02).
        return isList ? "(...)" : "[...]";
    }
    if (isAllomorph()) return std::string(s); // IntStr `<0123>`.gist is "0123"
    // a HANDLED Failure gists as its message, marked (an unhandled one
    // detonates before anything asks it for a gist)
    if (t == VT::Hash && hashKind == "Failure" && hash()) {
        auto m = hash()->find("message");
        return "(HANDLED) " + (m != hash()->end() ? m->second.toStr() : std::string("Failed"));
    }
    // an IO::Path gists as the expression that makes one: `"foo/bar".IO`
    // (.Str stays the bare path)
    if (t == VT::Str && hashKind == "IO") {
        // only a quote is escaped — a backslash is an ordinary path character
        // here, and Rakudo shows it verbatim (`"C:\foo".IO`)
        std::string q = "\"";
        for (char c : s) { if (c == '"') q += '\\'; q += c; }
        return q + "\".IO";
    }
    // `$*IN.path` is an IO::Special, and it shows as the expression that makes
    // one — the bare `<STDIN>` is its .Str, one level down, and printing that
    // for the gist made a standard handle's path indistinguishable from a file
    // literally named "<STDIN>".
    if (t == VT::Str && hashKind == "IO::Special")
        return "IO::Special.new(\"" + s + "\")";
    // A CArray gists (and `.raku`s) as Rakudo's does, element type and all —
    // its enumName() is that type, and the enum arm below printed just "int32".
    if (t == VT::Str && hashKind == "CArray")
        return "NativeCall::Types::CArray" + (enumName().empty() ? std::string() : "[" + enumName().str() + "]") + ".new";
    if (!enumName().empty() && hashKind != "Blob" && hashKind != "Buf" && hashKind != "IO") {
        // a Junction gists with its eigenstates: any(1, 2, 3)
        if (t == VT::Array && arr() &&
            (enumName() == "any" || enumName() == "all" || enumName() == "one" || enumName() == "none")) {
            ReprDepthGuard g; if (g.tooDeep()) return enumName() + "(...)";
            std::string out = enumName() + "(";
            for (size_t k = 0; k < arr()->size(); k++) {
                if (k) out += ", ";
                out += (*arr())[k].gist();
            }
            return out + ")";
        }
        return enumName();
    }
    switch (t) {
        case VT::Nil:  return "Nil";
        case VT::Any:  return "(Any)";
        case VT::Type:
            // IterationEnd is a SENTINEL, not a type object — it gists bare
            if (s == "IterationEnd") return std::string(s);
            // A type object gists by its SHORT name — Rakudo renders `.^shortname`,
            // the last `::` segment: `IO::Path` is `(Path)`, `X::AdHoc` is
            // `(AdHoc)`, `Hash::Ordered` is `(Ordered)`. The parameterization stays
            // attached (`Array[Int]` is `(Array[Int])`), and `.raku`/`.^name` keep
            // answering the full name.
            {
                // a ROLE PUN gists under the name it was written with, not the
                // registry key that keeps two `Foo[Int]` the same type
                std::string short_ = g_typeDispName ? g_typeDispName(std::string(s)) : std::string();
                if (short_.empty()) short_ = s;
                auto sep = short_.rfind("::", short_.find('['));
                if (sep != std::string::npos) short_ = short_.substr(sep + 2);
                // …and a definiteness-constrained one keeps its smiley: `(Int:U)`
                const char* sm = i == 1 ? ":D" : i == 2 ? ":U" : "";
                return "(" + withoutOwnMark(ofType().empty() ? short_ : short_ + "[" + ofType() + "]") + sm + ")";
            }
        // a Regex gists as the literal that makes it, `rx/a/` — not as its bare
        // pattern text (which is what .Str answers, and what the engine consumes)
        case VT::Regex: if (g_rakuRepr) return g_rakuRepr(*this); return std::string(s);
        case VT::Array: {
            seqTouch();   // …and its gist (SeqToken)
            ReprDepthGuard g; if (g.tooDeep()) return isList ? "(...)" : "[...]";
            ReprCycleGuard cg(arr()); if (cg.cyc) return isList ? "(...)" : "[...]";
            // a Capture gists as the literal that makes it, `\(1, :a(2))`
            if (hashKind == "Capture" && g_rakuRepr) return g_rakuRepr(*this);
            // A Uni / NFC / NFD / NFKC / NFKD is an array of codepoints tagged in
            // `s`, and renders as `NFD:0x<0044 0323>`. That lived only in the .gist
            // METHOD arm, so a direct `$u.gist` was right while `say $u`, string
            // interpolation and any container holding one printed the raw array
            // `[68 803]`. Rendering belongs to the value, not to one method.
            // ORIGINAL codepoint order — never routed through uniNormalize.
            if (s == "Uni" || s == "NFC" || s == "NFD" || s == "NFKC" || s == "NFKD") {
                char buf[16];
                std::string body;
                if (arr()) for (size_t k = 0; k < arr()->size(); k++) {
                    if (k) body += " ";
                    std::snprintf(buf, sizeof buf, "%04x", (unsigned)(*arr())[k].toInt()); // lowercase, as Rakudo
                    body += buf;
                }
                return s + ":0x<" + body + ">";
            }
            std::string out = isList ? "(" : "[";
            // a HOLE in an Array reads as the element default — `my Int @a;
            // @a[4]++` gists `[(Int) (Int) (Int) (Int) 1]`, and `is default(42)`
            // shows 42 — where a bare hole in an untyped one is (Any) as ever
            std::string holeGist;
            if (!isList && arr()) {
                if (elemDefault()) holeGist = elemDefault()->gist();
                else if (!ofType().empty() && typeNameLead(ofType()[0]))
                    holeGist = "(" + ofType().substr(0, ofType().find(',')) + ")";
            }
            if (arr()) for (size_t k = 0; k < arr()->size(); k++) {
                // Rakudo caps a list's gist at 100 elements and marks the rest
                // with an ellipsis (`.Str`/`.raku` stay complete)
                if (k == 100) { out += " ..."; break; }
                if (k) out += " ";
                const Value& e = (*arr())[k];
                out += (!holeGist.empty() && e.t == VT::Any) ? holeGist : e.gist();
            }
            return out + (isList ? ")" : "]");
        }
        case VT::Pair: {
            // GIST the key rather than stringify it: a non-Str key keeps its own
            // rendering (`(1 2) => 3`), and a Pair key is parenthesised so the two
            // arrows do not run together (`(red => 2) => apples`). Only the KEY —
            // Rakudo leaves a Pair VALUE bare.
            std::string k = hasPairKey() ? (nonStrKey().t == VT::Nil ? std::string("Nil") : nonStrKey().gist()) : std::string(s);
            if (hasPairKey() && nonStrKey().t == VT::Pair) k = "(" + k + ")";
            return k + " => " + (pairVal() ? pairVal()->gist() : "");
        }
        case VT::Str:
            if (hashKind == "Version") return "v" + s; // v1.2.3.gist is "v1.2.3" (.Str is "1.2.3")
            if (hashKind == "Buf" || hashKind == "Blob") { // Buf:0x<01 02 03> / Buf[uint8]:0x<…>
                // an encoding names its own type (`utf8:0x<…>`); otherwise the
                // kind plus its element-type parameter
                std::string h = (!enumName().empty() ? enumName()
                                 : hashKind + (ofType().empty() ? "" : "[" + ofType() + "]")) + ":0x<";
                static const char* hx = "0123456789ABCDEF";
                // one group per ELEMENT, big-endian — a blob32 shows 00000001,
                // not the four little-endian bytes it is stored as
                int w = blobElemSize(); if (w < 1) w = 1;
                // …and at most the first 100 of them, then `...`
                for (size_t k = 0; k + (size_t)w <= s.size(); k += (size_t)w) {
                    if (k) h += ' ';
                    if (k / (size_t)w >= 100) { h += "..."; break; }
                    for (int b = w - 1; b >= 0; b--) {
                        unsigned char c = (unsigned char)s[k + (size_t)b];
                        h += hx[c >> 4]; h += hx[c & 15];
                    }
                }
                return h + ">";
            }
            return std::string(s);
        case VT::Range: { // gist keeps the endpoint form (Str expands the elements)
            const char* exF = rExFrom() ? "^" : "";
            const char* exT = rExTo() ? "^" : "";
            // `0..^N` renders as `^N` — Rakudo shows the short form for gist AND
            // .raku. It is exactly the Int-zero case: `0.0..^5`, `0..^5e0` and
            // `0..^0.5` all keep the long form, so a non-Int endpoint on either
            // side (rNum, or a stored RangeEnds spelling) falls through below.
            // (an endless `^Inf` is NOT abbreviated: Rakudo gists it 0..^Inf)
            if (!rExFrom() && rExTo() && rFrom() == 0 && !rNum() && ofType() != "Str" && !rangeEnds(*this) &&
                rTo() < 9000000000000000000LL) {
                std::ostringstream os; os << "^" << rTo();
                return os.str();
            }
            if (ofType() == "Str" && !rangeEnds(*this))
                return "\"" + cpToU8((uint32_t)rFrom()) + "\"" + exF + ".." + exT + "\"" + cpToU8((uint32_t)rTo()) + "\"";
            // endpoints written as something other than plain Ints render as
            // themselves: `1/2 .. 1/3` is 0.5..<1/3>, not 0..0
            if (const RangeEnds* re = rangeEnds(*this))
                if (g_rakuRepr)
                    return rangeIsUpto(*this, *re) ? "^" + g_rakuRepr(re->to)
                                                   : g_rakuRepr(re->from) + exF + ".." + exT + g_rakuRepr(re->to);
            if (rNum()) return Value::number(n).toStr() + exF + ".." + exT + Value::number(im()).toStr();
            // an endpoint that ran away is Inf, not the long long it is parked in:
            // `(1..*).gist` is 1..Inf (Rakudo), not 1..9223372036854775807
            std::ostringstream os;
            if (rFrom() <= -9000000000000000000LL) os << "-Inf"; else os << rFrom();
            os << exF << ".." << exT;
            if (rTo() >= 9000000000000000000LL) os << "Inf"; else os << rTo();
            return os.str();
        }
        case VT::Hash: {
            // plain Hash: {a => 1, b => 2}; Map: Map.new((a => 1)); Set/Bag/Mix
            // families: Kind(elems). Everything else (Date, Failure, …) keeps
            // its toStr form via the default below.
            if (hashKind == "Attribute" && hash()) { // Str $!name
                std::string tn = hash()->count("type") ? hash()->at("type").s.copyText() : std::string("Mu");
                std::string nm = hash()->count("name") ? hash()->at("name").s.copyText() : std::string();
                return (tn.empty() ? "Mu" : withoutOwnMark(tn)) + " " + nm;
            }
            // $*RAKU / $*RAKU.compiler. These carry no data of their own — every
            // accessor is computed in methodCallInner — so gist fell through to
            // toStr and `say $*RAKU` printed NOTHING. The constructor now leaves
            // the two fields the rendering needs, as FileHandle does below.
            if ((hashKind == "Raku" || hashKind == "Compiler") && hash()) {
                auto n = hash()->find("name"), v = hash()->find("ver");
                if (n != hash()->end() && v != hash()->end())
                    return n->second.s + " (" + v->second.s + ")";
            }
            if (hashKind == "Scalar" && hash()) { // a .VAR container gists as its value
                auto it = hash()->find("value");
                return it != hash()->end() ? it->second.gist() : "(Any)";
            }
            if (hashKind == "CompUnit" && hash()) {   // the module's name
                auto n = hash()->find("short-name");
                return n != hash()->end() ? n->second.toStr() : std::string();
            }
            // Same story as Proc below: an IO::Handle had no rendering of its own,
            // so `say $fh` and `$fh.Str` dumped buffer/mode/path as a hash. Rakudo
            // gists it as IO::Handle<"path".IO>(opened) and Strs it as the PATH.
            if (hashKind == "FileHandle" && hash()) {
                auto it = hash()->find("path");
                std::string path = it != hash()->end() ? it->second.toStr() : "";
                bool closed = hash()->count("closed") && hash()->at("closed").truthy();
                std::string q = "\"";
                for (char c : path) { if (c == '\\' || c == '"') q += '\\'; q += c; }
                q += "\"";
                // $*ARGFILES is an IO::ArgFiles, and renders as one
                if (hash()->count("argfiles"))
                    return path.empty() ? "IO::ArgFiles(opened on $*IN)"
                                        : "IO::ArgFiles(opened on " + q + ".IO)";
                const char* state = closed ? "closed" : "opened";
                // a pipe has no path to name, and says so
                if (hash()->count("proc-owner"))
                    return std::string("IO::Pipe<(IO)>(") + state + ")";
                // a standard handle's path is an IO::Special, and the gist
                // shows that rather than an empty quoted path
                auto st = hash()->find("std");
                if (st != hash()->end()) {
                    std::string nm = st->second.toStr() == "err" ? "<STDERR>"
                                   : st->second.toStr() == "in"  ? "<STDIN>" : "<STDOUT>";
                    return "IO::Handle<IO::Special.new(\"" + nm + "\")>(" + state + ")";
                }
                return "IO::Handle<" + q + ".IO>(" + state + ")";
            }
            // A Proc gists as a Proc, not as a dump of its internals. Falling
            // through to the generic hash rendering printed every slot including
            // out-str — so `say shell("ls")` showed the listing TWICE: once echoed
            // as the child ran, once inside the Proc's own gist.
            if ((hashKind == "Proc" || hashKind == "Proc::Async") && hash()) {
                auto fld = [&](const char* k) -> const Value* {
                    auto it = hash()->find(k); return it != hash()->end() ? &it->second : nullptr;
                };
                std::string cmd = "()";
                if (const Value* av = fld("argv")) {
                    cmd = "(";
                    if (av->arr()) for (size_t k = 0; k < av->arr()->size(); k++) {
                        if (k) cmd += ", ";
                        // .raku-style, so a Str argument keeps its quotes the way
                        // Rakudo shows them: command => ("ls",)
                        cmd += g_rakuRepr ? g_rakuRepr((*av->arr())[k]) : (*av->arr())[k].gist();
                        if (av->arr()->size() == 1) cmd += ",";   // a one-element list keeps its comma
                    }
                    cmd += ")";
                }
                if (g_procSettle && hash()->count("live-tok")) g_procSettle(*this);
                const Value* ec = fld("exitcode");
                const Value* pid = fld("pid");
                return hashKind + ".new(in => IO::Pipe, out => IO::Pipe, err => IO::Pipe, "
                       "os-error => Str, exitcode => " + (ec ? ec->gist() : "0") +
                       ", signal => 0, pid => " + (pid ? pid->gist() : "Any") +
                       ", command => " + cmd + ")";
            }
            if (hashKind.empty() || hashKind == "Map" || hashKind == "Stash") {
                ReprDepthGuard g; if (g.tooDeep()) return "{...}";
                ReprCycleGuard cg(hash()); if (cg.cyc) return "{...}";
                // Sorted by key — the payload iterates in insertion order, but
                // Hash.gist prints sorted (Rakudo does the same sort here).
                std::vector<const std::pair<const std::string, Value>*> ents;
                if (hash()) { ents.reserve(hash()->size()); for (auto& kv : *hash()) ents.push_back(&kv); }
                std::sort(ents.begin(), ents.end(),
                          [](auto* a, auto* b) { return a->first < b->first; });
                std::string body;
                for (size_t k = 0; k < ents.size(); k++) {
                    // A hash gist is CAPPED at 100 pairs and marks the rest,
                    // exactly as a list gist is (sheet HM-11) — .Str and .raku
                    // stay complete. Without it a `say %h` on a big hash dumped
                    // the whole table.
                    if (k == 100) { body += ", ..."; break; }
                    if (k) body += ", ";
                    // an OBJECT hash indexes by identity, so the printable key
                    // is the object it kept beside the entry, not the index
                    const Value* ok = hash()->objKey(ents[k]->first);
                    if (!ok && ents[k]->second.elemKey()) ok = ents[k]->second.elemKey().get();
                    body += (ok ? ok->gist() : ents[k]->first) + " => " + ents[k]->second.gist();
                }
                if (hashKind == "Map") return "Map.new((" + body + "))";
                return "{" + body + "}";
            }
            if (hashKind == "Set" || hashKind == "SetHash" ||
                hashKind == "Bag" || hashKind == "BagHash" ||
                hashKind == "Mix" || hashKind == "MixHash") {
                ReprDepthGuard g; if (g.tooDeep()) return hashKind + "(...)";
                bool isSet = hashKind[0] == 'S';
                return hashKind + "(" + quantText(*this, " ", isSet, [](const Value& el) { return el.gist(); }) + ")";
            }
            // A Signature/Parameter carries its rendering in "str"; without this it
            // falls through to the generic Hash Str and dumps forty tab-separated
            // attribute lines.
            if ((hashKind == "Signature" || hashKind == "Parameter") && hash()) {
                auto it = hash()->find("str");
                if (it != hash()->end()) return it->second.s.copyText();
            }
            // a Label: `Label<FOO>(at -e:1, '<HERE>FOO: for 1 { …')`
            if (hashKind == "Label" && hash()) {
                auto f = [&](const char* k) { auto it = hash()->find(k); return it != hash()->end() ? it->second.toStr() : std::string(); };
                return "Label<" + f("name") + ">(at " + f("file") + ":" + f("line") + ", '" + f("context") + "')";
            }
            return toStr();
        }
        case VT::Match: {
            if (md() && md()->failed) return "#<failed match>";
            // Rakudo's Match.gist: ｢matched｣, then one `key => value` line per
            // capture — a LIST capture (quantified subrule) contributes one line
            // per element under the same key — all ordered by match position,
            // children indented by depth. Multiline matched text stays raw.
            std::function<std::string(const Value&, int)> mg = [&mg](const Value& m, int d) -> std::string {
                std::string r = "\xEF\xBD\xA2" + m.s + "\xEF\xBD\xA3";
                std::vector<std::pair<std::string, const Value*>> caps;
                auto add = [&caps](const std::string& key, const Value& v) {
                    if (v.t == VT::Array && v.arr()) { for (auto& e : *v.arr()) caps.push_back({key, &e}); }
                    else caps.push_back({key, &v});
                };
                if (m.arr()) for (size_t k = 0; k < m.arr()->size(); k++) add(std::to_string(k), (*m.arr())[k]);
                if (m.hash()) for (auto& kv : *m.hash()) add(kv.first, kv.second);
                std::stable_sort(caps.begin(), caps.end(),
                                 [](auto& a, auto& b) { return a.second->rFrom() < b.second->rFrom(); });
                std::string pad(d + 1, ' ');
                for (auto& c : caps)
                    r += "\n" + pad + c.first + " => " +
                         (c.second->t == VT::Match ? mg(*c.second, d + 1) : c.second->gist());
                return r;
            };
            return mg(*this, 0);
        }
        case VT::Whatever: return b ? "**" : "*";
        case VT::Code:
            if (code() && code()->ci().isWhateverCode) return code()->ci().curryText ? *code()->ci().curryText : std::string("WhateverCode.new"); // say (* > 2)
            return toStr();
        default: return toStr();
    }
}

std::string Value::typeName() const {
    if (!enumType().empty())  // enum value / enum type object -> its enum type
        return enumType().str()[0] == '\x01' ? std::string() : std::string(enumType().str()); // (an anonymous one has none)
    if (isAllomorph()) return hashKind;     // IntStr / RatStr / NumStr / ComplexStr
    // an Instant/Duration rides on an exact Int or Rat (or a Num, from `now`)
    if ((t == VT::Int || t == VT::Rat || t == VT::Num) &&
        (hashKind == "Instant" || hashKind == "Duration")) return hashKind;
    switch (t) {
        case VT::Nil:  return "Nil";
        case VT::Any:  return "Any";
        case VT::Bool: return "Bool";
        case VT::Int:  return "Int";
        case VT::Num:  return hashKind == "Duration" ? "Duration"
                            : hashKind == "Instant" ? "Instant" : "Num";
        case VT::Complex: return "Complex";
        // A CArray is stored as raw bytes in a Str, and reported itself as "Str" —
        // so `.^name` lied and `$c ~~ CArray` was False. The element type lives in
        // enumName(), which is what makes the parameterized spelling possible.
        case VT::Str:  return hashKind == "IO" ? (enumName().empty() ? "IO::Path" : "IO::Path::" + enumName()) : hashKind == "Version" ? "Version" : hashKind == "Blob" ? (enumName().empty() ? std::string("Blob") : enumName().str()) : hashKind == "Buf" ? (ofType().empty() ? std::string("Buf") : "Buf[" + ofType() + "]") : hashKind == "IO::Special" ? "IO::Special" : hashKind == "CArray" ? (enumName().empty() ? "CArray" : "CArray[" + enumName() + "]") : hashKind == "ObjAt" ? "ObjAt" : hashKind == "ValueObjAt" ? "ValueObjAt" : "Str";
        case VT::Array:
            if (s == "Uni" || s == "NFC" || s == "NFD" || s == "NFKC" || s == "NFKD") return std::string(s);
            if (enumName() == "any" || enumName() == "all" || enumName() == "one" || enumName() == "none") return "Junction";
            if (hashKind == "Capture") return "Capture"; // \(…) literal
            // a native array names its element: `array[uint8]` — the type
            // CBOR::Simple and NativeHelpers::Blob read back through `.^name`
            if (!isList && !ofType().empty()) {
                static const std::set<std::string> kNative = {
                    "int", "int8", "int16", "int32", "int64", "uint", "uint8", "uint16", "uint32", "uint64",
                    "num", "num32", "num64", "str"};
                if (kNative.count(ofType())) return "array[" + ofType() + "]";
            }
            return !isList ? "Array" : s == "Seq" ? "Seq" : s == "Slip" ? "Slip" : s == "Backtrace" ? "Backtrace" : s == "WalkList" ? "WalkList" :
                   s == "HyperSeq" ? "HyperSeq" : s == "RaceSeq" ? "RaceSeq" : "List";
        case VT::Hash:  if (hashKind == "Pod" && hash() && hash()->count("podclass")) return hash()->at("podclass").s.copyText();
                        // a connected async socket is an IO::Socket::Async (Rakudo's
                        // type); the internal "AsyncSocket" kind only drives dispatch.
                        if (hashKind == "AsyncSocket") return "IO::Socket::Async";
                        // a LIVE CArray (a CStruct field, a native return) names its
                        // element type as the owned one does: CArray[num64]
                        if (hashKind == "CArray" && hash() && hash()->count("of") && !hash()->at("of").toStr().empty())
                            return "CArray[" + hash()->at("of").toStr() + "]";
                        // …and the synchronous one is an IO::Socket::INET, which
                        // it never said. A socket bound as `IO::Socket::INET $s`
                        // was rejected with "expected IO::Socket::INET but got
                        // Socket": the value could not name the type it is, so
                        // the one signature a server naturally writes — pass me
                        // a listener — could not be written at all.
                        if (hashKind == "Socket") return "IO::Socket::INET";
                        // an open file is an IO::Handle — the internal tag has
                        // said "FileHandle" since the first open(), which is a
                        // type Raku does not have, so `$fh.^name`, a `where`
                        // clause and every error message naming the type were
                        // all wrong. A handle over a child's pipe is an
                        // IO::Pipe, which is where `.close` answers the Proc.
                        if (hashKind == "FileHandle")
                            return (hash() && hash()->count("proc-owner")) ? "IO::Pipe" : "IO::Handle";
                        if (hashKind == "ProcIn") return "IO::Pipe";
                        // a preserving Supplier is a Supplier::Preserving, its own
                        // (sub)type: Text::CSV's `csv(out => Supply)` makes one and
                        // hands back its Supply from a `when Supplier::Preserving`
                        if (hashKind == "Supplier" && hash() && hash()->count("preserving")) return "Supplier::Preserving";
                        // a backtrace frame is Rakudo's `Backtrace::Frame`; the
                        // internal tag has no colons and could not be named in a
                        // signature — Lumberjack declares `has Backtrace::Frame
                        // @.backtrace` and every message failed its element check
                        if (hashKind == "BacktraceFrame") return "Backtrace::Frame";
                        // the module-dependency descriptor is Rakudo's
                        // `CompUnit::DependencySpecification`; the short internal
                        // tag made `.^name` answer `DependencySpec` and the
                        // `~~ CompUnit::DependencySpecification` every identity
                        // module asserts come back False (Identity::Utils, PURL,
                        // SBOM::Raku, MCP, Pod::TreeWalker all test it)
                        if (hashKind == "DependencySpec") return "CompUnit::DependencySpecification";
                        // Distribution::Path / ::Hash / a repository's own: the
                        // kind stays Distribution (what `~~ Distribution` checks)
                        if (hashKind == "Distribution" && hash()) {
                            auto it = hash()->find("\x01type");
                            if (it != hash()->end()) return it->second.toStr();
                        }
                        return hashKind.empty() ? std::string("Hash") : hashKind.str(); // the TYPE name (gist is via toStr)
        case VT::Code:  return code() && code()->ci().isWhateverCode ? "WhateverCode"
                             : code() && code()->ci().isRegexRoutine ? "Regex"
                             : code() && code()->ci().isSubmethod ? "Submethod"
                             : code() && code()->ci().isMethod ? "Method" : code() && code()->ci().isBlock ? "Block" : "Sub";
        case VT::Rat:   return fatRat() ? "FatRat" : "Rat";
        case VT::Range: return "Range";
        case VT::Pair:  return "Pair";
        case VT::Type:  return ofType().empty() ? std::string(s) : s + "[" + ofType() + "]";
        case VT::Whatever: return b ? "HyperWhatever" : "Whatever"; // `**` marks hyper via .b
        case VT::Object: return obj() && obj()->cls ? obj()->cls->name : "Object";
        case VT::Regex: return "Regex";
        case VT::Match: return md() && !md()->grammar.empty() ? md()->grammar : std::string("Match");
    }
    return "Any";
}


long long Value::blobWordAt(long long idx) const {
    int w = blobElemSize();
    unsigned long long v = 0;
    size_t base = (size_t)idx * w;
    for (int k = 0; k < w; k++) v |= (unsigned long long)(unsigned char)s[base + k] << (8 * k);
    return (long long)v;
}

Value Value::blobElemAt(long long idx) const {
    long long w = blobWordAt(idx);
    // A SIGNED element type reads back signed: `Buf[int8].new(255)[0]` is -1.
    // blobWordAt assembles the bytes low-first and zero-extends, which is right
    // for every unsigned width and wrong for every signed one narrower than the
    // word — so sign-extend here, where the element type is known.
    {
        bool sgn = false;
        int bits = natWidthOfType(ofType(), sgn);
        if (sgn && bits > 0 && bits < 64) {
            const long long top = 1LL << (bits - 1);
            if (w & top) w -= (top << 1);
        }
    }
    // only an 8-byte UNSIGNED element can overflow a long long; every narrower
    // width fits, and a signed one is meant to come back negative
    if (blobElemSize() == 8 && w < 0 && ofType().rfind("uint", 0) == 0) {
        unsigned long long u = (unsigned long long)w;
        std::string dec; // u is at most 20 digits; build it without a BigInt divide
        while (u) { dec += (char)('0' + (int)(u % 10)); u /= 10; }
        std::reverse(dec.begin(), dec.end());
        return Value::bigint(BigInt::fromString(dec));
    }
    return Value::integer(w);
}

ValueList Value::blobList() const {
    ValueList out;
    long long n = blobElems();
    out.reserve((size_t)n);
    for (long long i = 0; i < n; i++) out.push_back(blobElemAt(i));
    return out;
}

StrRangeElemsFn g_strRangeElems = nullptr;

// A Range flatten() below walks as the machine Ints lo, lo+1, …, hi and
// nothing else: finite, Int at both ends, neither end a big Int
bool plainIntRange(const Value& r, long long& lo, long long& hi) {
    if (r.t != VT::Range || r.rNum() || !r.ofType().empty() || r.ext() || degenRange(r) != DegenRange::No ||
        r.rTo() >= 9000000000000000000LL || r.rFrom() <= -9000000000000000000LL)
        return false;
    if (const RangeEnds* re = rangeEnds(r))
        if ((re->from.t == VT::Int && re->from.big()) || (re->to.t == VT::Int && re->to.big())) return false;
    lo = r.rFrom() + (r.rExFrom() ? 1 : 0);
    hi = r.rTo() - (r.rExTo() ? 1 : 0);
    return true;
}
ValueList Value::flatten() const {
    ValueList out;
    forceLazy(*this);   // an unpulled gather flattens into its ELEMENTS
    if (t == VT::Array && arr()) {
        for (auto& v : *arr()) {
            if (v.t == VT::Array || v.t == VT::Range) {
                ValueList sub = v.flatten();
                out.insert(out.end(), sub.begin(), sub.end());
            } else {
                out.push_back(v);
            }
        }
    } else if (t == VT::Range && degenRange(*this) != DegenRange::No) {
        // -Inf / NaN / Inf as the START: see degenRange in Value.h. The repeat
        // gets the same bounded prefix an endless range gets, which is well
        // past the 1050 elements Roast counts before it looks.
        if (degenRange(*this) == DegenRange::Repeat)
            out.assign(10000, rangeEnds(*this)->from);
    } else if (t == VT::Range && rNum()) {
        // fractional range: step by 1 from `n`, stopping at `im` (exclusive bounds
        // drop an endpoint that lands exactly on it)
        double lo = n + (rExFrom() ? 1.0 : 0.0), hi = im();
        // `1.5..*` has no top: hand back the same bounded prefix the integer
        // arm below gives an endless range, or this loop never returns.
        if (!std::isfinite(hi)) hi = lo + 9999.0;
        // a Rat endpoint yields Rats — stepping by 1 is numerator += denominator,
        // so `1.5 .. 3.5` is (1.5 2.5 3.5) as Rats and not Nums
        const RangeEnds* re = rangeEnds(*this);
        if (re && re->from.t == VT::Rat && re->from.ratN() && re->from.ratD() &&
            !re->from.ratD()->isZero()) {
            BigInt num = *re->from.ratN(), den = *re->from.ratD();
            if (rExFrom()) num = num + den;
            for (double x = lo; rExTo() ? x < hi - 1e-9 : x <= hi + 1e-9; x += 1.0) {
                out.push_back(Value::rat(num, den));
                num = num + den;
            }
        }
        // …and an INT start keeps Ints, however the range ENDS: the element type
        // follows the start, so `1..4.9` is (1, 2, 3, 4) and `1..3e0` is Ints
        // too. Only the end was fractional there, and yielding Nums made the
        // type depend on the wrong endpoint (RG-09).
        else if (re && re->from.t == VT::Int)
            for (double x = lo; rExTo() ? x < hi - 1e-9 : x <= hi + 1e-9; x += 1.0)
                out.push_back(Value::integer((long long)std::llround(x)));
        else for (double x = lo; rExTo() ? x < hi - 1e-9 : x <= hi + 1e-9; x += 1.0)
            out.push_back(Value::number(x));
    } else if (t == VT::Range && ofType() == "Str" && isStrEndsRange(*this) && g_strRangeElems) {
        out = g_strRangeElems(*this);
    } else if (t == VT::Range && ofType() == "Str") {
        long long lo = rFrom() + (rExFrom() ? 1 : 0);
        long long hi = rTo() - (rExTo() ? 1 : 0);
        for (long long k = lo; k <= hi; k++) out.push_back(Value::str(cpToU8((uint32_t)k)));
    } else if (t == VT::Range) {
        // BIGINT endpoints do not fit the integer fields — `(2..4) + 2**65` keeps
        // them in the carried ends, and walking the fields instead gave an empty
        // (or saturated) range. Step exactly, by one, from the carried start.
        if (const RangeEnds* re = rangeEnds(*this)) {
            if ((re->from.t == VT::Int && re->from.big()) || (re->to.t == VT::Int && re->to.big())) {
                Value cur = re->from;
                if (rExFrom()) cur = g_applyArith ? g_applyArith("+", cur, Value::integer(1)) : cur;
                for (size_t k = 0; k < kRangeWalkCap; k++) {
                    if (!g_applyArith) break;
                    Value cmp = g_applyArith(rExTo() ? "<" : "<=", cur, re->to);
                    if (!cmp.truthy()) break;
                    out.push_back(cur);
                    cur = g_applyArith("+", cur, Value::integer(1));
                }
                return out;
            }
            // Two Int ends that fit the fields, one of them at the edge of
            // int64 (setRangeEnds carries those): the fields ARE the range,
            // so it is walked by them and not cut to the endless prefix below.
            // The step is guarded, `hi` being as large as an int64 gets.
            if (re->from.t == VT::Int && re->to.t == VT::Int) {
                if ((rExFrom() && rFrom() == LLONG_MAX) || (rExTo() && rTo() == LLONG_MIN)) return out;
                const long long lo = rFrom() + (rExFrom() ? 1 : 0), hi = rTo() - (rExTo() ? 1 : 0);
                for (long long k = lo; k <= hi && out.size() < kRangeWalkCap; k++) {
                    out.push_back(Value::integer(k));
                    if (k == hi) break;
                }
                return out;
            }
        }
        long long lo = rFrom() + (rExFrom() ? 1 : 0);
        long long hi = rTo() - (rExTo() ? 1 : 0);
        // an infinite range (1..* / 1..Inf) yields a bounded prefix instead of
        // hanging — eager consumers that reach it index/scan a finite prefix
        if (rTo() >= 9000000000000000000LL || rFrom() <= -9000000000000000000LL) {
            if (hi > lo + 9999 || hi < lo) hi = lo + 9999;
        }
        for (long long k = lo; k <= hi; k++) out.push_back(Value::integer(k));
    } else {
        out.push_back(*this);
    }
    return out;
}

// The magic increment/decrement window (S03, Str.succ): the LAST alphanumeric
// run that is not immediately preceded by a '.', so trailing extension-like
// segments are skipped — "abc.txt"++ is "abd.txt", "foo.tar.gz"++ is
// "fop.tar.gz", "v1.2.3"++ is "v2.2.3". Returns false when nothing in the
// string is incrementable (".txt", "🐧.txt", "") — the string stays unchanged.
static bool succWindow(std::string_view s, int& lo, int& hi) {
    auto alnum = [](unsigned char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    };
    int i = (int)s.size() - 1;
    while (i >= 0) {
        while (i >= 0 && !alnum((unsigned char)s[i])) i--;   // skip a non-alnum tail
        if (i < 0) return false;
        int end = i;
        while (i >= 0 && alnum((unsigned char)s[i])) i--;    // the candidate run
        if (i < 0 || s[i] != '.') { lo = i + 1; hi = end + 1; return true; }
        i--; // run is a ".ext" segment — skip it and its dot, keep scanning left
    }
    return false;
}

// ---- non-ASCII magic increment (verified against Rakudo v2026.06) ----------
// Each incrementable range: [lo..hi] with an optional excluded codepoint
// (Greek uppercase has the U+03A2 hole; lowercase treats final sigma ς as not
// part of the alphabet), the wrap target on carry, and the codepoint prepended
// when the carry escapes the window (letters prepend their first letter,
// digit families their ONE, circled numbers ①).
struct SuccRange { uint32_t lo, hi, skip, wrap, prepend; };
static const SuccRange kSuccRanges[] = {
    {'0', '9', 0, '0', '1'},
    {'a', 'z', 0, 'a', 'a'},
    {'A', 'Z', 0, 'A', 'A'},
    {0x03B1, 0x03C9, 0x03C2, 0x03B1, 0x03B1}, // Greek α..ω, ς is not a member
    {0x0391, 0x03A9, 0x03A2, 0x0391, 0x0391}, // Greek Α..Ω, U+03A2 is unassigned
    {0x0430, 0x044F, 0, 0x0430, 0x0430},      // Cyrillic а..я
    {0x0410, 0x042F, 0, 0x0410, 0x0410},      // Cyrillic А..Я
    {0x05D0, 0x05EA, 0, 0x05D0, 0x05D0},      // Hebrew א..ת
    {0x0660, 0x0669, 0, 0x0660, 0x0661},      // Arabic-Indic digits
    {0x0966, 0x096F, 0, 0x0966, 0x0967},      // Devanagari digits
    {0x09E6, 0x09EF, 0, 0x09E6, 0x09E7},      // Bengali digits
    {0x0A66, 0x0A6F, 0, 0x0A66, 0x0A67},      // Gurmukhi digits
    {0x0AE6, 0x0AEF, 0, 0x0AE6, 0x0AE7},      // Gujarati digits
    {0x0B66, 0x0B6F, 0, 0x0B66, 0x0B67},      // Oriya digits
    {0x0BE6, 0x0BEF, 0, 0x0BE6, 0x0BE7},      // Tamil digits
    {0x0C66, 0x0C6F, 0, 0x0C66, 0x0C67},      // Telugu digits
    {0x0CE6, 0x0CEF, 0, 0x0CE6, 0x0CE7},      // Kannada digits
    {0x0D66, 0x0D6F, 0, 0x0D66, 0x0D67},      // Malayalam digits
    {0x0E50, 0x0E59, 0, 0x0E50, 0x0E51},      // Thai digits
    {0x0ED0, 0x0ED9, 0, 0x0ED0, 0x0ED1},      // Lao digits
    {0x0F20, 0x0F29, 0, 0x0F20, 0x0F21},      // Tibetan digits
    {0x1040, 0x1049, 0, 0x1040, 0x1041},      // Myanmar digits
    {0x17E0, 0x17E9, 0, 0x17E0, 0x17E1},      // Khmer digits
    {0xFF10, 0xFF19, 0, 0xFF10, 0xFF11},      // fullwidth digits
    {0x2460, 0x2473, 0, 0x2460, 0x2460},      // circled ①..⑳ (no zero: wraps to ①)
    {0x2080, 0x2089, 0, 0x2080, 0x2081},      // subscript digits ₀..₉
};
// …and one family that is NOT a contiguous run: the SUPERSCRIPT digits borrow
// ¹²³ from Latin-1 and take the rest from U+2070, so they are listed in VALUE
// order instead. (`"⁹".succ` is "¹⁰", exactly as the contiguous families work.)
static const uint32_t kSuperDigits[] = {
    0x2070, 0x00B9, 0x00B2, 0x00B3, 0x2074, 0x2075, 0x2076, 0x2077, 0x2078, 0x2079
};
struct SuccSet { const uint32_t* cps; int n; };
static const SuccSet kSuccSets[] = { {kSuperDigits, 10} };
// index of `cp` within its set, or -1; `set` is filled on a hit
static int succSetIndex(uint32_t cp, const SuccSet*& set) {
    for (auto& g : kSuccSets)
        for (int k = 0; k < g.n; k++)
            if (g.cps[k] == cp) { set = &g; return k; }
    return -1;
}
static const SuccRange* succRangeOf(uint32_t cp) {
    for (auto& r : kSuccRanges)
        if (cp >= r.lo && cp <= r.hi && cp != r.skip) return &r;
    return nullptr;
}
// a codepoint any magic increment knows how to step, range or set
static bool succStepable(uint32_t cp) {
    const SuccSet* g = nullptr;
    return succRangeOf(cp) || succSetIndex(cp, g) >= 0;
}
static std::vector<uint32_t> sxDecode(std::string_view s) {
    std::vector<uint32_t> out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        uint32_t cp; int n;
        if (c < 0x80)      { cp = c; n = 1; }
        else if (c < 0xE0) { cp = c & 0x1F; n = 2; }
        else if (c < 0xF0) { cp = c & 0x0F; n = 3; }
        else               { cp = c & 0x07; n = 4; }
        for (int k = 1; k < n && i + k < s.size(); k++) cp = (cp << 6) | (s[i + k] & 0x3F);
        out.push_back(cp); i += n;
    }
    return out;
}
static std::string sxEncode(const std::vector<uint32_t>& cps) {
    std::string o;
    for (uint32_t cp : cps) {
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800)   { o += (char)(0xC0 | (cp >> 6));  o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    }
    return o;
}
static bool sxAlnum(uint32_t cp) {
    if (cp < 128) return (cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
    std::string gc = uniGeneralCategory(cp);
    return !gc.empty() && (gc[0] == 'L' || gc[0] == 'N');
}
// The codepoint window: final non-extension ALPHANUMERIC run, then its maximal
// suffix of range-member codepoints. An alnum that is in no range blocks:
// "ας"++ is unchanged (ς can't increment, and being a letter it can't be
// skipped like punctuation), while "ςα"++ is "ςβ".
static bool succWindowCp(const std::vector<uint32_t>& c, int& lo, int& hi) {
    int i = (int)c.size() - 1;
    while (i >= 0) {
        while (i >= 0 && !sxAlnum(c[i])) i--;
        if (i < 0) return false;
        int end = i;
        while (i >= 0 && sxAlnum(c[i])) i--;
        if (i >= 0 && c[i] == '.') { i--; continue; } // an extension segment
        if (!succStepable(c[end])) return false;      // blocked (e.g. trailing ς)
        int wlo = end;
        while (wlo - 1 > i && succStepable(c[wlo - 1])) wlo--;
        lo = wlo; hi = end + 1; return true;
    }
    return false;
}
static bool sxAscii(std::string_view s) {
    for (unsigned char c : s) if (c >= 0x80) return false;
    return true;
}

std::string ncPointerText(const std::string& kind, const std::string& of, long long addr) {
    std::string out = kind + (of.empty() ? "" : "[" + of + "]") + "<";
    if (!addr) return out + "NULL>";
    char buf[32];
    std::snprintf(buf, sizeof buf, "0x%llx", (unsigned long long)addr);
    return out + buf + ">";
}

std::string strSucc(std::string_view s) {
    if (sxAscii(s)) { // fast byte path for the overwhelmingly common case
        int lo, hi;
        if (!succWindow(s, lo, hi)) return std::string(s); // nothing incrementable: unchanged (Rakudo)
        std::string r(s);
        int pos = hi - 1;
        for (; pos >= lo; --pos) {
            char c = r[pos];
            if (c >= '0' && c <= '9') { if (c != '9') { r[pos] = c + 1; return r; } r[pos] = '0'; }
            else if (c >= 'a' && c <= 'z') { if (c != 'z') { r[pos] = c + 1; return r; } r[pos] = 'a'; }
            else { if (c != 'Z') { r[pos] = c + 1; return r; } r[pos] = 'A'; }
        }
        // carried past the window start: grow the window with its first char's class
        char k = r[lo];
        char ins = (k == '0') ? '1' : (k == 'a') ? 'a' : (k == 'A') ? 'A' : '1';
        r.insert(lo, 1, ins);
        return r;
    }
    std::vector<uint32_t> c = sxDecode(s);
    int lo, hi;
    if (!succWindowCp(c, lo, hi)) return std::string(s);
    for (int pos = hi - 1; pos >= lo; --pos) {
        const SuccSet* g = nullptr;
        int gi = succSetIndex(c[pos], g);
        if (gi >= 0) {
            if (gi + 1 < g->n) { c[pos] = g->cps[gi + 1]; return sxEncode(c); }
            c[pos] = g->cps[0]; // carry
            continue;
        }
        const SuccRange* r = succRangeOf(c[pos]);
        uint32_t nxt = c[pos] + 1;
        if (nxt == r->skip) nxt++;
        if (nxt <= r->hi) { c[pos] = nxt; return sxEncode(c); }
        c[pos] = r->wrap; // carry
    }
    {
        const SuccSet* g = nullptr;
        int gi = succSetIndex(c[lo], g);
        c.insert(c.begin() + lo, gi >= 0 ? g->cps[1] : succRangeOf(c[lo])->prepend);
    }
    return sxEncode(c);
}

std::string strPred(std::string_view s, bool& ok) {
    ok = true;
    if (sxAscii(s)) {
        int lo, hi;
        if (!succWindow(s, lo, hi)) return std::string(s); // nothing decrementable: unchanged
        std::string r(s);
        int pos = hi - 1;
        for (; pos >= lo; --pos) {
            char c = r[pos];
            if (c >= '0' && c <= '9') { if (c != '0') { r[pos] = c - 1; return r; } r[pos] = '9'; }
            else if (c >= 'a' && c <= 'z') { if (c != 'a') { r[pos] = c - 1; return r; } r[pos] = 'z'; }
            else { if (c != 'A') { r[pos] = c - 1; return r; } r[pos] = 'Z'; }
        }
        ok = false; // borrowed past the window start: "Decrement out of range"
        return std::string(s);
    }
    std::vector<uint32_t> c = sxDecode(s);
    int lo, hi;
    if (!succWindowCp(c, lo, hi)) return std::string(s);
    for (int pos = hi - 1; pos >= lo; --pos) {
        const SuccSet* g = nullptr;
        int gi = succSetIndex(c[pos], g);
        if (gi >= 0) {
            if (gi > 0) { c[pos] = g->cps[gi - 1]; return sxEncode(c); }
            c[pos] = g->cps[g->n - 1]; // borrow
            continue;
        }
        const SuccRange* r = succRangeOf(c[pos]);
        if (c[pos] > r->lo) {
            uint32_t prv = c[pos] - 1;
            if (prv == r->skip) prv--;
            c[pos] = prv;
            return sxEncode(c);
        }
        c[pos] = r->hi == r->skip ? r->hi - 1 : r->hi; // borrow (skip can't sit at hi in our table)
    }
    ok = false; // borrowed past the window start
    return std::string(s);
}

bool valueEq(const Value& a, const Value& b) {
    if (a.isNumeric() && b.isNumeric()) {
        // exact Int/Int first: as doubles, 2**53 == 2**53+1 (same lesson valueCmp
        // already carries for its big-Int cross-multiply arm)
        if (a.t == VT::Int && b.t == VT::Int) {
            // by reference: `==` between two bignums copied BOTH magnitudes to
            // compare them, which is O(limbs) on an operation that reads at most
            // one limb before it can answer
            if (a.big() || b.big()) {
                BigInt ta, tb;
                return BigInt::cmp(a.toBigRef(ta), b.toBigRef(tb)) == 0;
            }
            return a.i == b.i;
        }
        return a.toNum() == b.toNum();
    }
    return a.toStr() == b.toStr();
}

// Structural object equality for eqv/is-deeply: Rakudo's default eqv holds for
// two DISTINCT objects of the same class whose attributes are pairwise eqv
// (`A.new(:1a) eqv A.new(:1a)` is True; the clone tests in roast rely on it).
// `eq` is the caller's own recursive comparator so attribute values keep the
// caller's semantics. Depth-capped: object graphs carry parent links (XML), and
// a cycle must fall back to identity, not hang.
static thread_local int g_objEqDepth = 0;
bool objectStructEqv(const Value& a, const Value& b,
                     bool (*eq)(const Value&, const Value&)) {
    if (a.obj() == b.obj()) return true;
    if (!a.obj() || !b.obj()) return false;
    if (a.obj()->cls != b.obj()->cls) return false; // a.WHAT =:= b.WHAT
    if (g_objEqDepth > 256) return false;
    ++g_objEqDepth;
    bool ok = true;
    if (a.obj()->hasBoxed != b.obj()->hasBoxed) ok = false;
    else if (a.obj()->hasBoxed && !eq(a.obj()->boxed(), b.obj()->boxed())) ok = false;
    else if (a.obj()->attrs.size() != b.obj()->attrs.size()) ok = false;
    else for (auto&& kv : a.obj()->attrs) {
        auto it = b.obj()->attrs.find(kv.first);
        if (it == b.obj()->attrs.end() || !eq(kv.second, it->second)) { ok = false; break; }
    }
    --g_objEqDepth;
    return ok;
}

#if RAKUPP_HAS_INT128
// The small-Rat lane, applyArith's and the exact tower's: `+ - * /` (c) over
// Rats, Ints and Bools whose parts are all under 2**62, exactly in __int128
// (ratOp128) — orders of magnitude cheaper than the BigInt arms, and what
// they would answer, a denominator past uint64 spilling to the same Num as
// theirs does. False for a FatRat, a zero denominator or divisor, and a
// reduced numerator wider than 64 bits.
// Past the uint64 denominator cap: n/d as the nearest double, ties to even —
// rounded ONCE, as toNum rounds the BigInt arms' answer (ratioToDouble).
// `(double)n / (double)d` rounded three times and put one spill in four an
// ulp off (ledger O33). Binary long division to 55 bits, then the remainder
// decides: |n| < 2^126 and 2^64 < d < 2^124 here, so every shift stays inside
// 128 bits and the result is a normal double. Checked against Python's
// float(Fraction(n, d)) on a million pairs, ~33,000 of them exact ties. Out of
// line, so the lane's frame is what an in-range answer pays for.
[[gnu::noinline]] static double smallRatSpill(__int128 n, __int128 d) {
    auto bits = [](unsigned __int128 x) {
        const unsigned long long hi = (unsigned long long)(x >> 64), lo = (unsigned long long)x;
        return hi ? 128 - rakupp::clzll(hi) : lo ? 64 - rakupp::clzll(lo) : 0;
    };
    unsigned __int128 a = (unsigned __int128)(n < 0 ? -n : n), b = (unsigned __int128)d;
    int e = bits(a) - bits(b);
    if (e >= 0) b <<= e; else a <<= -e;   // one bit length: a/b in (1/2, 2)
    if (a < b) { a <<= 1; e--; }          // a/b in [1, 2)
    unsigned long long q = 0;             // a/b * 2^54, 55 bits
    for (int i = 0; i < 55; i++) {
        q <<= 1;
        if (a >= b) { a -= b; q |= 1; }
        a <<= 1;
    }
    unsigned long long m = q >> 2;        // 53 bits, then two below them and a sticky remainder
    const unsigned r = (unsigned)(q & 3);
    if (r > 2 || (r == 2 && (a != 0 || (m & 1)))) m++;
    const double v = std::ldexp((double)m, e - 52);
    return n < 0 ? -v : v;
}
[[gnu::noinline]] bool smallRatLane(char c, const Value& l, const Value& r, Value& out) {
    auto parts = [](const Value& v, long long& n, long long& d) -> bool {
        const long long LIM = 1LL << 62;
        if (v.t == VT::Rat) {
            if (v.fatRat() || !v.ratN() || !v.ratD() || !v.ratN()->fitsLL() || !v.ratD()->fitsLL()) return false;
            n = v.ratN()->toLL(); d = v.ratD()->toLL();
        } else if (v.t == VT::Int) {
            if (v.big()) { if (!v.big()->fitsLL()) return false; n = v.big()->toLL(); }
            else n = v.i;
            d = 1;
        } else if (v.t == VT::Bool) { n = v.b ? 1 : 0; d = 1; }
        else return false;
        return n > -LIM && n < LIM && d != 0 && d < LIM;
    };
    long long n1, d1, n2, d2;
    __int128 n, d;
    if (!parts(l, n1, d1) || !parts(r, n2, d2) || !rakupp::ratOp128(c, n1, d1, n2, d2, n, d)) return false;
    if (d > (__int128)0xFFFFFFFFFFFFFFFFULL) {
        // (`$*RAT-OVERFLOW` may say otherwise: the exact parts are the BigInt arm's to build)
        if (RAKUPP_UNLIKELY(ratnum::overflowAsked())) return false;
        out = Value::number(smallRatSpill(n, d));
        return true;
    }
    if (n < (__int128)LLONG_MIN || n > (__int128)LLONG_MAX || d > (__int128)LLONG_MAX) return false;
    out.t = VT::Rat;   // already reduced with d > 0: no second gcd
    out.setRatParts(BigInt((long long)n), BigInt((long long)d));
    return true;
}
#endif

Value applyArith(const std::string& op, const Value& l, const Value& r);
void failureDetonate(const Value& v);   // InterpreterOperators.cpp
static int valueCmpImpl(const Value& a, const Value& b);
// Comparing a Failure uses it, so an unhandled one throws what it carries: this
// is what makes `.min`, `.max`, `.minmax`, `.sort` and the reductions fail on a
// list that holds one. An infinity is past anything it is compared with and
// looks at nothing. A HANDLED Failure sorts before every defined value.
static bool failureCmp(const Value& a, const Value& b, int& out) {
    const auto failed = [](const Value& v) { return v.t == VT::Hash && v.hashKind == "Failure"; };
    const auto endless = [](const Value& v) { return v.t == VT::Num && std::isinf(v.n); };
    const auto undefined = [](const Value& v) { return v.t == VT::Any || v.t == VT::Nil || v.t == VT::Type; };
    const bool fa = failed(a), fb = failed(b);
    if (!(fa || fb) || endless(a) || endless(b)) return false;
    failureDetonate(a); failureDetonate(b);
    if (undefined(a) || undefined(b)) return false;
    out = fa && fb ? 0 : fa ? -1 : 1;
    return true;
}
int valueCmp(const Value& a, const Value& b) {
    // (an item of `($n, $s)` is the variable's container: what it holds is compared)
    if (a.isCell() || b.isCell()) return a.deref() && b.deref() ? valueCmp(*a.deref(), *b.deref()) : 0;
    if (a.t == VT::Hash || b.t == VT::Hash) {
        Value ha, hb;
        const bool pa = proxyHeld(a, ha), pb = proxyHeld(b, hb);
        if (pa || pb) return valueCmp(pa ? ha : a, pb ? hb : b);
        if (int f; failureCmp(a, b, f)) return f;
    }
    int c = valueCmpImpl(a, b);
    // two ALLOMORPHS of equal value order by their STRINGS: IntStr 123 "00123"
    // sorts before IntStr 123 "123" (Rakudo's Allomorph cmp)
    if (c == 0 && a.isAllomorph() && b.isAllomorph()) {
        const std::string_view sa = a.s.str(), sb = b.s.str();
        return sa < sb ? -1 : sa > sb ? 1 : 0;
    }
    return c;
}
static int valueCmpImpl(const Value& a, const Value& b) {
    // Versions order by their PARTS (`v1.2.1_01` before `v1.2.1`), which the
    // Version-aware `cmp` knows and a string compare does not
    if (a.t == VT::Str && b.t == VT::Str && a.hashKind == "Version" && b.hashKind == "Version")
        return (int)applyArith(std::string("cmp"), a, b).toInt();
    // A RANGE orders by its endpoints, in the order Rakudo reads them: min, then
    // whether the min is excluded, then max, then whether the max is — and that
    // last one BACKWARDS, since excluding the top makes the range smaller.
    // A non-Range operand stands for the one-element range `x..x`, which is what
    // makes `5 cmp (5..10)` Less and `6 cmp (5..10)` More.
    if (a.t == VT::Range || b.t == VT::Range) {
        // …against a LIST, though, a Range is its ELEMENTS: `(5..10) cmp
        // (5,6,7,8,9,10)` is Same.
        if ((a.t == VT::Array && a.arr() && a.enumName().empty()) ||
            (b.t == VT::Array && b.arr() && b.enumName().empty())) {
            ValueList ea = a.flatten(), eb = b.flatten();
            size_t n = std::min(ea.size(), eb.size());
            for (size_t k = 0; k < n; k++) {
                int c = valueCmp(ea[k], eb[k]);
                if (c) return c;
            }
            return ea.size() < eb.size() ? -1 : ea.size() > eb.size() ? 1 : 0;
        }
        auto end = [](const Value& v, bool high) -> Value {
            if (v.t != VT::Range) return v;
            if (const RangeEnds* re = rangeEnds(v)) return high ? re->to : re->from;
            if (v.ofType() == "Str") return Value::str(cpToU8((uint32_t)(high ? v.rTo() : v.rFrom())));
            if (v.rNum()) return Value::number(high ? v.im() : v.n);
            long long x = high ? v.rTo() : v.rFrom();
            if (x >= 9000000000000000000LL) return Value::number(INFINITY);
            if (x <= -9000000000000000000LL) return Value::number(-INFINITY);
            return Value::integer(x);
        };
        auto excl = [](const Value& v, bool high) {
            return v.t == VT::Range && (high ? v.rExTo() : v.rExFrom());
        };
        int c = valueCmp(end(a, false), end(b, false));
        if (c) return c;
        if (excl(a, false) != excl(b, false)) return excl(a, false) ? 1 : -1;
        c = valueCmp(end(a, true), end(b, true));
        if (c) return c;
        if (excl(a, true) != excl(b, true)) return excl(a, true) ? -1 : 1;
        return 0;
    }
    // An infinite Num is the extreme of every ordering, whatever the other side
    // is: `:a<5> cmp Inf` is Less even though neither side is a number the other
    // can be compared with.
    auto infSign = [](const Value& v) {
        return v.t == VT::Num && std::isinf(v.n) ? (v.n > 0 ? 1 : -1) : 0;
    };
    if (!(a.isNumeric() && b.isNumeric())) {
        if (int s = infSign(a)) return s;
        if (int s = infSign(b)) return -s;
    }
    if (a.isNumeric() && b.isNumeric()) {
        // Fast, exact path for native ints (the common case — e.g. sorting 50k
        // integers): compare the int64 fields directly, no double, no allocation.
        bool aInt = (a.t == VT::Int && !a.big()) || a.t == VT::Bool;
        bool bInt = (b.t == VT::Int && !b.big()) || b.t == VT::Bool;
        if (aInt && bInt) {
            long long x = a.t == VT::Bool ? (a.b ? 1 : 0) : a.i;
            long long y = b.t == VT::Bool ? (b.b ? 1 : 0) : b.i;
            return x < y ? -1 : x > y ? 1 : 0;
        }
        // Exact types where a value can exceed 2^53 (big Int / Rat) compare via
        // the <=> operator's BigInt cross-multiply — the double path would lose
        // precision (e.g. (2**53, 2**53+1).max picked the wrong element).
        auto exact = [](const Value& v) { return v.t == VT::Int || v.t == VT::Rat || v.t == VT::Bool; };
        if (exact(a) && exact(b)) return applyArith("<=>", a, b).toInt();
        double x = a.toNum(), y = b.toNum(); // Num/Complex: inherently binary float
        // NaN compares GREATER than every real (Rakudo's `NaN cmp 0` is More),
        // so it sorts last and `NaN max 0` is NaN while `NaN min 0` is 0. Every
        // C++ comparison against NaN is false, which made it compare Same to
        // everything and win nothing.
        bool xn = std::isnan(x), yn = std::isnan(y);
        if (xn || yn) return xn && yn ? 0 : xn ? 1 : -1;
        return x < y ? -1 : x > y ? 1 : 0;
    }
    // Pairs compare by key first, then value (Rakudo's Pair cmp semantics).
    // Compare the TYPED key (pairKey — an Int/Num/… preserved from `1 => 2`),
    // not the stringified `s`: otherwise `12 => …` sorts before `8 => …`.
    if (a.t == VT::Pair && b.t == VT::Pair) {
        Value ak = a.pairKeyV();
        Value bk = b.pairKeyV();
        int k = valueCmp(ak, bk);
        if (k != 0) return k;
        Value av = a.pairVal() ? *a.pairVal() : Value::any();
        Value bv = b.pairVal() ? *b.pairVal() : Value::any();
        return valueCmp(av, bv);
    }
    // Lists compare elementwise, shorter-is-less on a tie — so a sort key of
    // `{ -.value, .key }` orders by the first element, then the second.
    if (a.t == VT::Array && b.t == VT::Array && a.arr() && b.arr() && a.enumName().empty() && b.enumName().empty()) {
        if (a.ext()) forceLazy(a);   // (a map or a gather nobody read yet: its elements)
        if (b.ext()) forceLazy(b);
        size_t n = std::min(a.arr()->size(), b.arr()->size());
        for (size_t k = 0; k < n; k++) {
            int c = valueCmp((*a.arr())[k], (*b.arr())[k]);
            if (c != 0) return c;
        }
        return a.arr()->size() < b.arr()->size() ? -1 : a.arr()->size() > b.arr()->size() ? 1 : 0;
    }
    // …and Hashes as their SORTED pairs, each by key and then by value — so
    // `{:a(10)} cmp {:a(9)}` is More, the values compared as values
    if (a.t == VT::Hash && b.t == VT::Hash && a.hash() && b.hash() &&
        (a.hashKind.empty() || a.hashKind == "Map") && (b.hashKind.empty() || b.hashKind == "Map")) {
        auto sorted = [](const Value& h) {
            std::vector<std::pair<std::string, const Value*>> v;
            for (auto& kv : *h.hash()) v.emplace_back(kv.first, &kv.second);
            std::sort(v.begin(), v.end(), [](auto& x, auto& y) { return x.first < y.first; });
            return v;
        };
        auto sa = sorted(a), sb = sorted(b);
        for (size_t k = 0; k < sa.size() && k < sb.size(); k++) {
            if (sa[k].first != sb[k].first) return sa[k].first < sb[k].first ? -1 : 1;
            if (int c = valueCmp(*sa[k].second, *sb[k].second)) return c;
        }
        return sa.size() < sb.size() ? -1 : sa.size() > sb.size() ? 1 : 0;
    }
    // an OBJECT orders by what it says it is, not by its address (g_objCmp)
    if ((a.t == VT::Object || b.t == VT::Object) && g_objCmp)
        if (int c; g_objCmp(a, b, c)) return c;
    std::string x = a.toStr(), y = b.toStr();
    return x < y ? -1 : x > y ? 1 : 0;
}

// An engine OBJECT kept in a hash Value — a DateTime, a Lock, a Promise, a Pod
// block: neither Iterable nor Associative in Rakudo, so it lists as itself and
// is one element. The kinds that ARE a collection (Map, Stash, Set, Bag, Mix,
// Capture, IO::Path::Parts, the iterators, Proxy and Scalar) are not here.
bool opaqueHashKind(const IStr& k) {
    if (k.empty()) return false;
    static const std::unordered_set<std::string> kOpaque = {
        "Pod", "DateTime", "Date", "Promise", "Vow", "Channel", "Lock", "Lock::ConditionVariable", "Semaphore",
        "Supplier", "Supply", "Tap", "Cancellation", "Scheduler", "Thread", "Proc", "Proc::Async", "ProcIn",
        "Socket", "AsyncSocket", "FileHandle", "IO", "IO::Special", "CatHandle", "Failure", "Distribution",
        "VM", "Kernel", "Distro", "Compiler", "Encoding", "Encoder", "Decoder", "Collation", "CompUnit",
        "CompUnit::Handle", "DependencySpec", "WrapHandle", "Format", "StrDistance", "Parameter", "Signature",
        "Attribute", "Label", "CallFrame", "BacktraceFrame", "ObjAt", "Variable", "Archetypes", "REPL",
        "HyperConfiguration", "Pointer", "Unicode"};
    return kOpaque.count(k.str()) != 0;
}

} // namespace rakupp
