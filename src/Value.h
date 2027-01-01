#pragma once
#include "Ast.h"
#include "BigInt.h"
#include <atomic>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <ostream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "IStr.h"
#include "SlabPool.h"
#include "Stamped.h"
#include "Ref.h"

namespace rakupp {
// A string's body is reached from a Value by a handle where handles are on
// (CowStr, below), so it is made in BodyPool's region, as a payload body is.
struct StrBody;
template <> struct RefPoolOf<StrBody> { using pool = BodyPool; };
}
#include "ValueVec.h"

namespace rakupp {

struct Value;

// A Raku Str inside a Value.
//
// Value is copied by value everywhere — every argument pass, every operand
// evaluation, every list element — so holding a bare std::string meant a long
// string was memcpy'd on each of those. The cost is O(length) per OPERATION,
// which makes any pure-Raku tokenizer O(n^2): JSON::Fast spent 13.9 s on a
// 421 KB document that Rakudo parses in 50 ms, and the profile was all copying,
// not parsing.
//
// So: short strings stay inline, up to 15 bytes in the CowStr's own 16, where
// a copy is the 16 bytes, and anything longer is promoted ONCE, at
// construction, into a shared immutable body. Copying then costs a refcount
// bump. Promotion is eager rather than lazy-on-first-copy precisely because
// rakupp runs work in parallel — a lazy promotion would have to mutate the
// source from a const copy constructor, and two threads copying the same Value
// would race. Eager promotion means a const CowStr is never written to at all.
//
// Because the promoted body is immutable, it is also the right place to cache
// the two string properties the scanning ops recompute per character (see
// asciiState/nGraphemes below).
// ---- strings that share a growable buffer (docs/dev/plans/APPEND-PLAN.md) ----
//
// Three ways of building a string need the OLD text to survive unchanged while
// a new one is made from it — `$k = $s; $s ~= x`, `$s = "x" ~ $s`, and
// `$s = $s.substr(5)` — and a flat string can only do that by copying all of it
// every step (issue #130's second round: quadratic on every engine, linear in
// Rakudo). A VIEW is a range of a StrBuf instead. Bytes inside a buffer's
// written region are never moved or changed, so any number of views (and
// threads) may read them; a view whose end is the region's end may CLAIM the
// free space after it with one compare-and-swap and write there — and the same
// at the front. `$k`'s view keeps its range while `$s`'s grows past it. When
// the space runs out, the view's bytes move to a new buffer twice the size,
// with room on both sides, so each step is O(1) on average.
//
// Views are made only by the Str-building paths that ask (CowStr::appendText,
// joinPrepend/joinAppend, sub), never by `+=`: a Buf's storage is handed to C
// and must stay one flat std::string.
struct StrBuf : RefCounted {
    char* data;
    size_t cap;
    std::atomic<size_t> lo, hi;       // the written region [lo, hi); outside it is free
    std::atomic<bool> clean{true};    // every byte ever written is ASCII and not CR
    StrBuf(size_t c, size_t l, size_t h) : data(new char[c]), cap(c), lo(l), hi(h) {}
    StrBuf(const StrBuf&) = delete;
    StrBuf& operator=(const StrBuf&) = delete;
    ~StrBuf() { delete[] data; }
};
struct StrView {
    Ref<StrBuf> buf;
    size_t off, len;
    // a contiguous copy, made the first time something needs one (StrBody::str)
    mutable std::atomic<const std::string*> flat{nullptr};
    StrView(Ref<StrBuf> b, size_t o, size_t l) : buf(std::move(b)), off(o), len(l) {}
    ~StrView() { delete flat.load(std::memory_order_relaxed); }
};

struct StrBody : RefCounted {   // owned by CowStr, which keeps its count by hand (design C)
    std::string text;           // the text — empty for a view, which reads `view`
    StrView* view = nullptr;    // owned; set for a range of a StrBuf
    // All -1 until computed, then 0/1. Racing threads may each compute one of
    // these, but the text is immutable so they compute the same answer — the
    // store is idempotent and needs no lock.
    mutable std::atomic<signed char> allAscii{-1};   // every byte < 0x80: a byte index is a codepoint index
    mutable std::atomic<signed char> crFree{-1};     // no CR: with allAscii, a byte index is a GRAPHEME index
                                                     // (CR LF is the one ASCII sequence that clusters, GB3)
    // NFC, as nfcNormalize sees it: what a join may assume of each side, so it
    // renormalizes only where they meet (nfcAppendCow). Most text is, but not
    // all of it — a socket's bytes or a `.subst` result are kept as they came
    // (a file's, $*IN's and a pipe's are normalized as read: nfcDecodeInPlace).
    // (Beside the other flags, in what was padding: a body is no bigger.)
    mutable std::atomic<signed char> nfc{-1};
    mutable std::atomic<long long>   nGraphemes{-1}; // .chars
    // Byte-offset tables for POSITIONAL ops on non-ASCII text, built lazily by
    // cowCpIndex/cowGraphemeIndex (Builtins.cpp). Without them every positional
    // op re-decoded the WHOLE text per call, so one `é` anywhere turned a
    // scanner into O(n²) — the non-ASCII half of STRING-SCAN-QUADRATICS
    // (JSON::Fast on a 203 KB doc: 52.8 s → ASCII-band once cached). Install is
    // a CAS; a racing loser deletes its copy — both compute identical tables
    // from the immutable text. acquire/release: the pointer gates a filled
    // vector, the byteset lesson.
    mutable std::atomic<const std::vector<uint32_t>*> cpIndex{nullptr}; // byte offset of codepoint i, +end sentinel
    mutable std::atomic<const std::vector<uint32_t>*> gIndex{nullptr};  // byte offset of grapheme g, +end sentinel
    explicit StrBody(std::string t) : text(std::move(t)) {}
    explicit StrBody(StrView* v) : view(v) {}
    // The text, contiguous: a view's is flattened once and kept (the same
    // publish-once CAS as cpIndex — racing threads build identical copies).
    const std::string& str() const { return view ? flatView() : text; }
    size_t size() const { return view ? view->len : text.size(); }
    // (out of line on purpose: inlined into each of the ~2,000 readers of
    // str(), it cost every string read ~1% in code size alone)
    const std::string& flatView() const;
    // Its sole owner is about to rewrite the text (CowStr::mut): every cached
    // property describes the old one.
    void invalidate() {
        allAscii.store(-1, std::memory_order_relaxed);
        crFree.store(-1, std::memory_order_relaxed);
        nGraphemes.store(-1, std::memory_order_relaxed);
        nfc.store(-1, std::memory_order_relaxed);
        delete cpIndex.exchange(nullptr, std::memory_order_acq_rel);
        delete gIndex.exchange(nullptr, std::memory_order_acq_rel);
    }
    ~StrBody() {
        delete cpIndex.load(std::memory_order_relaxed);
        delete gIndex.load(std::memory_order_relaxed);
        delete view;
    }
};

// RAKUPP_APPEND=force: every promoted string is a view of a buffer, so every
// reader of a string's text goes through the flatten (APPEND-PLAN.md A1) — the
// debug mode that proves the readers, as RAKUPP_NO_KERNELS does the kernels.
extern bool g_strViewsForced;

// VALUE32-PLAN's B-or-C measurement (tools/str-census.md): what a Value's
// string costs by length band — the strings made, the copies, and the inline
// texts an instance wrote itself, which is what design B would give a body of
// its own. Compiled out of every normal build; Value.cpp dumps it at exit.
#ifdef RAKUPP_STR_CENSUS
#define RAKUPP_STR_CEN(...) __VA_ARGS__
void strCensusTake(size_t n);
void strCensusCopy(size_t n, bool shared);
void strCensusLife(size_t n);
// held around the evaluation of a string literal: the strings take() makes
// meanwhile are re-made literals, which B could share from the AST instead
struct StrCenLit { StrCenLit(); ~StrCenLit(); };
#else
#define RAKUPP_STR_CEN(...)
#endif
class CowStr {
    // 16 bytes (VALUE32-PLAN design C, step 2), in one of two forms that the
    // last byte tells apart:
    // - INLINE, a text of up to kInline bytes: raw_[0, len) is the text, the
    //   bytes after it are zero, and raw_[kTag] is kInline - len — so a 15-byte
    //   text's NUL is that byte, and every text is NUL-terminated as c_str()
    //   promises. With the tail zeroed, two inline texts are equal exactly
    //   when their 16 bytes are.
    // - a BODY: raw_[0, sizeof(void*)) is a StrBody* that holds one count, the
    //   rest is zero, and raw_[kTag] is kBody.
    // A text longer than kInline is always a body. A shorter one is a body only
    // when promote() asked for one (a Buf handed to C), or when a body nothing
    // else held was rewritten in place and shrank. Nothing in the 16 bytes
    // points at them, so a CowStr may be moved bitwise (ValueVec relies on it).
    // …and 8 bytes where a body is reached by a 32-bit handle (BodyPool.h,
    // VALUE32-PLAN's step to 32): the same two forms, a text of up to 7 bytes
    // inline, and the body's handle in the first four.
    static constexpr size_t kBytes = RAKUPP_BODY_HANDLES ? 8 : 16;
    static constexpr size_t kInline = kBytes - 1;
    static constexpr size_t kTag = kBytes - 1;       // the byte that says which form
    static constexpr unsigned char kBody = 0x80;
    alignas(8) char raw_[kBytes];
#ifdef RAKUPP_STR_CENSUS
    // `fresh_`: this instance wrote its inline text (B would hold a body for
    // it). `shared_`: copied since, so B's next write detaches into another.
    bool fresh_ = false;
    mutable bool shared_ = false;
    void cenEnd() { if (fresh_ && !isBody() && ilen()) strCensusLife(ilen()); fresh_ = shared_ = false; }
    void cenWrite() { if (shared_ || !fresh_) { cenEnd(); fresh_ = true; } }
#endif

    unsigned char tag() const { return (unsigned char)raw_[kTag]; }
    bool isBody() const { return tag() == kBody; }
    size_t ilen() const { return kInline - tag(); }   // (inline only)
    const StrBody* bodyRaw() const {                    // (body only)
#if RAKUPP_BODY_HANDLES
        std::uint32_t h;
        std::memcpy(&h, raw_, sizeof h);
        return static_cast<const StrBody*>(BodyPool::dec(h));
#else
        const StrBody* b;
        std::memcpy(&b, raw_, sizeof b);
        return b;
#endif
    }
    void setEmptyRaw() { std::memset(raw_, 0, kTag); raw_[kTag] = (char)kInline; }
    // Drop the body's count, if this holds one; the bytes are left as they are.
    void drop() noexcept { if (isBody()) Ref<const StrBody>::releaseRaw(bodyRaw()); }
    // Copy n <= kInline bytes without a call: two fixed-size copies that
    // overlap in the middle. A memcpy of a variable length is a call to the
    // library's, and every short string written paid one (perf-guard's
    // `prepend` +5% instructions, re-evaluating its literal each turn).
    static void copySmall(char* d, const char* x, size_t n) {
        if (n >= 8) {
            std::uint64_t a, b;
            std::memcpy(&a, x, 8); std::memcpy(&b, x + n - 8, 8);
            std::memcpy(d, &a, 8); std::memcpy(d + n - 8, &b, 8);
        }
        else if (n >= 4) {
            std::uint32_t a, b;
            std::memcpy(&a, x, 4); std::memcpy(&b, x + n - 4, 4);
            std::memcpy(d, &a, 4); std::memcpy(d + n - 4, &b, 4);
        }
        else if (n) { d[0] = x[0]; d[n / 2] = x[n / 2]; d[n - 1] = x[n - 1]; }
    }
    // n <= kInline. `x` may point into this string's own text, inline or in the
    // body about to be dropped: it is copied out first.
    void setInline(const char* x, size_t n) {
        char t[kBytes] = {};
        copySmall(t, x, n);
        t[kTag] = (char)(kInline - n);
        drop();
        std::memcpy(raw_, t, kBytes);
    }
    void setBody(Ref<const StrBody> b) {
        const StrBody* p = b.leak();
        drop();
        std::memset(raw_, 0, kBytes);
#if RAKUPP_BODY_HANDLES
        const std::uint32_t h = BodyPool::enc(p);
        std::memcpy(raw_, &h, sizeof h);
#else
        std::memcpy(raw_, &p, sizeof p);
#endif
        raw_[kTag] = (char)kBody;
    }
public:
    // The same string, cheaply: one shared body, or the same short text.
    bool sameRep(const CowStr& o) const { return std::memcmp(raw_, o.raw_, kBytes) == 0; }
private:

    // The text, kept the way its length asks for. take() is what the census
    // counts as a string made; store() is the same without the count.
    void store(std::string x) {
        if (x.size() > kInline) setBody(g_strViewsForced ? forcedView(x) : makeRef<const StrBody>(std::move(x)));
        else setInline(x.data(), x.size());
    }
    void take(std::string x) {
        RAKUPP_STR_CEN(strCensusTake(x.size()); cenEnd();)
        store(std::move(x));
        RAKUPP_STR_CEN(fresh_ = !isBody();)
    }
    // take() of a view, which needs no std::string when the text is short
    void takeView(std::string_view x) {
        if (x.size() > kInline) { take(std::string(x)); return; }
        RAKUPP_STR_CEN(strCensusTake(x.size()); cenEnd();)
        setInline(x.data(), x.size());
        RAKUPP_STR_CEN(fresh_ = true;)
    }
    static Ref<const StrBody> forcedView(const std::string& x);

public:
    CowStr() noexcept { setEmptyRaw(); }
    // Both converting constructors are explicit ON PURPOSE. With an implicit
    // std::string -> CowStr alongside the CowStr -> std::string_view below,
    // every `cond ? value.s : someString` became an ambiguous conversion in
    // both directions. Assignment (operator= just below) covers the cases that
    // actually want to convert.
    explicit CowStr(const char* x) { setEmptyRaw(); takeView(x); }
    explicit CowStr(std::string x) { setEmptyRaw(); take(std::move(x)); }
    // A copy is its 16 bytes and, for a body, one more count.
    CowStr(const CowStr& o) noexcept {
        std::memcpy(raw_, o.raw_, kBytes);
        if (isBody()) bodyRaw()->refs_.fetch_add(1, std::memory_order_relaxed);
        RAKUPP_STR_CEN(strCensusCopy(o.size(), o.isBody()); o.shared_ = true;)
    }
    CowStr& operator=(const CowStr& o) noexcept {
        if (this == &o) return *this;
        if (o.isBody()) o.bodyRaw()->refs_.fetch_add(1, std::memory_order_relaxed);
        RAKUPP_STR_CEN(cenEnd(); strCensusCopy(o.size(), o.isBody()); o.shared_ = true;)
        drop();
        std::memcpy(raw_, o.raw_, kBytes);
        return *this;
    }
    CowStr(CowStr&& o) noexcept {
        std::memcpy(raw_, o.raw_, kBytes);
        o.setEmptyRaw();
        RAKUPP_STR_CEN(fresh_ = o.fresh_; shared_ = o.shared_; o.fresh_ = o.shared_ = false;)
    }
    CowStr& operator=(CowStr&& o) noexcept {
        if (this == &o) return *this;
        RAKUPP_STR_CEN(cenEnd();)
        drop();
        std::memcpy(raw_, o.raw_, kBytes);
        o.setEmptyRaw();
        RAKUPP_STR_CEN(fresh_ = o.fresh_; shared_ = o.shared_; o.fresh_ = o.shared_ = false;)
        return *this;
    }
    ~CowStr() { RAKUPP_STR_CEN(cenEnd();) drop(); }
    CowStr& operator=(const std::string& x) { takeView(x); return *this; }
    CowStr& operator=(std::string&& x) { take(std::move(x)); return *this; }
    CowStr& operator=(const char* x) { takeView(x); return *this; }
    CowStr& operator=(std::string_view x) { takeView(x); return *this; }

    // The text, as a VIEW: all a reader needs, and what a CowStr can answer
    // however it keeps the text. Valid while this CowStr is unchanged and
    // where it is (an inline text moves with it); NUL-terminated, as c_str().
    std::string_view str() const {
        return isBody() ? std::string_view(bodyRaw()->str()) : std::string_view(raw_, ilen());
    }
    operator std::string_view() const { return str(); }           // NOLINT(google-explicit-constructor)
    // The text as a std::string of its own — what std::string(str()) makes,
    // by the faster road for a body: a short std::string is copied whole,
    // where one built from a view calls memmove for its bytes (+4% of the
    // instructions in perf-guard's `prepend`).
    std::string copyText() const {
        if (isBody()) return bodyRaw()->str();
        std::string r(raw_, kInline);   // (a fixed length copies without a call; the tail is zeros)
        r.resize(ilen());
        return r;
    }
    // The shared body, when there is one (null for an inline text).
    // NativeHelpers::Blob's pointer-to retains it so a pointer handed to C
    // outlives the Value copy it was taken from.
    Ref<const StrBody> bodyPtr() const {
        if (!isBody()) return nullptr;
        bodyRaw()->refs_.fetch_add(1, std::memory_order_relaxed);
        return Ref<const StrBody>::adopt(bodyRaw());
    }

    // Force the shared body even for an inline text. A Buf built by `allocate`
    // (or `Buf.new`) is a NATIVE BUFFER: its address is handed to C, which
    // writes through it, so the storage must be shared with every copy of the
    // value and must outlive the call. Left inline, a short buffer could only
    // give C a pointer to a temporary COPY — mysql_stmt_bind_result filled
    // memory no one read, and the copy was recycled underneath the driver.
    void promote() {
        if (isBody()) return;
        setBody(makeRef<const StrBody>(std::string(raw_, ilen())));
        RAKUPP_STR_CEN(fresh_ = shared_ = false;)
    }

    // Write access that KEEPS the shared body. A Buf is a reference-semantics
    // container in Raku — `my $c = $b; $c[0] = 9` is visible through `$b` — and
    // its storage may also be bound into C, which writes through the same
    // address (mysql_stmt_bind_result fills a length array the Raku side then
    // reads). The other writers detach, which forks both of those. Only the
    // cheap scanning flags are invalidated: the byte-offset index tables are
    // built by positional STRING ops, which no byte buffer runs. An inline
    // text is written where it is: the bytes past its end are not the caller's.
    char* mutInPlace() {
        if (!isBody()) { RAKUPP_STR_CEN(cenWrite();) return ilen() ? raw_ : nullptr; }
        if (bodyRaw()->view) setBody(makeRef<const StrBody>(std::string(bodyRaw()->str())));   // (a Buf is never a view)
        StrBody* b = const_cast<StrBody*>(bodyRaw());
        b->allAscii.store(-1, std::memory_order_relaxed);
        b->crFree.store(-1, std::memory_order_relaxed);
        b->nGraphemes.store(-1, std::memory_order_relaxed);
        b->nfc.store(-1, std::memory_order_relaxed);
        return b->text.empty() ? nullptr : &b->text[0];
    }

    // A write through a std::string: `f(std::string&)` rewrites the text. The
    // reference is good for the call only: an inline text has no std::string,
    // so f gets a copy, and what it leaves is stored back.
    template <class F> void edit(F&& f) {
        if (isBody()) { std::forward<F>(f)(ownText()); return; }
        std::string t(raw_, ilen());
        std::forward<F>(f)(t);
        RAKUPP_STR_CEN(cenWrite();)
        store(std::move(t));
    }

private:
    // A body's text to write, held by this CowStr alone. A SHARED body is
    // copied into a new one first, so a mutation never reaches another Value
    // holding the same text, and a view is flattened into one.
    //
    // A body nothing else holds is not shared, so there is nothing to protect:
    // it is written where it is, keeping the string a body (a later copy of the
    // value stays a count bump). Detaching it anyway copied the whole text on
    // every `~=` and left it unshared, and from then on every copy of the
    // value — the result of a closure, a method or an rw sub that ends in
    // `$s ~= …` — copied the text again: 40,000 appends through a closure took
    // 0.07 s, through an `is rw` parameter 0.27 s (issue #130).
    std::string& ownText() {   // (body only)
        const StrBody* b = bodyRaw();
        if (b->view || b->refs_.load(std::memory_order_acquire) != 1) {
            setBody(makeRef<const StrBody>(std::string(b->str())));
            b = bodyRaw();
        }
        else const_cast<StrBody*>(b)->invalidate();
        return const_cast<StrBody*>(b)->text;
    }
    // An append to an inline text: where it is while it fits, else into a
    // body. Moving it into a body is how a string grows past kInline, and the
    // next append writes into that body in place (ownText, above).
    void append(const char* x, size_t n) {
        if (isBody()) { ownText().append(x, n); return; }
        const size_t l = ilen();
        if (l + n <= kInline) {
            RAKUPP_STR_CEN(cenWrite();)
            if (n) std::memmove(raw_ + l, x, n);   // (x may be this text)
            raw_[kTag] = (char)(kInline - l - n);
            return;
        }
        std::string t;
        t.reserve(l + n);
        t.append(raw_, l).append(x, n);
        store(std::move(t));
    }
public:
    // The cache lives on the shared body, so it survives only for body
    // strings — which is exactly the case that needs it. Short strings are
    // cheap to rescan.
    const StrBody* body() const { return isBody() ? bodyRaw() : nullptr; }

    // the read forwards, through str()
    size_t size()  const { return isBody() ? bodyRaw()->size() : ilen(); }   // (a view is not flattened for it)
    bool   empty() const { return isBody() ? bodyRaw()->size() == 0 : tag() == kInline; }
    const char* c_str() const { return str().data(); }   // (str() is NUL-terminated)
    const char* data()  const { return str().data(); }
    char   back()  const { return str().back(); }
    char operator[](size_t i) const { return str()[i]; }
    std::string substr(size_t p = 0, size_t n = std::string::npos) const { return std::string(str().substr(p, n)); }
    size_t find(std::string_view x, size_t p = 0) const { return str().find(x, p); }
    size_t find(char x, size_t p = 0) const { return str().find(x, p); }
    size_t find(const char* x, size_t p = 0) const { return str().find(x, p); }
    size_t rfind(std::string_view x, size_t p = std::string::npos) const { return str().rfind(x, p); }
    size_t rfind(char x, size_t p = std::string::npos) const { return str().rfind(x, p); }
    size_t rfind(const char* x, size_t p = std::string::npos) const { return str().rfind(x, p); }
    size_t find_first_not_of(const char* x, size_t p = 0) const { return str().find_first_not_of(x, p); }
    int compare(std::string_view x) const { return str().compare(x); }
    int compare(size_t p, size_t n, std::string_view x) const { return str().compare(p, n, x); }
    std::string_view::const_iterator begin() const { return str().begin(); }
    std::string_view::const_iterator end()   const { return str().end(); }

    // Mutating forwards — each detaches a shared body. An inline text is
    // rewritten where it is, keeping its tail zero.
    void clear() { RAKUPP_STR_CEN(cenEnd();) drop(); setEmptyRaw(); }
    void pop_back() {
        if (isBody()) { ownText().pop_back(); return; }
        RAKUPP_STR_CEN(cenWrite();)
        const size_t l = ilen();   // (> 0, as std::string's pop_back asks)
        raw_[l - 1] = 0;
        raw_[kTag] = (char)(kInline - l + 1);
    }
    void resize(size_t n) { resize(n, '\0'); }
    void resize(size_t n, char c) {
        if (isBody()) { ownText().resize(n, c); return; }
        const size_t l = ilen();
        if (n > kInline) { std::string t(raw_, l); t.resize(n, c); store(std::move(t)); return; }
        RAKUPP_STR_CEN(cenWrite();)
        if (n > l) std::memset(raw_ + l, c, n - l);
        else std::memset(raw_ + n, 0, l - n);
        raw_[kTag] = (char)(kInline - n);
    }
    void erase(size_t p, size_t n = std::string::npos) {
        if (isBody()) { ownText().erase(p, n); return; }
        const size_t l = ilen();
        if (p > l) throw std::out_of_range("CowStr::erase");   // (as std::string's)
        if (n > l - p) n = l - p;
        RAKUPP_STR_CEN(cenWrite();)
        std::memmove(raw_ + p, raw_ + p + n, l - p - n);
        std::memset(raw_ + l - n, 0, n);
        raw_[kTag] = (char)(kInline - (l - n));
    }
    void replace(size_t p, size_t n, const std::string& x) { edit([&](std::string& t) { t.replace(p, n, x); }); }
    CowStr& operator+=(const std::string& x) { append(x.data(), x.size()); return *this; }
    CowStr& operator+=(std::string_view x) { append(x.data(), x.size()); return *this; }   // (a CowStr's text, its own included)
    CowStr& operator+=(const char* x) { append(x, std::strlen(x)); return *this; }
    CowStr& operator+=(char x) { append(&x, 1); return *this; }
    // The Str-building paths, which may answer with a view (see StrBuf above).
    // appendText is `+=` for a Str: in place into a sole-owned flat body as
    // before, into the free space after a view, and — for a body others hold —
    // into a new buffer rather than a copy that the next shared append would
    // make again. The others answer false for "do it the flat way", with `out`
    // untouched: joinPrepend is `x ~ r`, joinAppend is `l ~ x` (only when `l` is
    // a view already), sub is a byte range of a body string. The caller keeps
    // Raku's text rules (NFC at the join, grapheme indexing): these only move
    // bytes.
    void appendText(const char* x, size_t n) {
        // the common case first, inline: a flat body nothing else holds grows
        // where it is, exactly as `+=` does
        if (isBody()) {
            const StrBody* b = bodyRaw();
            if (!b->view && b->refs_.load(std::memory_order_acquire) == 1) {
                StrBody* w = const_cast<StrBody*>(b);
                w->invalidate();
                w->text.append(x, n);
                return;
            }
        }
        appendTextSlow(x, n);
    }
    void appendText(std::string_view x) { appendText(x.data(), x.size()); }
    void appendTextSlow(const char* x, size_t n);
    // appendText of text the caller knows is ASCII. An ASCII tail cannot change
    // whether the text is NFC, so the body keeps saying so (StrBody::nfc), and
    // the next non-ASCII join need not read the whole string to find out.
    void appendAscii(std::string_view x) {
        const signed char nfc = isBody() ? bodyRaw()->nfc.load(std::memory_order_relaxed) : -1;
        appendText(x.data(), x.size());
        if (nfc >= 0 && isBody()) bodyRaw()->nfc.store(nfc, std::memory_order_relaxed);
    }
    // `$s = x ~ $s`: into the free space before a view; a flat body (whose
    // front cannot grow) moves into a buffer with room in front, once.
    void prependText(const char* x, size_t n);
    void prependText(std::string_view x) { prependText(x.data(), x.size()); }
    // the first byte, 0 for an empty string — without flattening a view
    unsigned char firstByte() const {
        if (!isBody()) return (unsigned char)raw_[0];   // (an empty text's NUL)
        const StrBody* b = bodyRaw();
        if (b->view) return b->view->len ? (unsigned char)b->view->buf->data[b->view->off] : 0;
        return b->text.empty() ? 0 : (unsigned char)b->text[0];
    }
    // the bytes, without flattening a view (str() copies a view out, once)
    const char* bytes() const {
        if (!isBody()) return raw_;
        const StrBody* b = bodyRaw();
        return b->view ? b->view->buf->data + b->view->off : b->text.data();
    }
    // Keep the first `keep` bytes, then write mid and x[0, n): a join that
    // renormalized where the two texts met (nfcAppendCow). In place for a flat
    // body nothing else holds, as appendText is.
    void spliceTail(size_t keep, const std::string& mid, const char* x, size_t n);
    static bool joinPrepend(CowStr& out, const char* x, size_t n, const CowStr& r);
    static bool joinAppend(CowStr& out, const CowStr& l, const char* x, size_t n);
    static bool sub(CowStr& out, const CowStr& s, size_t off, size_t len);
    bool isView() const { return isBody() && bodyRaw()->view; }
};

// The implicit CowStr -> std::string_view conversion does not apply when BOTH
// operands are CowStr (no conversion is considered for a built-in operator with
// no candidate), so the comparisons and concatenation are spelled out.
// Two copies of one value share its body: equal without reading a byte of it
// (binding an `is rw` argument compared the whole text of the caller's string
// with the parameter's copy of it, on every call).
inline bool operator==(const CowStr& a, const CowStr& b) {
    if (a.sameRep(b)) return true;
    return (a.body() || b.body()) && a.str() == b.str();   // (two inline texts differ in their bytes)
}
inline bool operator!=(const CowStr& a, const CowStr& b) { return !(a == b); }
inline bool operator<(const CowStr& a, const CowStr& b)  { return a.str() <  b.str(); }
inline bool operator>(const CowStr& a, const CowStr& b)  { return a.str() >  b.str(); }
inline bool operator<=(const CowStr& a, const CowStr& b) { return a.str() <= b.str(); }
inline bool operator>=(const CowStr& a, const CowStr& b) { return a.str() >= b.str(); }
inline std::string strCat(std::string_view a, std::string_view b) {
    std::string r;
    r.reserve(a.size() + b.size());
    r.append(a).append(b);
    return r;
}
inline std::string operator+(const CowStr& a, const CowStr& b) { return strCat(a.str(), b.str()); }
inline std::string operator+(const CowStr& a, const std::string& b) { return strCat(a.str(), b); }
inline std::string operator+(const std::string& a, const CowStr& b) { return strCat(a, b.str()); }
inline std::string operator+(const CowStr& a, const char* b) { return strCat(a.str(), b); }
inline std::string operator+(const char* a, const CowStr& b) { return strCat(a, b.str()); }
inline std::string operator+(const CowStr& a, char b) { return strCat(a.str(), std::string_view(&b, 1)); }
// std::string's own comparisons are templates, and template deduction never
// considers a user-defined conversion — so `value.s == "Int"` needs real
// candidates rather than the conversion operator above.
#define RAKUPP_COWSTR_CMP(OP)                                                                  \
    inline bool operator OP(const CowStr& a, const char* b)        { return a.str() OP b; }    \
    inline bool operator OP(const char* a, const CowStr& b)        { return a OP b.str(); }    \
    inline bool operator OP(const CowStr& a, const std::string& b) { return a.str() OP b; }    \
    inline bool operator OP(const std::string& a, const CowStr& b) { return a OP b.str(); }
RAKUPP_COWSTR_CMP(<)
RAKUPP_COWSTR_CMP(>)
RAKUPP_COWSTR_CMP(<=)
RAKUPP_COWSTR_CMP(>=)
#undef RAKUPP_COWSTR_CMP
// `==` and `!=` are spelled out rather than generated, because a comparison
// against a STRING LITERAL should not cost a strlen and the generated
// `const char*` form makes one unavoidable. The literal's length is known at
// compile time; passed as a pointer it is not, so `operator==(const string&,
// const char*)` calls strlen on EVERY comparison. That is not a detail here:
// the built-in method ladder guards several hundred of its arms with
// `inv.t == VT::Type && inv.s == "SomeType"`, so one `Point.new` compares the
// invocant's type name against most of them, and a construction profile put
// 565 of 3,396 main-thread samples in strlen alone. With the length as a
// template parameter the usual case — a literal of a different length — is one
// integer compare and no call at all. MName plays the same trick for the
// method name (see MethodName.h); this is its half for the invocant's.
//
// The pointer forms have to be TEMPLATES for that to work. As plain
// non-template functions they win outright: an array-to-pointer conversion
// ranks as an exact match, and a non-template beats a template on the
// tiebreak — so the literal overload below sat unused, and measured as
// nothing. Deducing `const P&` instead makes a literal deduce P as an ARRAY
// type, which the enable_if rejects, leaving the array overload as the only
// candidate. (Verified both ways: without the constraint the pointer form is
// selected for `c == "literal"`.)
//
// The `char (&)[N]` forms are the safety half. A mutable buffer (`char
// buf[64]`) also binds to an array reference, and its CONTENT is shorter than
// its extent, so the compile-time length would be the wrong length for it. A
// non-const array prefers those overloads by exact match and is sent to the
// strlen path, where it belongs; string literals are `const char[N]` and take
// the fast one.
inline bool operator==(const CowStr& a, const std::string& b) { return a.str() == b; }
inline bool operator==(const std::string& a, const CowStr& b) { return a == b.str(); }
inline bool operator!=(const CowStr& a, const std::string& b) { return a.str() != b; }
inline bool operator!=(const std::string& a, const CowStr& b) { return a != b.str(); }
template <class P>
inline std::enable_if_t<std::is_same_v<P, const char*> || std::is_same_v<P, char*>, bool>
operator==(const CowStr& a, const P& b) { return a.str() == b; }
template <class P>
inline std::enable_if_t<std::is_same_v<P, const char*> || std::is_same_v<P, char*>, bool>
operator==(const P& a, const CowStr& b) { return a == b.str(); }
template <class P>
inline std::enable_if_t<std::is_same_v<P, const char*> || std::is_same_v<P, char*>, bool>
operator!=(const CowStr& a, const P& b) { return a.str() != b; }
template <class P>
inline std::enable_if_t<std::is_same_v<P, const char*> || std::is_same_v<P, char*>, bool>
operator!=(const P& a, const CowStr& b) { return a != b.str(); }
template <std::size_t N>
inline bool operator==(const CowStr& a, const char (&lit)[N]) {
    const std::string_view s = a.str();
    return s.size() == N - 1 && std::memcmp(s.data(), lit, N - 1) == 0;
}
template <std::size_t N>
inline bool operator==(const char (&lit)[N], const CowStr& a) { return a == lit; }
template <std::size_t N>
inline bool operator!=(const CowStr& a, const char (&lit)[N]) { return !(a == lit); }
template <std::size_t N>
inline bool operator!=(const char (&lit)[N], const CowStr& a) { return !(a == lit); }
template <std::size_t N>
inline bool operator==(const CowStr& a, char (&buf)[N]) { return a.str() == static_cast<const char*>(buf); }
template <std::size_t N>
inline bool operator==(char (&buf)[N], const CowStr& a) { return a.str() == static_cast<const char*>(buf); }
template <std::size_t N>
inline bool operator!=(const CowStr& a, char (&buf)[N]) { return a.str() != static_cast<const char*>(buf); }
template <std::size_t N>
inline bool operator!=(char (&buf)[N], const CowStr& a) { return a.str() != static_cast<const char*>(buf); }
inline std::ostream& operator<<(std::ostream& o, const CowStr& x) { return o << x.str(); }

// codepoint -> UTF-8 (shared: Str-Range endpoints derive their text from rFrom/rTo)
inline std::string cpToU8(uint32_t cp) {
    std::string o;
    if (cp < 0x80) o += (char)cp;
    else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    return o;
}
// …and back. Str ranges and the `...` string sequence both dispatch on the
// CODEPOINT count (Rakudo tests `.codes` there, not bytes), so both live here
// rather than as a lambda re-declared at each site.
inline long long u8CpLen(std::string_view s) {
    long long n = 0;
    for (unsigned char ch : s) if ((ch & 0xC0) != 0x80) n++;
    return n;
}
inline uint32_t u8FirstCp(std::string_view s) {
    if (s.empty()) return 0;
    unsigned char c0 = s[0];
    if (c0 < 0x80) return c0;
    int len = (c0 >> 5) == 0x6 ? 2 : (c0 >> 4) == 0xE ? 3 : 4;
    uint32_t cp = c0 & (0xFF >> (len + 1));
    for (int k = 1; k < len && k < (int)s.size(); k++) cp = (cp << 6) | (s[k] & 0x3F);
    return cp;
}
// ISO 8601 for a Date/DateTime attribute map. Declared here because the value
// model renders one (say, interpolation, a container holding one) and the
// .Str/.gist/.yyyy-mm-dd method arm renders the same thing — it was written out
// twice, verbatim, including the year>9999 `+` prefix, the ±HH:MM suffix and the
// fractional-second branch.
class ValueHash;              // the hash payload (ValueHash.h, included below
using ValueMap = ValueHash;   // once Value is complete)
std::string dateGist(const ValueMap& h, bool isDate);

struct Env;
class Interpreter;
struct PadLayout; // Interpreter.h — the pad slot table a Callable's frames use

using ValueList = RVec<Value>;
using BuiltinFn = std::function<Value(Interpreter&, ValueList&)>;

// A routine's integer kernel (IntKernel.cpp): the compiled form, and whether there
// is one (-1 undecided, 0 none, 1 compiled, 2 being compiled). It lives in the
// CodeInfo, so every closure of one body shares it; each entry checks that the
// routines it calls are the ones THAT closure's scope finds (callsBound), and a
// closure whose own callees differ runs the body the ordinary way.
void intKernelFree(void* k);
struct KernelSlot {
    std::atomic<void*> k{nullptr};
    std::atomic<signed char> state{-1};
    std::atomic<unsigned char> bails{0};   // consecutive bail-outs (see tryIntKernel)
    std::atomic<bool> borrowed{false};     // k belongs to the body's AST (Stmt::kernelHome), not to this slot
    KernelSlot() = default;
    KernelSlot(const KernelSlot&) {}
    KernelSlot& operator=(const KernelSlot&) { k = nullptr; state = -1; bails = 0; borrowed = false; return *this; }
    ~KernelSlot() {
        if (void* p = k.load(std::memory_order_relaxed))
            if (!borrowed.load(std::memory_order_relaxed)) intKernelFree(p);
    }
};

// A routine's bind plan (BindPlan.h): built once, with CodeInfo::plainShape,
// and freed with the CodeInfo. A copy of the CodeInfo starts without one (its
// first call builds its own: plainSubShape).
struct BindPlan;
void bindPlanFree(const BindPlan* p);
struct BindPlanSlot {
    std::atomic<const BindPlan*> p{nullptr};
    BindPlanSlot() = default;
    BindPlanSlot(const BindPlanSlot&) {}
    BindPlanSlot& operator=(const BindPlanSlot& o) { if (this != &o) bindPlanFree(p.exchange(nullptr)); return *this; }
    ~BindPlanSlot() { bindPlanFree(p.load(std::memory_order_relaxed)); }
    const BindPlan* get() const { return p.load(std::memory_order_acquire); }
};

struct ClassInfo;   // (checkRetType's shortcut below names one)
// A callable: either a user sub (params+body+closure) or a builtin.
// The fields of a Callable that most routines never set — multi-dispatch
// candidates, the native-call state, wrappers, declarator pod, `is
// DEPRECATED`, a declared return type, an `.assuming` residual signature —
// behind one pointer, so a closure does not carry ~330 bytes of them
// (SPEED-BACKLOG 8, step 1; Callable 704 -> ~390 bytes).
struct CachedCalls;   // `is cached`: what each call answered, by the gist of its Capture (InterpreterCalls.cpp)
struct CallableCold {
    ValueList candidates;                          // multi-dispatch candidates
    std::shared_ptr<CachedCalls> cache;            // `is cached` (null = not)
    std::shared_ptr<std::string> deprecated;        // `is DEPRECATED`: what to use instead (null = not)
    // Declared return type (`of`/`returns`/`-->`), "" = none. A COERCING one
    // keeps its parens — `Map()` — because that is the whole difference between
    // checking the returned value and converting it; retTypeName() below hands
    // out the plain type name for everyone who only wants that.
    std::string retType;
    ValueList wrappers;                              // &routine.wrap({…}) stack (outermost last); .unwrap pops
    bool isNative = false;                            // `is native` — a C FFI call
    std::string nativeLib;                           // library ("" = default namespace)
    mutable std::string nativeSym;                   // …and the C symbol (a computed one is filled at first call)
    std::string nativeLibSub;                        // `is native(&sub)` — sub called at runtime for the lib path
    const Expr* nativeLibExpr = nullptr;             // `is native(EXPR)` whose declaration-time eval failed —
                                                     // retried once at first call (AST outlives the interpreter)
    mutable const Expr* nativeSymExpr = nullptr;     // ditto for `is symbol(EXPR)` — a computed C symbol name
    mutable void* nativeSymCache = nullptr;           // resolved fn pointer — dlopen/dlsym once, not per call
                                                      // (5 dlopen candidates per call cost a flat ~67 µs)
    // Prepared libffi call interface, built once per signature. ffi_prep_cif is
    // ~80 ns — 20% of a whole crossing — so it must not run per call. Opaque
    // here; see ncFreeCif. OWNED (~Callable frees it), so a copy must start
    // empty rather than inherit the pointer and free it a second time; the
    // clone simply prepares its own on first call.
    struct CifSlot {
        void* p = nullptr;
        CifSlot() = default;
        CifSlot(const CifSlot&) {}
    };
    mutable CifSlot nativeCifCache;
    std::string pod;                                  // `#|` leading declarator pod (.WHY)
    std::string podTrail;                             // …its `#=` part alone
    std::vector<std::string> opProps;                 // an operator's properties as its traits set them, flat
                                                      // (key, value) pairs (`.prec`); empty = its category's
    bool hasPrimed = false;                           // .assuming wrapper: primedParams is the residual signature
    std::vector<std::shared_ptr<Param>> primedParams; // the residual signature (copies: a primed named param
                                                      // survives with the primed value as its default)
    struct Callable* (*kernelTwin)() = nullptr;       // a compiled method's body, for the loop kernels alone (rtMethodTwin)
};
extern const CallableCold kNoCallableCold;   // Value.cpp: every field at its default

// A routine's CODE, apart from the closure it was made in (SPEED-BACKLOG 8,
// V6-PLAN P3.7): the signature and body it borrows from the AST, what was
// declared about it, its builtin, the cold block, and the caches decided at
// its first call. Callables share one copy-on-write: Callable::ci() reads it,
// Callable::ciM() gives that Callable its own before a write, so every
// Callable still behaves as if it owned all of this. The caches are `mutable`
// and fill in place on the shared copy — they depend only on what is here,
// which the sharers hold identically until one of them writes.
struct CodeInfo : RefCounted {
    std::string pkg; // enclosing package name ("" = GLOBAL) — &?ROUTINE.package
    std::string name;
    const std::vector<Param>* params = nullptr;   // borrowed from AST
    const std::vector<StmtPtr>* body = nullptr;    // borrowed from AST
    mutable DecidedOnce<signed char> hoistNeed{-1};        // see Interpreter::hoistExprDecls (-1 = undecided)
    mutable DecidedOnce<signed char> subClosureDecls{-1};  // see Interpreter::predeclareSubClosures (-1 = undecided)
    // The body's entry and exit work, as Block::entryWork has it for a block
    // (-1 = not yet scanned): 0 lets a call skip every phaser, CATCH and
    // hoisting step (see bodyEntryWork in InterpreterCore.cpp).
    mutable DecidedOnce<signed char> bodyWork{-1};
    // A block whose `next` and `last` a list method can take as a flag
    // (-1 = not yet scanned; see blockTakesLoopCtl in InterpreterCore.cpp)
    mutable DecidedOnce<signed char> loopCtlBody{-1};
    // The body's own statements have a `when` or `default`: a `succeed` that
    // reaches the call ends it (-1 = not yet scanned; see bodyWhenHome)
    mutable DecidedOnce<signed char> bodyWhen{-1};
    // 1 = a plain sub: every step of a call that its shape rules out can be
    // left out (Interpreter::callPlainSub); 2 = one whose parameters or return
    // type name a core type the lean binder takes too (Param::leanType,
    // leanRet); 0 = not; -1 = not yet decided. PublishedOnce, because the
    // flag is all a thread taking callPlainSub reads before it uses padLayout
    // and the parameters' padSlot — the payload another thread's first call
    // built (padReady publishes it to the thread that decides this one). As
    // a relaxed flag, a thread could see 1 and the layout half-built:
    // ThreadSanitizer named it from eight `start` blocks making a sub's first
    // calls at once (issue #193).
    mutable PublishedOnce<signed char> plainShape{-1};
    mutable BindPlanSlot bindPlan;   // …and what its binder reads (set whenever plainShape is 1 or 2)
    mutable DecidedOnce<signed char> leanRet{0};   // (a LeanType, for plainShape 2)
    // …and a method's (plainMethodShape, PlainMethod.cpp): -1 undecided, 0 the full path, 1-3 callPlainMethod
    mutable PublishedOnce<signed char> plainMeth{-1};
    mutable KernelSlot intKernel;
    // 1 = the body mentions `@_` (bodyUsesAtUnderscore): a method with no
    // parameters builds that array only then. -1 = not yet scanned.
    mutable DecidedOnce<signed char> atArgsScan{-1};
    // 1 = the body may touch the topic (bodyMayUseTopic): only then does a call
    // give the routine a `$_` of its own. -1 = not yet scanned.
    mutable DecidedOnce<signed char> topicScan{-1};
    // a BLOCK that may read `@_` (Interpreter::blockTakesAtArgs, a deep scan): 1,
    // or 0 and a call gives it none. -1 = not yet scanned.
    mutable DecidedOnce<signed char> blockAtArgs{-1};
    // a body that may reach its `state` frame (Interpreter::stateFrameOf, a deep
    // scan): 1, or 0 and a call hangs its frame from the closure itself, with no
    // `state` frame made at all. -1 = not yet scanned.
    mutable DecidedOnce<signed char> stateFrameNeed{-1};
    // Three more static properties of the AST that callCallableRaw used to
    // recompute on EVERY call. Each is cheap once and worthless repeated; a
    // 73,603-call parse pays for them 73,603 times. -1/undecided as above.
    // These two flags PUBLISH the fields under them, so they are PublishedOnce
    // (release/acquire) rather than DecidedOnce (relaxed), and the payloads are
    // atomic rather than plain. As plain ints under a relaxed flag, two threads
    // calling one `sub` at the same time raced writing the bounds — which is
    // undefined behaviour even though both compute the same numbers, and worse,
    // a reader could see arityShape == 1 while the bounds were still 0 and
    // reject a perfectly good call. ThreadSanitizer had been reporting it from
    // t/stress/parallel-map.raku, the case that shares nothing at all.
    mutable PublishedOnce<signed char> arityShape{-1};     // 1 = the arity pre-check applies to this callable
    mutable DecidedOnce<int> arityMaxPos{0}, arityReqPos{0}; // …and its precomputed bounds (valid when arityShape == 1)
    mutable DecidedOnce<bool> arityUnbounded{false};
    // Pad resolution (PADS-PLAN.md), decided at first call. padReady publishes
    // padLayout (built under the interpreter's pad mutex; the flag is the
    // acquire edge for threads that did not build it). The layout itself is
    // cached per BODY on the interpreter — two Callables sharing one body
    // (.assuming wrappers) must agree on slot numbers, because the slot
    // annotations live on the shared AST nodes.
    mutable PublishedOnce<signed char> padReady{-1};       // 1 = padLayout set (may be null: owner has no pads)
    mutable std::shared_ptr<const PadLayout> padLayout;
    mutable PublishedOnce<signed char> catchScan{-1};      // 1 = body holds an inline CATCH block
    mutable PublishedOnce<signed char> phaserScan{-1};     // 1 = body holds an ENTER/LEAVE/… phaser block
    mutable PublishedOnce<signed char> protoTypedScan{-1}; // 1 = a multi group whose proto types a positional
    mutable PublishedOnce<signed char> protoShapeScan{-1}; // 1 = a multi SUB group whose proto bounds the positionals (arity or |c(…))
    // The registered END phasers nested anywhere in this body (issue #70): every
    // call re-captures them, so they run at exit in the scope of the LAST call.
    // Decided at first call — the registry that knows them is shared, this
    // answer is not — and published the way padLayout is: the payload is
    // written under the interpreter's END mutex, the flag releases it.
    mutable PublishedOnce<signed char> endsScan{-1};       // 1 = endsWithin is set
    mutable std::shared_ptr<const std::vector<Block*>> endsWithin;
    mutable DecidedOnce<Stmt*> catchBlkCache{nullptr};     // …which one (valid when catchScan == 1)
    // …and the body's CONTROL block, which is a DIFFERENT thing: it handles
    // control exceptions (warn, take, emit) and must not swallow an ordinary
    // throw the way a CATCH does. execBlock has always told the two apart; the
    // callable paths lumped them together, so a `CONTROL` declared in a `do {}`
    // or a sub body was registered nowhere and its warnings went to stderr.
    mutable PublishedOnce<signed char> controlScan{-1};    // 1 = body holds an inline CONTROL block
    mutable DecidedOnce<Stmt*> controlBlkCache{nullptr};   // …which one (valid when controlScan == 1)
    IStr declFile;                                 // source file the routine was declared in (backtrace .file); interned: a closure copies 4 bytes, not the path
    int declLine = 0;                              // …and the line, for `&foo.line`
    // Language revision this routine was DECLARED under (0=6.c, 1=6.d, 2=6.e),
    // or -1 for callables the runtime makes up (WhateverCode, wrappers,
    // builtins), which simply run under whatever their caller is. Declared
    // routines carry it because the revision belongs to the code, not to the
    // process: a 6.e module's sub must keep 6.e semantics when a 6.d program
    // calls it, and a 6.d module must not acquire 6.e ones by being `use`d
    // from a 6.e program.
    int langRev = -1;
    // …and, in the four bytes the int above leaves padded, whether the routine
    // was declared under `use experimental :rakuast`. Same rule, same reason:
    // a module that opened the RakuAST:: namespace keeps it open inside its own
    // routines when a program that never asked for it calls them — which is the
    // whole case the namespace exists to serve. Swapped in beside langRev, on
    // the same guard, so a process where neither feature appears pays nothing.
    bool rakuAst = false;
    // A parametric role's method as ONE parameterization has it (`R[Int]`'s
    // copy of `method foo(T $t)`): `closure` binds the role's parameters, so
    // the body and the signature read them from there, and the per-call
    // injection of the invocant class's bindings (which cannot tell R[Int]
    // from R[Str]) is skipped. Shares the padding after langRev.
    bool roleConcrete = false;
    // A method `--exe` compiled: its body is a builtin, but it is a user's, so
    // a list's .gist asks it as it asks an interpreted one (objMethodStrHook).
    bool compiledMethod = false;
    // Made by Interpreter::infixCallable: the engine's own `&[op]`, so a reduce
    // may answer it as `[op]` would — unlike a user's sub of the same name,
    // which under --exe is a builtin too.
    bool engineInfix = false;
    BuiltinFn builtin;                             // set => builtin
    // Code the program wrote: interpreted, or compiled by --exe, whose body is a
    // builtin carrying the signature rtSig gave it, a block's flag or
    // placeholders, or compiledMethod. (A `*` curry is the engine's either way.)
    bool programCode() const { return !builtin || compiledMethod || params || isBlock || implicitArgs || !placeholders.empty(); }
    std::vector<std::string> placeholders;         // $^a auto-params (sorted), then $:n nameds (source order)
    // A compiled block whose body is ONE `<=>`/`cmp`/`leg` between its two
    // parameters: 1/2/3 for the operator, negative when they are named the
    // other way round (`{ $^b <=> $^a }`). Set by --exe codegen, which has the
    // syntax tree; the interpreter's sort reads the tree itself. 0 = not that.
    signed char cmpShape = 0;
    // How many placeholders are POSITIONAL. A `$:name` one is a required NAMED
    // parameter: it is in neither the arity nor the count, and no positional
    // argument binds to it — `{ $:k ~ $^a ~ $^z }` is `($a, $z, :$k!)`, 2 and 2.
    size_t placeholderPos() const {
        size_t n = 0;
        for (auto& p : placeholders) if (p.size() > 1 && p[1] != ':') n++;
        return n;
    }
    // whether the candidate set is one a cached answer can stand for (every
    // parameter nominal and positional): -1 undecided, else the decision for
    // dispatchCacheN candidates
    mutable DecidedOnce<signed char> dispatchCacheable{-1};
    mutable DecidedOnce<uint32_t> dispatchCacheN{0};
    // checkRetType's ACCEPTING shortcut for `--> T` / `--> T:D`, resolved once
    // per symbol generation: retFastKey is (generation + 1) << 7 | core << 3 |
    // 'D' bit << 2 | kind — kind 0 none (the full check), 1 a user class
    // (retFastCls), 2 Bool, 3 a core type (Interpreter::retFastCore's code;
    // code 10 is a parent type or role of plain core values, and retFastMask
    // says which kinds of plain value it takes: RetFast.cpp).
    // Only a value that plainly fits returns early; everything else, every
    // refusal included, takes the full check.
    mutable DecidedOnce<uint64_t> retFastKey{0};
    mutable DecidedOnce<ClassInfo*> retFastCls{nullptr};
    mutable DecidedOnce<uint16_t> retFastMask{0};
    bool isMultiDispatcher = false;
    bool protoDeclared = false;   // a group whose `proto` has run in order, not only been hoisted (importClashesWithLocal)
    // a NAMED routine declared without `our` (`sub f`, `my sub f`, `multi f`):
    // lexical, so not its package's symbol however it was installed —
    // `GLOBAL::<&f>:exists` is False for it (ledger O32)
    bool lexicalSub = false;
    bool isMultiCandidate = false;                  // declared `multi` — dispatch may pass it over
    bool declaredMulti = false;                     // a class's `multi method`, never flagged a candidate (that
                                                    // would cost it the plain-method paths): --profile's label
    bool isProto = false;                           // `proto` — a dispatch group header, not a candidate
    bool isProtoBody = false;                       // …and its body is more than a bare `{*}`: the proto
                                                    // RUNS around the dispatch, and the `{*}` inside it is
                                                    // where the candidates are chosen
    bool isWhateverCode = false;                    // produced by * currying (composes further)
    long long whateverArity = 0;                    // # of `*` a WhateverCode consumes (`* + *` => 2)
    const std::string* curryText = nullptr;         // …and its source text, borrowed from the AST (CurryText.cpp)
    bool isMethod = false;                          // when invoked via .() the 1st arg is the invocant
    // A plain SUB installed as a method (`.^add_method($name, &sub)`): Rakudo
    // hands such a routine the invocant as its FIRST POSITIONAL, which is why
    // generated accessors are written `sub (\obj) { … }`.
    bool subAsMethod = false;
    bool isPrivateMethod = false;                   // `method !name` — only reachable via self!name
    bool isSubmethod = false;                       // `submethod` — NOT inherited by subclasses
    bool isBlock = false;                            // a bare { } block (no `return`), not a Sub/Routine
    bool isRegexRoutine = false;                     // `my regex R {…}` / token / rule — .^name is Regex, not Sub
    bool retRw = false;                              // `is rw`/`is raw` on the routine: its result IS a container
    const struct Expr* retLiteral = nullptr;         // `--> 6`: a bare `return` still answers 6
    bool assocRight = false;                         // `is assoc<right>` — reductions fold from the right
    bool assocNon = false;                           // `is assoc<non>` — an EVAL'd chain of it is refused
    bool assocChain = false;                         // `is assoc<chain>` — a reduction tests each adjacent pair
    ~CodeInfo();
    // The fields most routines never set (CallableCold): read through cold(),
    // which answers shared defaults for a Callable without a block of its own,
    // written through coldM(), which gives it one. A copy deep-copies the block.
    struct ColdPtr {
        CallableCold* p = const_cast<CallableCold*>(&kNoCallableCold);
        bool own = false;
        ColdPtr() = default;
        ColdPtr(const ColdPtr& o);              // (defined below Value: the block holds Values)
        ColdPtr& operator=(const ColdPtr& o);
        ColdPtr(ColdPtr&& o) noexcept : p(o.p), own(o.own) { o.own = false; o.p = const_cast<CallableCold*>(&kNoCallableCold); }
        ColdPtr& operator=(ColdPtr&& o) noexcept;
        ~ColdPtr() { reset(); }
        void reset();
    } coldp;
    const CallableCold& cold() const { return *coldp.p; }
    bool hasCold() const { return coldp.own; }
    CallableCold& coldM();
    bool isStub = false;                              // body is a bare `...`/`!!!` stub (role requirement)
    bool testAssertion = false; // `is test-assertion` (see Interpreter::testAssertLine_)
    bool isCached = false;      // `is cached`: a call it has seen answers from cold().cache (Interpreter::callCached)
    bool isNodal = false;       // `is nodal` (see the hyper callable path)
    bool hiddenBt = false;      // `is hidden-from-backtrace` (btFrameHidden)
    bool usesArgs = false;                            // body references @_ / %_ (implicit slurpy signature)
    unsigned char implicitArgs = 0;                   // …which of them: 1 = @_, 2 = %_ (for .signature)
    bool isDefaultCand = false;                       // `multi … is default` — wins a dispatch tie
    bool hiddenFromUsage = false;                     // `is hidden-from-USAGE` — a MAIN candidate $*USAGE leaves out
    bool hadSig = false;                              // declared with explicit (…) — arity is enforceable
    bool isSigLiteral = false;                        // built by `:( … )` — a bare Signature, not a routine's
                                                      // (an unconstrained param is Mu there, Any on a routine)
};
extern CodeInfo kNoCodeInfo;   // Value.cpp: what a Callable with no code of its own reads

// A routine as a value: its code (CodeInfo, shared copy-on-write by every
// closure made from the same code) and what belongs to this one object — the
// scope it closed over, its `state` storage, a dispatcher's cache, the proto
// it belongs to, and roles mixed into it in place.
struct Callable {
    // The CodeInfo: never null — the shared default until something is
    // written, then a counted block (Ref's discipline, on the slab) that
    // copies of this Callable share until one of them writes.
    struct CodeInfoPtr {
        CodeInfo* p = &kNoCodeInfo;
        bool own = false;
        CodeInfoPtr() = default;
        CodeInfoPtr(const CodeInfoPtr& o) noexcept : p(o.p), own(o.own) { if (own) p->refs_.fetch_add(1, std::memory_order_relaxed); }
        CodeInfoPtr& operator=(const CodeInfoPtr& o) noexcept {
            if (p != o.p) { if (o.own) o.p->refs_.fetch_add(1, std::memory_order_relaxed); release(); p = o.p; own = o.own; }
            return *this;
        }
        CodeInfoPtr(CodeInfoPtr&& o) noexcept : p(o.p), own(o.own) { o.p = &kNoCodeInfo; o.own = false; }
        ~CodeInfoPtr() { release(); }
        void release() noexcept;
        CodeInfo& mut();
    } info;
    const CodeInfo& ci() const { return *info.p; }
    CodeInfo& ciM() { return info.mut(); }
    // a reader over bare values made this copy of its block: what it binds are
    // values, not containers (bareReaderBlocks). On the Callable, not its
    // CodeInfo, so the copy shares that.
    bool bareArgs = false;
    // whether this Callable is the CodeInfo's only holder (the cycle collector
    // can count what the code holds as this routine's own edges only then)
    bool codeExclusive() const { return info.own && info.p->refs_.load(std::memory_order_acquire) == 1; }
    const CallableCold& cold() const;
    bool hasCold() const;
    CallableCold& coldM();
    size_t placeholderPos() const;
    std::shared_ptr<Env> closure;
    // `state` storage and the flag that publishes it, held together so that a
    // COPY of a routine starts with neither. `&f.clone` is a new routine and
    // Rakudo gives it fresh `state` slots rather than the origin's — and the
    // holder is also what makes Callable copyable at all, since std::once_flag
    // is not. Copy-ASSIGNMENT stays deleted (as it already was).
    struct StateSlot {
        std::shared_ptr<Env> env;                  // persistent storage for `state` vars (across calls)
        std::once_flag init;                       // env is created exactly once (thread-safe under parallel calls)
        std::atomic<bool> firstDone{false};        // the body's FIRST phasers have run (once per clone)
        std::shared_ptr<Value> firstValue;         // …and a FIRST written last answered this, every pass's value
        StateSlot() = default;
        StateSlot(const StateSlot&) {}             // a clone starts with no state env of its own, FIRST not yet run
    };
    StateSlot state;
    // A multi dispatcher's cache: a short list of the argument shapes of
    // dispatches it could cache, each with the candidate that won it
    // (Interpreter's dispatchCacheLookup). Not copied with the Callable, freed
    // with it.
    struct DispatchCacheSlot {
        std::atomic<const void*> p{nullptr};
        DispatchCacheSlot() = default;
        DispatchCacheSlot(const DispatchCacheSlot&) {}
        DispatchCacheSlot& operator=(const DispatchCacheSlot&) { return *this; }
        ~DispatchCacheSlot();
    } dispatchCache;
    PRef<Callable> dispatcherC;         // the proto a candidate belongs to (set where a
                                                   // dispatch group is synthesized; .dispatcher reads it)
    // Roles mixed into this routine IN PLACE (`$method does R($v)`, the shape every
    // method trait_mod uses), with the values that presets gave their attributes.
    // The Callable is shared with the class's method table, so recording them here
    // is what makes the mixin visible to a later `^lookup` — boxing the routine
    // into a fresh object, as the general mixin path does, would leave the trait's
    // work somewhere nobody can reach.
    // Behind ONE lazily-allocated pointer: inline, the pair cost ~72 bytes in
    // the middle of EVERY Callable and pushed the fields every call reads onto
    // later cache lines, while only a mixin-carrying routine ever uses them
    // (REVIEW-3.7 batch 3). Copying a Callable deep-copies the holder, exactly
    // as the inline members copied.
    struct MixinInfo { std::vector<std::string> roles; std::map<std::string, Value> attrs; };
    struct MixinPtr {
        std::unique_ptr<MixinInfo> p;
        MixinPtr() = default;
        MixinPtr(const MixinPtr& o) : p(o.p ? std::make_unique<MixinInfo>(*o.p) : nullptr) {}
        MixinPtr& operator=(const MixinPtr& o) { p = o.p ? std::make_unique<MixinInfo>(*o.p) : nullptr; return *this; }
        MixinPtr(MixinPtr&&) = default;
        MixinPtr& operator=(MixinPtr&&) = default;
    };
    MixinPtr mixins;                                 // null for every routine without a mixin
    MixinInfo& mixinsRW() { if (!mixins.p) mixins.p = std::make_unique<MixinInfo>(); return *mixins.p; }
};

enum class VT : uint8_t { Nil, Any, Bool, Int, Num, Str, Array, Hash, Code, Range, Pair, Type, Whatever, Object, Rat, Regex, Match, Complex };

struct ClassInfo;
struct ObjectData;
struct Env; // defined in Interpreter.h; ClassInfo keeps its declaration scope for defaults
struct ClassDecl; // defined in Ast.h; ClassInfo keeps a program-lifetime view for roleParams
struct ClassInfo;
// the ext() of a role-group CANDIDATE's type object (see Interpreter::roleCandidates)
struct RoleCandidateRef { std::shared_ptr<ClassInfo> ci; };

// A Seq is read ONCE unless it is cached (ROAST-TRACKS-PLAN B3): a second
// iteration is X::Seq::Consumed. The state lives in a token every copy of the
// Seq shares — it hangs off the cold block, whose copies share the pointer — so
// `.elems` in a routine it was passed to caches the caller's Seq as well.
// Interpreter::seqUse is the language's side of it; the value helpers only
// ever mark an unread Seq cached (seqTouch), which can make nothing throw.
enum : unsigned char { kSeqUnread = 0, kSeqConsumed = 1, kSeqCached = 2 };
struct SeqToken : RefCounted { std::atomic<unsigned char> state{kSeqUnread}; };

// The COLD BLOCK — REPRESENTATION-PLAN phase 1, batch 2 (revised). The pointer
// census (tools/ptr-census.md) says these fields are absent on the overwhelming
// majority of live Values (25.6M of 30M destructions carried none of them), so
// they live behind ONE lazily-allocated shared block instead of inline: a plain
// Int/Str/Array Value stops carrying — and every copy stops constructing,
// copying and destroying — a Rat, a Complex, a Range, a shaped-array header and
// a type annotation it does not have. sizeof(Value) 344 → 208 → 128.
//
// The block is COPY-ON-WRITE: copying a Value shares it (one shared_ptr copy,
// where these fields used to cost ~148 inline bytes), and every write goes
// through xw(), which clones a shared block first. Reads never allocate.
// The cold block's CONTAINER fields: what an @/% container, a Seq, a typed
// container or a concurrency handle carries, and a Rat, a Range, a bignum or
// a Pair with a non-Str key never does. Its own block, shared copy-on-write
// as ValueExt itself is, so those values carry 16 bytes where they carried
// ~90 (a 1M-element list of Int-keyed Pairs, or of Rats, ~90 bytes an element).
struct ValueContExt {
    // `is default(v)` on an @/% container: the ELEMENT default. It used to ride
    // in pairVal, which the one-payload-slot design (batch 4) made impossible —
    // a container with a default carries arr/hash AND the default at once, the
    // one co-occurrence the batch-2 census never sampled. Rare, so it lives
    // here rather than costing every Value a slot.
    std::shared_ptr<Value> elemDefault;
    std::shared_ptr<void> ext;       // opaque runtime handle: Promise/Channel/Lock/Supplier state (concurrency)
    // shaped array `my @a[2;3]`: fixed dimensions (row-major). Empty/null = unshaped.
    std::shared_ptr<std::vector<long long>> shape;
    // NOT interned, unlike the tag fields that stayed inline, and it must stay
    // that way until one site moves: `IO::Path`'s `:CWD` rides in `ofType`
    // because a path value has no other use for it (Builtins.cpp), so this
    // field can hold a runtime DIRECTORY NAME rather than a type name. The
    // intern table is append-only by design, so a program walking many
    // directories would add an entry per directory and never release it.
    std::string ofType;   // parameter/element type: `Array[Int]` type object, or a typed `my Int @a`/`%h`
                          // (comma-joined for multiple params, e.g. Hash[Int,Str] -> "Int,Str")
};
inline const ValueContExt emptyValueContExt{};

// A list of an Array's own ELEMENTS — `@a.reverse`, `.rotate`, `.sort`,
// `.Seq` — and where each came from: in Rakudo such a list holds the array's
// element containers, so a write through it (`$r[0] = 9`, `.List` of it, `$r[0]++`)
// lands in the array. Here the list holds values, and this record says where
// to mirror a write: element i is `src[at(i)]`. A source whose size has
// changed since is not written (its elements may have moved). Reads read the
// list as before. The common orders are arithmetic — contiguous (`start + i`),
// reversed, rotated — so only a sort or a scattered slice keeps an index list.
struct ElemView {
    enum Kind : uint8_t { Contig, Reverse, Rotate, Explicit };
    PRef<ValueList> src;                        // null: no view
    size_t srcSize = 0;
    Kind kind = Contig;
    size_t a = 0, b = 0;                        // Contig: start; Reverse: last; Rotate: shift, size; Explicit: idx offset
    std::shared_ptr<const std::vector<uint32_t>> idx;   // Explicit
    std::string elemType;                       // the array's element type, checked on a write ("" none)
    size_t at(size_t i) const {
        switch (kind) {
            case Contig:  return a + i;
            case Reverse: return a - i;
            case Rotate:  return (i + a) % b;
            default:      return idx && i + a < idx->size() ? (*idx)[i + a] : (size_t)-1;   // (a: a lazy .skip of a growing one)
        }
    }
};

struct ValueExt : RefCounted {   // owned by Value::x_, a Ref (batch 4)
    // Non-empty for enum values: the KEY (e.g. Order: Less/Same/More). It also
    // carries a Junction's kind and a Blob's subtype.
    IStr enumName;
    IStr enumType; // the enum's TYPE name (e.g. "Order", "Color") — set on values and the type-list
    double im = 0; // imaginary part for VT::Complex (real part is Value::n)
    std::shared_ptr<BigInt> big;     // for VT::Int when value exceeds long long
    std::shared_ptr<Value> pairKey; // for Pair key when it's non-scalar (e.g. an array key: [..] => [..])
    // range
    long long rFrom = 0, rTo = 0;
    bool rExFrom = false, rExTo = false;
    // A fractional numeric range (`1.1 .. 3.1`, `-1.5 ..^ 3`) keeps its real
    // endpoints in the otherwise-unused `n`/`im` doubles; elements step by 1 from
    // `n` while <= `im`. Integer ranges leave this false and use rFrom/rTo.
    bool rNum = false;
    // A List/Array/Capture some of whose ELEMENTS are containers (Proxy-cells:
    // `\($a)`, `List.new(…, my $ = 3)`, `@b[1] := $x`) rather than values. The
    // readers that walk elements raw — every built-in method and operator —
    // see a decontainerized copy instead (Interpreter::decontList).
    bool holdsCells = false;
    // A Seq's read-once state (see SeqToken); null = not tracked. Here and not
    // among the container fields: every method that answers a Seq mints one,
    // and a block of those fields made for it alone was an allocation and a
    // release more for each `.keys`, `.words` or `.map`. (Behind the four
    // flags, where a handle fills what was padding.)
    HRef<SeqToken> seqTok;
    ElemView view;   // a list of an Array's elements (ElemView); view.src null otherwise
    std::shared_ptr<ValueContExt> cont;   // the container fields (ValueContExt), null until one is set
    const ValueContExt& cr() const { return cont ? *cont : emptyValueContExt; }
    ValueContExt& cw() {   // copy-on-write, as Value::xw() does for this block
        if (!cont) cont = makeSlabShared<ValueContExt>();   // (a Match's subject lives here: one a match)
        else if (cont.use_count() > 1) cont = makeSlabShared<ValueContExt>(*cont);
        return *cont;
    }
};
// The read path for a Value with no block: namespace scope, so access carries
// no function-local-static guard (that guard, run 256× per byteset build, was
// most of a 28% regex regression — see BENCHMARKS.md).
inline const ValueExt emptyValueExt{};

// REPRESENTATION-PLAN phase 1, batch 4: the five payload pointers (arr, hash,
// code, pairVal, obj) collapse into ONE slot. The batch-2 census says they are
// mutually exclusive on every live Value except the Match family, which
// legitimately carries positionals, nameds and .made at once — so Match gets
// this combined body behind the same slot, and the slot itself carries a KIND
// byte rather than trusting the type tag (a handful of sites convert a Value
// in place, tag first, payload after; a self-describing slot keeps that legal).
//
// The fields stay shared_ptrs INSIDE the body — not by-value — because the
// interpreter aliases a Match's capture list into plain Array Values
// (`$m.list`) and replaces one copy's pointer without touching another's.
// Pointer-in-body keeps both behaviours exactly as they were when the three
// were separate members.
struct MatchData {
    PRef<ValueList> pos;  // positional captures ($0, $1, …)
    PRef<ValueMap> named; // named captures ($<x>)
    PRef<Value> made;     // .made / .ast (was parked in pairVal)
    // A grammar CURSOR: the `self` a `<.method>` subrule call hands its method
    // (Interpreter.h's GrammarCursor). Null on every ordinary Match.
    std::shared_ptr<void> cursor;
    std::shared_ptr<Value> actions;  // the :actions a grammar parse ran with (`.actions`)
    // The grammar a parse ran: its result, and every match in it, is an object
    // of that grammar — `.^name`, `~~ G`, and G's own methods (#153). Empty on
    // every ordinary Match.
    std::string grammar;
    // A FAILED match, as a failed `.subparse` answers (rakudo#1243): false, and
    // `#<failed match>` as its gist. Rakudo's has a pos (`.to`) of -3, before its `.from`.
    bool failed = false;
    // `Match!cursor_init`'s cursor, which has matched nothing yet: its .from
    // (-1: a search starts at .pos, else a match is tried there) and .pos count
    // CHARACTERS, as a failed match's .from does
    bool fresh = false;
    std::shared_ptr<Value> rx;       // the regex a cursor was called with: CURSOR_MORE goes on with it
    // A LAZY match (a grammar parse without actions, by the compiled matcher):
    // pos and named are not built yet, and matchForce builds this one level
    // of them when either is first asked for. Every reader goes through
    // Value::arr()/hash() and their siblings, which force. `pending` is the
    // only part read outside matchForce's lock.
    struct LazyFlag {
        std::atomic<bool> v{false};
        LazyFlag() = default;
        LazyFlag(const LazyFlag& o) : v(o.v.load(std::memory_order_acquire)) {}
        LazyFlag& operator=(const LazyFlag& o) { v.store(o.v.load(std::memory_order_acquire), std::memory_order_release); return *this; }
    } pending;
    std::shared_ptr<void> lazyCtx;   // the parse's tree and subject
    const void* lazyNode = nullptr;  // this match's node in that tree
};
void matchForce(MatchData& m);       // InterpreterRegex.cpp
inline MatchData* matchForced(MatchData* m) {
    if (m->pending.v.load(std::memory_order_acquire)) [[unlikely]] matchForce(*m);
    return m;
}

// What the payload slot holds. Distinct from VT on purpose — see MatchData.
// Cell: the slot is a SHARED CONTAINER (ROAST-TRACKS-PLAN track A). A variable
// that a second name was bound to (`:=`, an `is rw`/`is raw`/`\x` parameter, a
// `for $x -> $v is rw`) holds its Value behind a shared_ptr, and every name
// bound to it holds the same pointer. Only an Env's storage holds one:
// Env::find/local and padPtr hand out the Value inside, so a cell is never read
// as a value of its own. (Array and hash ELEMENTS bound to a container still
// hold a Proxy over such a shared Value — the form their readers deproxy.)
enum class PK : uint8_t { None, List, Hash, Code, PairV, Obj, Match, Cell, Packed, Rat };
struct PackedArr;   // a native int/num array's elements as machine words (PACKED-ARRAY-PLAN)
// PK::Rat: a Rat's numerator and denominator (normalized, den > 0, or Rat.new's
// ±1/0 and 0/0), shared by every copy of the Value and changed in place only by
// its sole holder (Value::ratBodyUnique). A FatRat is the body's kPayFatRat flag.
// It was two shared BigInts in the 200-byte cold block, three allocations and
// ~336 bytes a Rat; this is one slab block of 80.
struct RatBody {
    BigInt num, den;
    RatBody(BigInt n, BigInt d) : num(std::move(n)), den(std::move(d)) {}
    RatBody(const RatBody&) = default;
};

#ifdef RAKUPP_IN_AUDIT
// VALUE32-PLAN design A, batch 1: may `i` and `n` share one slot? This build
// answers it. The two stay SEPARATE (behaviour is unchanged), each write
// records which of them was written last, and a read of the OTHER one logs its
// caller when the shared slot would have answered different bits from the ones
// actually stored — exactly the reads a union would change. Compiled out of
// every normal build; see tools/in-audit.md.
void inAuditHit(void* caller, void* writer, int which);   // Value.cpp: counted, dumped at exit
struct InAuditN;
struct InAuditI {
    long long v = 0; unsigned char last = 0;   // last: 1 = i written last, 2 = n
    void* wr = nullptr;                        // …and who wrote it
    inline InAuditN& sib();
    [[gnu::noinline]] long long get() const;
    [[gnu::noinline]] void put(long long x);
    operator long long() const { return get(); }
    InAuditI& operator=(long long x) { put(x); return *this; }
    InAuditI& operator=(const InAuditI& o) = default;
    InAuditI& operator+=(long long x) { put(get() + x); return *this; }
    InAuditI& operator-=(long long x) { put(get() - x); return *this; }
    InAuditI& operator*=(long long x) { put(get() * x); return *this; }
    InAuditI& operator/=(long long x) { put(get() / x); return *this; }
    InAuditI& operator%=(long long x) { put(get() % x); return *this; }
    InAuditI& operator&=(long long x) { put(get() & x); return *this; }
    InAuditI& operator|=(long long x) { put(get() | x); return *this; }
    InAuditI& operator^=(long long x) { put(get() ^ x); return *this; }
    InAuditI& operator<<=(long long x) { put(get() << x); return *this; }
    InAuditI& operator>>=(long long x) { put(get() >> x); return *this; }
    InAuditI& operator++() { put(get() + 1); return *this; }
    InAuditI& operator--() { put(get() - 1); return *this; }
    long long operator++(int) { long long o = get(); put(o + 1); return o; }
    long long operator--(int) { long long o = get(); put(o - 1); return o; }
};
struct InAuditN {
    double v = 0; unsigned char last = 0;
    void* wr = nullptr;
    inline InAuditI& sib();
    [[gnu::noinline]] double get() const;
    [[gnu::noinline]] void put(double x);
    operator double() const { return get(); }
    InAuditN& operator=(double x) { put(x); return *this; }
    InAuditN& operator=(const InAuditN& o) = default;
    InAuditN& operator+=(double x) { put(get() + x); return *this; }
    InAuditN& operator-=(double x) { put(get() - x); return *this; }
    InAuditN& operator*=(double x) { put(get() * x); return *this; }
    InAuditN& operator/=(double x) { put(get() / x); return *this; }
    InAuditN& operator++() { put(get() + 1); return *this; }
    InAuditN& operator--() { put(get() - 1); return *this; }
    double operator++(int) { double o = get(); put(o + 1); return o; }
    double operator--(int) { double o = get(); put(o - 1); return o; }
};
// the pair sits together, i then n, so each finds the other by address
struct InAuditPair { InAuditI i; InAuditN n; };
inline InAuditN& InAuditI::sib() { return reinterpret_cast<InAuditPair*>(this)->n; }
inline InAuditI& InAuditN::sib() {
    return reinterpret_cast<InAuditPair*>(reinterpret_cast<char*>(this) - offsetof(InAuditPair, n))->i;
}
#endif

struct Value {
#ifdef RAKUPP_IN_AUDIT
    InAuditI i;
    InAuditN n;
#else
    // ONE word for the two: an Int's `i` and a Num's `n` (a Complex's real
    // part, a fractional Range's endpoint) are never both live on one Value
    // (VALUE32-PLAN design A, batch 1; the RAKUPP_IN_AUDIT build above is
    // how that was checked). Writing one replaces the other, so nothing may
    // "clear" the inactive one after setting the live one.
    union {
        long long i = 0;
        double n;
    };
#endif
    CowStr s; // also holds type name for VT::Type, key for VT::Pair
    // "" normal Hash; else "Set"/"Bag"/"Mix"/"SetHash"/... — a secondary type
    // tag drawn from a closed vocabulary, so it is INTERNED (IStr.h): 4 bytes
    // and a trivial copy, where a std::string was 24 bytes with a constructor
    // and a destructor run on every Value copy.
    IStr hashKind;
    // enumName and enumType live in the cold block (ValueExt): an enum value,
    // a Junction and a Blob subtype carry them, and nothing else does. Read
    // them with enumName()/enumType(), set them with setEnumName()/setEnumType().
    // The tag and every one-byte flag sit TOGETHER so they pack into two
    // 8-byte words instead of scattering padding through the struct (t+b
    // alone at the front of the old layout cost 8 bytes of pure padding).
    VT t = VT::Any;
    PK pk_ = PK::None;    // what the payload slot p_ holds (see MatchData above)
    bool b : 1;
    bool isList : 1;  // VT::Array that is a List/Seq (gists with parens)
    bool itemized : 1; // $[...] / $(...): a single scalar item that does NOT flatten in list context
    bool objKeyed : 1; // hash declared with a key shape (`has %!h{Mu:U}`): type-object
                           // subscript keys stay distinct ("(Name)") instead of "" like a plain hash
    bool readonly : 1; // a readonly-bound parameter ($x with no `is rw`/`is copy`) — s/// dies on it
    // …and WHY it is readonly, because Rakudo words the two refusals
    // differently: a readonly CONTAINER is "Cannot assign to a readonly
    // variable or a value", while a raw binding to something that has no
    // container at all — the `$_` of `for 1..3` — is "Cannot assign to an
    // immutable value". Only read alongside `readonly`, which is always set
    // with it, so every existing check still fires; it picks the message.
    bool immutableBind : 1;
    // A PAIR whose value is not a container: `a => 1` binds a VALUE, `a => $x`
    // binds $x's container, and only the second can be written through
    // (`$p.value = 5`). Sheet HM-18. It sits HERE rather than in the cold block
    // because a pair literal is the common case and the flag is set on almost
    // every one — a cold-block write would allocate for each, which measured
    // +4.5% on the object benchmark (two named arguments per construction).
    bool pairValRO : 1;
    bool namedArg : 1; // a VT::Pair passed as a NAMED arg (written syntactically as k=>v / :k(v) at the callsite). A value pair defaults positional.
    bool natSigned : 1;
    bool natFloat : 1; // native float container (num32): truncates to float32 on assignment
    // A PAIR whose key is a plain Int holds it HERE, in `i` (a Pair has no
    // other use for the word), instead of in the cold block's pairKey: the
    // commonest key that is not a Str — `.pairs`, `.kv`, `$_ => …` over a
    // range — cost a ValueExt and a make_shared<Value> each (SPEED-BACKLOG
    // 10). Read a Pair's key through hasPairKey()/pairKeyV()/nonStrKey() and
    // set it through setPairKey(); pairKeyRaw() does not see an inline one.
    bool keyInt : 1;
    // An ARRAY SLOT nobody wrote: a hole (`my @a; @a[2] = 1` leaves two, `:delete`
    // leaves one). It is a property of the SLOT, kept on the undefined Any that
    // fills it, and no value has it: an undefined value that is stored (`@a[0] =
    // $u`, `@a.push: %h<missing>`) is an element that is there. Made by
    // Value::hole(), asked by isHole(); a whole-Value store over the slot clears
    // it, being a copy of a value that does not have it. Read it nowhere else.
    bool unset_ : 1;
    bool isHole() const { return t == VT::Any && unset_; }
    // Native int width (uint8/int16/…), 0 = not native; wraps on assignment.
    // Held in BYTES (it is only ever 0/8/16/32/64 bits), so it is 4 bits and
    // the flags with it are two bytes: read natBits(), write setNatBits().
    unsigned natBytes_ : 4;
    int natBits() const { return (int)natBytes_ * 8; }
    void setNatBits(int bits) { natBytes_ = (unsigned)bits >> 3; }
    // The tag block (VALUE32-PLAN design A, batch 3): `t` and `pk_` stay
    // whole bytes, then the ten flags and `natBits` as bit-fields — 5 bytes
    // where they took 16. `pk_` as a 3-bit field cost the method kernels
    // 3-4% (every payload accessor tests it); as a byte the batch measured
    // −1.5% mean. A 64-byte layout has 32 bits here, so `natBits` (only
    // ever 0/8/16/32/64) would become a 3-bit code then. (It became a 4-bit
    // byte count, above; with it the tag block is 4 bytes, the other half
    // of `hashKind`'s word.)
#ifdef RAKUPP_PTR_CENSUS
    // The census that sized the cold block; see tools/ptr-census.md. Compiled
    // out of every normal build.
    ~Value();
    unsigned ptrMask() const {
        return (arr() ? 1u : 0) | (hash() ? 2u : 0) | (code() ? 4u : 0) | (pairVal() ? 8u : 0) |
               (pairKeyRaw() ? 16u : 0) | (obj() ? 32u : 0) | (ext() ? 64u : 0) | (big() ? 128u : 0) |
               (ratN() ? 256u : 0) | (ratD() ? 512u : 0) | (shape() ? 1024u : 0);
    }
#endif
    PayRef p_;                       // THE payload slot; pk_ says what it holds (a 4-byte handle: BodyPool.h)
    HRef<ValueExt> x_;                // the cold block above; null on almost every Value

    // The SAME value, field for field: the same payload and cold block by
    // pointer, the same scalar word, string, tags and flags. Not equality
    // (two equal strings in two bodies differ here): it answers "would copying
    // `o` over this change anything?", so a write-back can be skipped when it
    // would only store what the slot already holds. A false "differs" just
    // writes, as before.
    bool sameRep(const Value& o) const {
        return t == o.t && pk_ == o.pk_ && p_.get() == o.p_.get() && x_.get() == o.x_.get() &&
               i == o.i && s.sameRep(o.s) && hashKind == o.hashKind &&
               b == o.b && isList == o.isList && itemized == o.itemized &&
               objKeyed == o.objKeyed && readonly == o.readonly && immutableBind == o.immutableBind &&
               pairValRO == o.pairValRO && namedArg == o.namedArg && natSigned == o.natSigned && keyInt == o.keyInt && unset_ == o.unset_ &&
               natFloat == o.natFloat && natBytes_ == o.natBytes_;
    }

    // Payload access. Readers return RAW pointers (null when the slot holds a
    // different kind), so `if (v.arr())` and `v.arr()->size()` read exactly as
    // the old members did. On a Match, arr()/hash()/pairVal() resolve into the
    // combined body — positionals, nameds, .made — which is what the three
    // members held on a Match before the slot existed.
    // The object in the slot's body, as kind T — the caller has checked pk_.
    template <class T> T* pv() const {
        return BodyOf<T>::obj(static_cast<typename BodyOf<T>::type*>(p_.raw()));
    }
    MatchData* md() const { return pk_ == PK::Match ? pv<MatchData>() : nullptr; }
    ValueList* arr() const {
        if (pk_ == PK::List) return pv<ValueList>();
        if (pk_ == PK::Match) return matchForced(pv<MatchData>())->pos.get();
        if (pk_ == PK::Packed) return packedUnpack();
        return nullptr;
    }
    // PACKED-ARRAY-PLAN: a packed payload answers arr() by unpacking itself
    // once, inside the shared body, so every holder sees the same Values from
    // then on. packedLive() is true while it is still packed — what the fast
    // paths that read the words directly ask first.
    ValueList* packedUnpack() const;
    PRef<ValueList> packedUnpackS() const;
    PackedArr* packed() const;   // the body, live or not; null unless pk_ == PK::Packed
    bool packedLive() const;
    // No words behind this Array that a plain Array would not have: true of
    // every other payload, and of an untyped Array that packed itself and has
    // unpacked since, which is the Array it would have been (a native one
    // keeps its own rules). What the plain-Array lanes ask.
    bool noWords() const;
    // …and this holder of such an Array takes the list itself, where the body
    // answered with it: the same ValueList, so no other holder can tell.
    // Only where no other thread can be reading this Value.
    void packedSettle();
    [[gnu::always_inline]] ValueMap* hash() const {   // (lvalue() is past the size at which a compiler inlines by itself)
        if (pk_ == PK::Hash) return pv<ValueMap>();
        return pk_ == PK::Match ? matchHash() : nullptr;
    }
    [[gnu::noinline]] ValueMap* matchHash() const { return matchForced(pv<MatchData>())->named.get(); }
    Callable* code() const { return pk_ == PK::Code ? pv<Callable>() : nullptr; }
    ObjectData* obj() const { return pk_ == PK::Obj ? pv<ObjectData>() : nullptr; }
    Value* pairVal() const {
        if (pk_ == PK::PairV) return pv<Value>();
        if (pk_ == PK::Match) return pv<MatchData>()->made.get();
        return nullptr;
    }
    // Ownership readers — the shared_ptr itself, for sites that alias a payload
    // into another Value. On a Match these hand out the body's own pointers, so
    // sharing semantics are identical to the old separate members.
    PRef<ValueList> arrS() const {
        if (pk_ == PK::List) return PRef<ValueList>::fromSlot(p_);
        if (pk_ == PK::Match) return matchForced(pv<MatchData>())->pos;
        if (pk_ == PK::Packed) return packedUnpackS();
        return nullptr;
    }
    PRef<ValueMap> hashS() const {
        if (pk_ == PK::Hash) return PRef<ValueMap>::fromSlot(p_);
        if (pk_ == PK::Match) return matchForced(pv<MatchData>())->named;
        return nullptr;
    }
    PRef<Callable> codeS() const {
        return pk_ == PK::Code ? PRef<Callable>::fromSlot(p_) : nullptr;
    }
    PRef<ObjectData> objS() const {
        return pk_ == PK::Obj ? PRef<ObjectData>::fromSlot(p_) : nullptr;
    }
    PRef<Value> pairValS() const {
        if (pk_ == PK::PairV) return PRef<Value>::fromSlot(p_);
        if (pk_ == PK::Match) return pv<MatchData>()->made;
        return nullptr;
    }
    // Writers. Setting a payload REPLACES whatever kind the slot held — which
    // is what the in-place conversion sites (`lv->t = VT::Hash; lv->setHash(…)`)
    // always meant, and the census licenses everywhere else. On a Match the
    // write lands INSIDE the body (a Match keeps its other parts), through a
    // clone when the body is shared — replacing one copy's pointer never
    // touched another copy's before, and must not now.
    MatchData& mdW() {
        if (p_.use_count() > 1) p_ = makePayload<MatchData>(*matchForced(pv<MatchData>())).slot();
        return *pv<MatchData>();
    }
    void setArr(PRef<ValueList> x) {
        if (pk_ == PK::Match) { matchForced(pv<MatchData>()); mdW().pos = std::move(x); return; }
        p_ = x.slot(); pk_ = p_ ? PK::List : PK::None;
    }
    void setHash(PRef<ValueMap> x) {
        if (pk_ == PK::Match) { matchForced(pv<MatchData>()); mdW().named = std::move(x); return; }
        p_ = x.slot(); pk_ = p_ ? PK::Hash : PK::None;
    }
    void setCode(const PRef<Callable>& x) { p_ = x.slot(); pk_ = p_ ? PK::Code : PK::None; }
    void setObj(const PRef<ObjectData>& x) { p_ = x.slot(); pk_ = p_ ? PK::Obj : PK::None; }
    void setPairVal(PRef<Value> x) {
        if (pk_ == PK::Match) { mdW().made = std::move(x); return; }
        p_ = x.slot(); pk_ = p_ ? PK::PairV : PK::None;
    }
    void setMatch(const PRef<MatchData>& x) { p_ = x.slot(); pk_ = p_ ? PK::Match : PK::None; }
    // Is this a Match with no captures that nobody else holds and nobody asked
    // anything of? Then the next match may have its blocks (RegexPlan.cpp).
    bool isSpentSpan() const {
        if (t != VT::Match || pk_ != PK::Match || p_.use_count() != 1 || !x_ || x_.use_count() != 1) return false;
        const MatchData& m = *pv<MatchData>();
        if (!m.pending.v.load(std::memory_order_acquire) || m.lazyNode || m.lazyCtx || m.pos || m.named || m.made ||
            m.cursor || m.actions || m.failed || !m.grammar.empty()) return false;
        const ValueExt& x = *x_;
        return x.cont && x.cont.use_count() == 1 && x.cont->ext && !x.cont->elemDefault && !x.cont->shape &&
               x.cont->ofType.empty() && x.enumName.empty() && x.enumType.empty() && !x.big && !x.pairKey &&
               !x.seqTok && !x.holdsCells && !x.view.src;
    }
    // …its blocks, in a fresh Value (this one is left empty).
    Value takeSpan() {
        Value v; v.t = VT::Match; v.pk_ = PK::Match;
        v.p_ = std::move(p_); v.x_ = std::move(x_);
        pk_ = PK::None; t = VT::Nil;
        return v;
    }
    void clearPayload() { p_.reset(); pk_ = PK::None; }
    void setPacked(const PRef<PackedArr>& x) { p_ = x.slot(); pk_ = p_ ? PK::Packed : PK::None; }
    // A shared container (PK::Cell above). The holder itself is inert: the
    // Value every bound name reads and writes is the one it points to.
    bool isCell() const { return pk_ == PK::Cell; }
    bool holdsContainers() const { return x_ && x_->holdsCells; }
    const ElemView* elemView() const { return x_ && x_->view.src ? &x_->view : nullptr; }
    void markHoldsContainers() { xw().holdsCells = true; }
    // A PAIR whose value slot IS a live container someone else holds too — a
    // hash entry (hashEntryPair) or a variable's cell (`$k => $v`) — so writing
    // `.value` through a Pair that is not itself in a variable still lands
    // somewhere. `b` is otherwise unused on a Pair; this is its only meaning.
    bool pairLive() const { return t == VT::Pair && b; }
    void setPairLive() { b = true; }
    PRef<Value> cellS() const {
        return pk_ == PK::Cell ? PRef<Value>::fromSlot(p_) : nullptr;
    }
    static Value cellHolder(const PRef<Value>& c) {
        Value v; v.p_ = c.slot(); v.pk_ = PK::Cell; return v;
    }
    // The container a storage slot stands for: the cell's Value, or the slot.
    // (a cell with NO target is a hole — moduleRoot_'s, see hideProgramOperator —
    // and stands for nothing: a lookup that reaches one finds no such name)
    Value* deref() { return pk_ == PK::Cell ? (p_ ? pv<Value>() : nullptr) : this; }
    const Value* deref() const { return pk_ == PK::Cell ? (p_ ? pv<Value>() : nullptr) : this; }
    // Promote this storage slot to a cell (a no-op when it already is one) and
    // hand back the shared pointer, for a second name to hold.
    PRef<Value> promoteToCell() {
        if (pk_ == PK::Cell) return PRef<Value>::fromSlot(p_);
        auto c = makePayload<Value>(std::move(*this));
        *this = cellHolder(c);
        return c;
    }
    // The buffer-steal optimisation asks "am I the only owner?" — that is the
    // SLOT's count (for a List they share one control block, so the number is
    // the same one the old `arr.use_count()` gave).
    bool payloadUnique() const { return p_.use_count() == 1; }

    // Cold-block access. Reads go through xr() and NEVER allocate; writes go
    // through xw(), which materializes the block and — because copies share
    // it — clones one that another Value can still see. use_count is an
    // atomic read; the clone path runs only on write-after-copy, which the
    // census says is rare.
    const ValueExt& xr() const { return x_ ? *x_ : emptyValueExt; }
    IStr enumName() const { return x_ ? x_->enumName : IStr(); }
    IStr enumType() const { return x_ ? x_->enumType : IStr(); }
    // A set that changes nothing does not allocate or unshare the block.
    template <class T> void setEnumName(T&& v) {
        IStr n; n = std::forward<T>(v);
        if (!(n == enumName())) xw().enumName = n;
    }
    template <class T> void setEnumType(T&& v) {
        IStr n; n = std::forward<T>(v);
        if (!(n == enumType())) xw().enumType = n;
    }
    ValueExt& xw() {
        if (!x_) x_ = makeHRef<ValueExt>();
        else if (x_.use_count() > 1) x_ = makeHRef<ValueExt>(*x_);
        return *x_;
    }
    double im() const { return xr().im; }
    const std::shared_ptr<BigInt>& big() const { return xr().big; }
    // a Rat's parts (PK::Rat), null for anything else
    const RatBody* ratBody() const;
    const BigInt* ratN() const { const RatBody* r = ratBody(); return r ? &r->num : nullptr; }
    const BigInt* ratD() const { const RatBody* r = ratBody(); return r ? &r->den : nullptr; }
    // The cold block's key slot: a Pair's key when it is neither the Str in
    // `s` nor a plain Int held inline (keyInt), and a hash slot's element
    // (elemKey, below).
    const std::shared_ptr<Value>& pairKeyRaw() const { return xr().pairKey; }
    // …and a Pair's key, whatever form it takes: whether it is something other
    // than the Str in `s`, the key as a Value, and (when hasPairKey()) the
    // non-Str key itself
    bool hasPairKey() const { return (keyInt && t == VT::Pair) || xr().pairKey; }
    Value pairKeyV() const;
    Value nonStrKey() const;
    // the key as an object to share (an inline Int is made into one)
    std::shared_ptr<Value> pairKeyShared() const;
    // set a Pair's key that is not a Str: a plain Int inline, anything else in
    // the cold block
    void setPairKey(Value k);
    // The ELEMENT a hash slot remembers on its stored value (a QuantHash's
    // original element, an object hash's key object). A stored PAIR's pairKey
    // is that Pair's own key, never the slot's: `%h<a> = 1 => 2` must list as
    // `a`, and it listed as `1`.
    const std::shared_ptr<Value>& elemKey() const {
        static const std::shared_ptr<Value> none;
        return t == VT::Pair ? none : xr().pairKey;
    }
    const std::shared_ptr<Value>& elemDefault() const { return xr().cr().elemDefault; }
    const std::shared_ptr<void>& ext() const { return xr().cr().ext; }
    const std::shared_ptr<std::vector<long long>>& shape() const { return xr().cr().shape; }
    long long rFrom() const { return xr().rFrom; }
    long long rTo() const { return xr().rTo; }
    const std::string& ofType() const { return xr().cr().ofType; }
    bool rExFrom() const { return xr().rExFrom; }
    bool rExTo() const { return xr().rExTo; }
    bool rNum() const { return xr().rNum; }
    bool fatRat() const {
        return pk_ == PK::Rat && (p_.get()->pflags_.load(std::memory_order_relaxed) & kPayFatRat);
    }

    double& imM() { return xw().im; }
    std::shared_ptr<BigInt>& bigM() { return xw().big; }
    // A Rat's body made from its parts, as given (the caller normalized them),
    // or shared with another Rat; the body to write when this Value is its sole
    // holder (null otherwise); and the FatRat flag, the body copied first when
    // another Value shares it
    void setRatParts(BigInt n, BigInt d);
    void setRatBody(const PRef<RatBody>& b) { p_ = b.slot(); pk_ = p_ ? PK::Rat : PK::None; }
    PRef<RatBody> ratBodyRef() const;
    RatBody* ratBodyUnique();
    void setFatRat(bool f);
    std::shared_ptr<Value>& pairKeyRawM() { keyInt = false; return xw().pairKey; }
    std::shared_ptr<Value>& elemDefaultM() { return xw().cw().elemDefault; }
    std::shared_ptr<void>& extM() { return xw().cw().ext; }
    // A Seq's read-once token (SeqToken), when it has one
    SeqToken* seqTok() const { return x_ ? x_->seqTok.get() : nullptr; }
    void setSeqTok(HRef<SeqToken> t) { if (t || seqTok()) xw().seqTok = std::move(t); }
    // A value helper READ this Seq (its truth, its string, its size): an unread
    // one is cached from here on, as Rakudo's `.Bool`/`.Str`/`.elems` cache it
    void seqTouch() const {
        if (!x_ || !x_->seqTok) return;
        unsigned char u = kSeqUnread;
        x_->seqTok->state.compare_exchange_strong(u, kSeqCached);
    }
    std::shared_ptr<std::vector<long long>>& shapeM() { return xw().cw().shape; }
    long long& rFromM() { return xw().rFrom; }
    long long& rToM() { return xw().rTo; }
    std::string& ofTypeM() { return xw().cw().ofType; }
    bool& rExFromM() { return xw().rExFrom; }
    bool& rExToM() { return xw().rExTo; }
    bool& rNumM() { return xw().rNum; }


    // The bit-fields are set here rather than with `= false` at their
    // declarations: a default member initializer on a bit-field is C++20,
    // and MSVC refuses it under /std:c++17 (clang and gcc accept it).
    Value() : t(VT::Any), b(false), isList(false), itemized(false), objKeyed(false),
              readonly(false), immutableBind(false), pairValRO(false), namedArg(false),
              natSigned(false), natFloat(false), keyInt(false), unset_(false), natBytes_(0) {}

    static Value nil() { Value v; v.t = VT::Nil; return v; }
    static Value any() { Value v; v.t = VT::Any; return v; }
    static Value hole() { Value v; v.t = VT::Any; v.unset_ = true; return v; }   // (see unset_)
    static Value boolean(bool x) { Value v; v.t = VT::Bool; v.b = x; return v; }
    static Value integer(long long x) { Value v; v.t = VT::Int; v.i = x; return v; }
    static Value bigint(const BigInt& b) {
        Value v; v.t = VT::Int;
        if (b.fitsLL()) v.i = b.toLL();
        else v.bigM() = std::make_shared<BigInt>(b);
        return v;
    }
    // Same, for a temporary. Every arithmetic site builds its result BigInt and
    // then hands it straight here, so the const& form copied the whole magnitude
    // one more time on the way in — O(limbs) per operation, which on a running
    // product (`$f *= $_`) is the same order as the multiply itself.
    static Value bigint(BigInt&& b) {
        Value v; v.t = VT::Int;
        if (b.fitsLL()) v.i = b.toLL();
        else v.bigM() = std::make_shared<BigInt>(std::move(b));
        return v;
    }
    static Value rat(BigInt n, BigInt d) {
        if (d.sign == 0) return ratZ(std::move(n), std::move(d)); // zero denominator: ±1/0 or 0/0, not 1/1
        Value v; v.t = VT::Rat;
        if (d.sign < 0) { n = -n; d = -d; }
        BigInt g = BigInt::gcd(n, d);
        if (!g.isZero()) { BigInt q, r; BigInt::divmod(n, g, q, r); n = q; BigInt::divmod(d, g, q, r); d = q; }
        v.setRatParts(std::move(n), std::move(d));
        return v;
    }
    // Rat.new semantics: like rat() but a zero denominator is preserved
    // (normalized to ±1/0; 0/0 stays 0/0). Str/Num of such a Rat throws.
    static Value ratZ(BigInt n, BigInt d) {
        if (!d.isZero()) return rat(std::move(n), std::move(d));
        Value v; v.t = VT::Rat;
        if (n.sign > 0) n = BigInt(1);
        else if (n.sign < 0) n = BigInt(-1);
        v.setRatParts(std::move(n), BigInt(0));
        return v;
    }
    BigInt toBig() const {
        if (t == VT::Int) return big() ? *big() : BigInt(i);
        if (t == VT::Bool) return BigInt(b ? 1 : 0);
        // a Num past ±2**63 is exact here (toInt saturates — right for indices,
        // wrong for the exact tower: `1e19.Rat` answered 1)
        if (t == VT::Num && std::isfinite(n) && (n >= 9223372036854775807.0 || n <= -9223372036854775808.0)) {
            char buf[400]; std::snprintf(buf, sizeof buf, "%.0f", std::trunc(n));
            return BigInt::fromString(buf);
        }
        return BigInt((long long)toInt());
    }
    // toBig() WITHOUT the copy for the case that actually matters: an Int that
    // already holds a BigInt hands back a reference to it. Anything else is
    // materialized into the caller's `tmp` (a machine word, so building it is
    // O(1)) and that is what the reference names. The caller must keep `tmp`
    // alive as long as it uses the result — hence the scratch-parameter shape
    // rather than a returned optional.
    const BigInt& toBigRef(BigInt& tmp) const {
        if (t == VT::Int && big()) return *big();
        tmp = toBig();
        return tmp;
    }
    static Value number(double x) { Value v; v.t = VT::Num; v.n = x; return v; }
    static Value complex(double re, double imag) { Value v; v.t = VT::Complex; v.n = re; v.imM() = imag; return v; }
    static Value str(std::string&& x) { Value v; v.t = VT::Str; v.s = std::move(x); return v; }
    static Value str(std::string_view x) { Value v; v.t = VT::Str; v.s = x; return v; }
    static Value str(const std::string& x) { return str(std::string_view(x)); }
    // (a copy of the text, not a share of its body: a Buf's body is written in place)
    static Value str(const CowStr& x) { return str(x.str()); }
    static Value str(const char* x) { return str(std::string_view(x)); }
    static Value array() { Value v; v.t = VT::Array; v.setArr(makePayload<ValueList>()); return v; }
    static Value array(ValueList items) { Value v; v.t = VT::Array; v.setArr(makePayload<ValueList>(std::move(items))); return v; }
    // a List/Seq: same storage as Array but gists with (..) instead of [..]
    static Value list(ValueList items) { Value v = array(std::move(items)); v.isList = true; return v; }
    // a Seq: a List whose `s` carries the Seq tag, so `.raku` renders `(…).Seq`
    // and `.^name` answers Seq. The list-building operators (Z, X, zip, cross,
    // roundrobin, flat, rotate, reverse, xx …) all answer one in Rakudo.
    static Value seq(ValueList items) { Value v = list(std::move(items)); v.s = "Seq"; return v; }
    static Value seq() { return seq(ValueList{}); }
    // Wrap a C++ callable as a Raku Code value (used by native codegen for closures / WhateverCode).
    static Value closure(std::function<Value(ValueList&)> fn) {
        Value v; v.t = VT::Code;
        auto c = makePayload<Callable>();
        c->ciM().builtin = [fn](Interpreter&, ValueList& a) -> Value { return fn(a); };
        v.setCode(std::move(c));
        return v;
    }
    static Value makeHash(); // defined below ValueHash.h's include — the payload type must be complete
    static Value typeObj(std::string&& name) { Value v; v.t = VT::Type; v.s = std::move(name); return v; }
    static Value typeObj(std::string_view name) { Value v; v.t = VT::Type; v.s = name; return v; }
    static Value typeObj(const std::string& name) { return typeObj(std::string_view(name)); }
    static Value typeObj(const CowStr& name) { return typeObj(name.str()); }
    static Value typeObj(const char* name) { return typeObj(std::string_view(name)); }
    static Value whatever() { Value v; v.t = VT::Whatever; return v; }
    static Value object(PRef<ObjectData> o) { Value v; v.t = VT::Object; v.setObj(std::move(o)); return v; }
    static Value enumVal(std::string_view name, long long val) { Value v; v.t = VT::Int; v.i = val; v.setEnumName(name); return v; }
    // …and the same member carrying its enum's TYPE name, which is what makes
    // `.WHAT.^name` answer `Color` rather than `Int` and what the MAIN
    // command-line reader tests a looked-up name with.
    static Value enumVal(std::string_view name, long long val, const std::string& type) {
        Value v = enumVal(name, val); v.setEnumType(type); return v;
    }
    // Order::Less/Same/More — the result of cmp/<=>/leg/unicmp/coll. Tagged with
    // its enum TYPE so `.WHAT.^name` is `Order`, not `Int` (Rakudo parity).
    // Built once: each spelling interns two names, and a sort asks this per compare.
    static Value orderVal(long long c) {
        static const Value less = orderMember("Less", -1), same = orderMember("Same", 0),
                           more = orderMember("More", 1);
        return c < 0 ? less : c > 0 ? more : same;
    }
    static Value orderMember(const char* name, long long c) {
        Value v = enumVal(name, c);
        v.setEnumType("Order");
        return v;
    }
    static Value regex(std::string pat, std::string flags = "") {
        Value v; v.t = VT::Regex; v.s = std::move(pat); v.hashKind = std::move(flags); return v;
    }
    static Value matchVal(std::string text, long from = 0, long to = 0); // defined below ValueHash.h's include
    // Writers use these so the containers stay valid even if matchVal is ever made lazy;
    // with eager allocation above they simply return the existing container.
    ValueList& arrRef() {
        if (ValueList* a = arr()) return *a;
        auto sp = makePayload<ValueList>();
        ValueList& r = *sp;
        setArr(std::move(sp));
        return r;
    }
    ValueMap& hashRef(); // defined below ValueHash.h's include
    static Value pair(std::string key, Value val) {
        Value v; v.t = VT::Pair; v.s = std::move(key);
        v.setPairVal(makePayload<Value>(std::move(val))); return v;
    }
    static Value range(long long from, long long to, bool exFrom, bool exTo) {
        Value v; v.t = VT::Range;
        ValueExt& x = v.xw();
        x.rFrom = from; x.rTo = to; x.rExFrom = exFrom; x.rExTo = exTo;
        return v;
    }

    bool isNumeric() const { return t == VT::Int || t == VT::Num || t == VT::Bool || t == VT::Rat; }

    bool truthy() const;
    long long toInt() const;
    double toNum() const;
    // an allomorph (IntStr/RatStr/NumStr/ComplexStr): a numeric value tagged so it
    // is ALSO its source string. `s` holds the string; hashKind names the type.
    bool isAllomorph() const {
        return (t == VT::Int || t == VT::Rat || t == VT::Num || t == VT::Complex) &&
               (hashKind == "IntStr" || hashKind == "RatStr" || hashKind == "NumStr" || hashKind == "ComplexStr");
    }
    std::string toStr() const;        // Str coercion (~)
    std::string gist() const;         // .gist / say output
    std::string typeName() const;

    // expand a Range/Array into a flat list of values
    ValueList flatten() const;

    // Typed Blob/Buf support: blob16/32/64 (and utf16/32) store little-endian
    // words in the byte string; ofType ("uint16"/"uint32"/…) carries the width.
    int blobElemSize() const {                 // bytes per element (1 for plain Blob)
        const std::string& ot = ofType();
        if (ot == "uint16" || ot == "int16") return 2;
        if (ot == "uint32" || ot == "int32") return 4;
        if (ot == "uint64" || ot == "int64") return 8;
        return 1;
    }
    long long blobElems() const { int w = blobElemSize(); return (long long)(s.size() / w); }
    long long blobWordAt(long long idx) const; // one element, LE-decoded (idx pre-checked)
    // The same element as a VALUE. An unsigned 64-bit word with its top bit set
    // does not fit a long long, so blobWordAt() hands it back negative — a
    // blob64 read as -1 instead of 18446744073709551615. Use this everywhere an
    // element is handed to Raku.
    Value blobElemAt(long long idx) const;
    ValueList blobList() const;                // every element as an Int

    // native-int element width for a typed array/hash `ofType` (uint32/int8/…):
    // returns bits (>0) and sets `sign`, or 0 for a non-native element type.
    static int natWidthOfType(const std::string& ofType, bool& sign) {
        std::string bt = ofType.substr(0, ofType.find(','));
        sign = bt.compare(0, 4, "uint") != 0 && bt != "byte";
        if (bt == "int8" || bt == "uint8" || bt == "byte") return 8;
        if (bt == "int16" || bt == "uint16") return 16;
        if (bt == "int32" || bt == "uint32") return 32;
        if (bt == "int64" || bt == "uint64") return 64;
        if (bt == "uint") return 64;   // the machine-width UNSIGNED native wraps too
        return 0;
    }
};
#if defined(__APPLE__) && defined(__aarch64__) && defined(_LIBCPP_VERSION) && !defined(RAKUPP_IN_AUDIT) && !defined(RAKUPP_PTR_CENSUS) && !defined(RAKUPP_STR_CENSUS)
// 40 bytes (VALUE32-PLAN: design A's batches 1-4 took it from 128 to 80,
// design C's 16-byte CowStr to 64, the 4-byte tag block to 56, the enum names
// in the cold block to 48, `p_` and `x_` as 32-bit handles to 40 and the
// 8-byte CowStr to 32; it is 48 where handles are off, BodyPool.h). The size is a measured decision, not a
// packing accident: while the batches ran, every freed byte was held so that
// each one was judged on its own — 120 bytes cost ~1% against 128, and
// shifted field offsets alone cost `fib` 7%. Moving it is a deliberate step:
// measure the kernels and the field order with it.
static_assert(sizeof(Value) == (RAKUPP_BODY_HANDLES ? 32 : 48), "sizeof(Value) moved: see VALUE32-PLAN before changing it");
#endif

// A string literal's Value: built once in the node, then copied (StrLit::evalState).
static_assert(sizeof(Value) <= sizeof(StrLit::evalStore) && alignof(Value) <= 8,
              "a Value no longer fits StrLit::evalStore (Ast.h)");
Value strLitBuild(const StrLit* s);
inline Value strLitValue(const StrLit* s) {
    if (s->evalState.load(std::memory_order_acquire) == 2)
        return *std::launder(reinterpret_cast<const Value*>(s->evalStore));
    return strLitBuild(s);
}

// A Value payload's two bodies (Ref.h's ValueBodyBase): one that OWNS its
// Value — a Pair's value, a container cell — and one that ALIASES a Value
// another owner keeps alive (a hash entry's live Pair, ValueHash::aliasOf).
template <> struct Body<Value> final : ValueBodyBase {
    Value v;
    template <class... A>
    explicit Body(std::in_place_t, A&&... a) : v(std::forward<A>(a)...) { target = &v; }
    void destroySelf() noexcept override {
        if (g_race) raceForgetRange(this, sizeof(Body));   // a cell's inside is a scalar location
        this->~Body();
        BodyPool::dealloc(static_cast<void*>(this), sizeof(Body));
    }
};
struct ValueAliasBody final : ValueBodyBase {
    std::shared_ptr<void> owner;   // keeps `target` alive (a hash's entry generation)
    ValueAliasBody(std::shared_ptr<void> o, Value* t) : owner(std::move(o)) { target = t; }
    void destroySelf() noexcept override {
        this->~ValueAliasBody();
        BodyPool::dealloc(static_cast<void*>(this), sizeof(ValueAliasBody));
    }
};
inline PRef<Value> makeValueAlias(std::shared_ptr<void> owner, Value* target) {
    void* mem = BodyPool::alloc(sizeof(ValueAliasBody));
    return PRef<Value>::adoptNew(::new (mem) ValueAliasBody(std::move(owner), target));
}

// The hash payload needs the complete Value; Value's own hash-touching
// factories in turn need the complete payload, so the namespace closes for
// the include (ValueHash.h opens it itself, plus standard headers) and
// reopens for the definitions.
} // namespace rakupp
#include "ValueHash.h"
#include "AttrTable.h"   // an object's attributes: ValueHash's interface (OBJECT-SLOTS-PLAN)
namespace rakupp {

// PACKED-ARRAY-PLAN. The words of a `my int @a` / `my num @a` (a Num bit-cast
// into its int64), until something asks for the elements as Values: then
// `boxed` is built once, and the body answers as a ValueList for every Value
// that shares it (the words stay: see packedUnpackBody).
struct PackedArr {
    bool isNum = false;
    // An UNTYPED Array that packed itself (selfPack): its words are plain Nums
    // only, or plain machine Ints only. No lane converts a value into it (a
    // Bool is no 1 here), pads it past its end or wraps a result, as one does
    // for a `my num @a` / `my int @a`; anything else unpacks it.
    bool selfPacked = false;
    std::vector<int64_t> w;
    PRef<ValueList> boxed;
    std::atomic<bool> unpacked{false};
    Value at(size_t i) const {
        if (!isNum) return Value::integer(w[i]);
        double d; std::memcpy(&d, &w[i], 8); return Value::number(d);
    }
};
// A Value that differs from `Value::integer(x)` (or `number(x)`) in its
// number alone: what a packed array may hold as a word (PACKED-ARRAY-PLAN).
inline bool plainWordValue(const Value& v, bool asNum) {
    return (asNum ? v.t == VT::Num : (v.t == VT::Int && !v.big())) && !v.x_ && v.pk_ == PK::None &&
           !v.natBits() && !v.natSigned && !v.natFloat && !v.readonly && !v.itemized && !v.b &&
           !v.isList && !v.objKeyed && !v.immutableBind && !v.pairValRO && !v.namedArg &&
           v.enumName().empty() && v.enumType().empty() && v.hashKind.empty() && v.s.empty();
}
// A self-packing Array (JSC-VALUES-2026-11-07; Value.cpp): selfPack turns a
// fresh untyped Array of plain Nums, or of plain machine Ints, into the words
// of one, and selfPackCopy copies a packed array's words into a fresh one.
// RAKUPP_NO_SELFPACK=1 turns both off, RAKUPP_NO_SELFPACK_INT=1 the Int kind
// alone; RAKUPP_SELFPACK_MIN=n is the fewest elements packed (8).
bool selfPackOn();
bool selfPackInts(size_t n);   // whether an untyped Array of n plain machine Ints packs itself
bool plainIntRange(const Value& r, long long& lo, long long& hi);   // a Range that flattens to lo .. hi as machine Ints
// `ints` false keeps to Nums: what compiled code asks, whose statements and
// -O lanes read and store Num words and would send every Int word the long way.
bool selfPack(Value& a, bool ints = true);
bool selfPackCopy(const Value& src, Value& out, bool ints = true);
// Callable::ColdPtr's members that copy or free a CallableCold, which holds
// Values and so is complete only from here
inline CodeInfo::ColdPtr::ColdPtr(const ColdPtr& o) { if (o.own) { p = new CallableCold(*o.p); own = true; } }
inline CodeInfo::ColdPtr& CodeInfo::ColdPtr::operator=(const ColdPtr& o) {
    if (this != &o) { reset(); if (o.own) { p = new CallableCold(*o.p); own = true; } }
    return *this;
}
inline CodeInfo::ColdPtr& CodeInfo::ColdPtr::operator=(ColdPtr&& o) noexcept {
    if (this != &o) { reset(); p = o.p; own = o.own; o.own = false; o.p = const_cast<CallableCold*>(&kNoCallableCold); }
    return *this;
}
inline void CodeInfo::ColdPtr::reset() { if (own) delete p; p = const_cast<CallableCold*>(&kNoCallableCold); own = false; }
inline CallableCold& CodeInfo::coldM() { if (!coldp.own) { coldp.p = new CallableCold(); coldp.own = true; } return *coldp.p; }
// The Callable members that reach through to its CodeInfo
inline void Callable::CodeInfoPtr::release() noexcept {
    if (own && p->refs_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        p->~CodeInfo();
        SlabPool::dealloc(static_cast<void*>(p), sizeof(CodeInfo));
    }
    p = &kNoCodeInfo; own = false;
}
inline CodeInfo& Callable::CodeInfoPtr::mut() {
    if (own && p->refs_.load(std::memory_order_acquire) == 1) return *p;
    void* mem = SlabPool::alloc(sizeof(CodeInfo));
    CodeInfo* c;
    // A fresh one in place of the shared default (whose caches whatever read
    // it has filled), a copy of a shared block (RefCounted: one owner)
    try { c = own ? ::new (mem) CodeInfo(*p) : ::new (mem) CodeInfo(); }
    catch (...) { SlabPool::dealloc(mem, sizeof(CodeInfo)); throw; }
    release();
    p = c; own = true;
    return *p;
}
inline const CallableCold& Callable::cold() const { return ci().cold(); }
inline bool Callable::hasCold() const { return ci().hasCold(); }
inline CallableCold& Callable::coldM() { return ciM().coldM(); }
inline size_t Callable::placeholderPos() const { return ci().placeholderPos(); }
// A Pair's key (Value::keyInt): the inline Int, the cold block's key object,
// or the Str in `s`
inline Value Value::pairKeyV() const {
    if (keyInt && t == VT::Pair) return Value::integer(i);
    if (const auto& k = xr().pairKey) return *k;
    return Value::str(s);
}
inline Value Value::nonStrKey() const {
    if (keyInt && t == VT::Pair) return Value::integer(i);
    return *xr().pairKey;
}
inline std::shared_ptr<Value> Value::pairKeyShared() const {
    if (keyInt && t == VT::Pair) return std::make_shared<Value>(Value::integer(i));
    return xr().pairKey;
}
inline void Value::setPairKey(Value k) {
    if (t == VT::Pair && plainWordValue(k, false)) {
        if (x_ && xr().pairKey) xw().pairKey.reset();
        i = k.i;
        keyInt = true;
        return;
    }
    keyInt = false;
    xw().pairKey = std::make_shared<Value>(std::move(k));
}
inline PackedArr* Value::packed() const { return pk_ == PK::Packed ? pv<PackedArr>() : nullptr; }
inline const RatBody* Value::ratBody() const { return pk_ == PK::Rat ? pv<RatBody>() : nullptr; }
inline void Value::setRatParts(BigInt n, BigInt d) { setRatBody(makePayload<RatBody>(std::move(n), std::move(d))); }
inline PRef<RatBody> Value::ratBodyRef() const {
    return pk_ == PK::Rat ? PRef<RatBody>::fromSlot(p_) : PRef<RatBody>();
}
inline RatBody* Value::ratBodyUnique() { return pk_ == PK::Rat && p_.use_count() == 1 ? pv<RatBody>() : nullptr; }
inline void Value::setFatRat(bool f) {
    if (pk_ != PK::Rat || fatRat() == f) return;
    if (p_.use_count() > 1) setRatBody(makePayload<RatBody>(*pv<RatBody>()));   // (a fresh body is not fat)
    if (f) p_.get()->pflags_.fetch_or(kPayFatRat, std::memory_order_relaxed);
    else p_.get()->pflags_.fetch_and(~(uint32_t)kPayFatRat, std::memory_order_relaxed);
}
inline bool Value::noWords() const {
    if (pk_ != PK::Packed) return true;
    const PackedArr* p = pv<PackedArr>();
    return p->selfPacked && p->unpacked.load(std::memory_order_acquire);
}
inline void Value::packedSettle() {
    if (pk_ != PK::Packed) return;
    const PackedArr* p = pv<PackedArr>();
    if (!p->selfPacked || !p->unpacked.load(std::memory_order_acquire)) return;
    PRef<ValueList> l = p->boxed;   // (before the body's count drops)
    p_ = l.slot(); pk_ = PK::List;
}
inline bool Value::packedLive() const {
    return pk_ == PK::Packed && !pv<PackedArr>()->unpacked.load(std::memory_order_acquire);
}
inline Value Value::makeHash() { Value v; v.t = VT::Hash; v.setHash(makePayload<ValueMap>()); return v; }
inline Value Value::matchVal(std::string text, long from, long to) {
    Value v; v.t = VT::Match; v.s = std::move(text);
    ValueExt& x = v.xw(); x.rFrom = from; x.rTo = to;
    auto m = makePayload<MatchData>();
    m->pos = makePayload<ValueList>();
    m->named = makePayload<ValueMap>();
    v.setMatch(std::move(m));
    return v;
}
inline ValueMap& Value::hashRef() {
    if (ValueMap* h = hash()) return *h;
    auto sp = makePayload<ValueMap>();
    ValueMap& r = *sp;
    setHash(std::move(sp));
    return r;
}

// What a `$` parameter does to an Array, a Hash or a Range it binds, as an argument or
// as its default: holds it as ONE thing, so `my @a = $x` is one element and
// `.raku` shows `$[…]`. (`is raw` binds the container itself and does not.)
inline void itemizeScalar(Value& v) {
    if (v.t == VT::Array || v.t == VT::Range) { v.itemized = true; return; }
    if (v.t != VT::Hash) return;
    // (a Set, Bag or Mix too: `-> $s { my @a = $s }` is one element in Rakudo)
    const IStr& k = v.hashKind;
    if (k.empty() || k == "Map" || k == "Set" || k == "SetHash" || k == "Bag" || k == "BagHash" ||
        k == "Mix" || k == "MixHash")
        v.itemized = true;
}
// What goes INTO an Array's element, or a Hash's value, goes into that
// element's Scalar: an Array or a Hash is held there as one thing, and
// whatever hands the element out afterwards hands out an item (`$[1, 2]`).
// Every route that stores an element asks this: assignment to the container,
// an element and a slice, the `[…]` composer, push, append, unshift, prepend
// and splice, `Array.new` and `.Array`, an attribute's initial value
// (t/siblings/families/an-array-s-element-is-an-item.txt). A Proxy names a
// container and is left as it is.
inline void elementItem(Value& v) {
    if ((v.t == VT::Array || v.t == VT::Hash || v.t == VT::Range) && !v.itemized && v.hashKind != "Proxy") v.itemized = true;
}
// …as expressions, for the code `--exe` emits: what a `$` parameter holds,
// and what an `@` or `%` one does (the container itself, never an item of it)
inline Value itemizedScalar(Value v) { itemizeScalar(v); return v; }
// A list routine's argument that is ONE value: a list, a hash or a range a scalar holds
// (`unique $l`, `cross $r, …`). A Seq in a `$` is read as the Seq it is.
inline bool heldAsOne(const Value& v) {
    return v.itemized && (v.t == VT::Array || v.t == VT::Hash || v.t == VT::Range) && v.s != "Seq";
}
inline Value unitemized(Value v) { if (v.t == VT::Array || v.t == VT::Hash || v.t == VT::Range) v.itemized = false; return v; }

// The pair of a Set's, a Bag's or a Mix's entry is keyed by the ELEMENT, and what
// it says is the element's Str: the key the entry is kept under is never shown.
void quantPairKey(Value& pair, const Value& h, const std::string& key, const Value& entry);   // (Which.cpp)
// The Pair a hash hands out for one of its entries (`.pairs`, iteration, `my @a
// = %h`). A plain Hash's Pair holds the entry's own CONTAINER — `.value = 42`
// writes the hash, and a later `%h<k> = 5` shows through the Pair, as Rakudo's
// do (ValueHash::aliasOf keeps it valid across a delete, a clear or a refill).
// A Map's (and a Set's, Bag's, Mix's) Pair is read-only; anything else (a
// mutable QuantHash, a Stash, …) gets a copy of the value, as before.
inline Value hashEntryPair(const Value& h, const std::string& key, Value& entry) {
    Value p; p.t = VT::Pair; p.s = key;
    if (h.t == VT::Hash && h.hashKind.empty() && h.hash()) {
        p.setPairVal(h.hash()->aliasOf(entry));
        p.setPairLive();
        if (!h.ofType().empty()) p.ofTypeM() = h.ofType();   // `my Int %h`: `.value = "x"` refuses (rakudo#2068)
    }
    else {
        p.setPairVal(makePayload<Value>(entry));
        // a Map's and an immutable QuantHash's pairs refuse a write (Rakudo);
        // the mutable QuantHashes keep the old copy-and-allow
        if (h.hashKind == "Map" || h.hashKind == "Set" || h.hashKind == "Bag" || h.hashKind == "Mix")
            p.pairValRO = true;
        if (!h.hashKind.empty() && h.hash()) quantPairKey(p, h, key, entry);
    }
    return p;
}

// Buf, Instant and Duration are REFERENCE types in Rakudo — two of them are the
// same one only when they are the same object — but here they are plain tagged
// scalars: a Buf is a Str with hashKind="Buf", an Instant/Duration a Num. With
// no address to compare, `===` fell through to comparing the RENDERING and
// called two independently built buffers identical. That is the same trap that
// made `@!outstanding-writes .= grep({ $_ !=== $p })` unemptiable for Promises,
// and worse here, because a Buf is mutable: dropping one from a list by
// `!=== $buf` threw away every buffer that happened to hold the same bytes.
//
// So each freshly built one stamps a token into `ext` — unused by Str and Num,
// and carried along by a plain Value copy, which is exactly what "the same
// object" means for these. `whichOf` reads it; `===` compares that.
// Blob stays out: it is immutable and compares by value in Rakudo too.
inline bool identityScalar(const Value& v) {
    return (v.t == VT::Str && v.hashKind == "Buf") ||
           ((v.t == VT::Num || v.t == VT::Int || v.t == VT::Rat) &&
            (v.hashKind == "Instant" || v.hashKind == "Duration"));
}
// The token is its WHICH serial: an address would be handed to the next
// token once this one is gone, and two temporaries would share a WHICH.
struct IdentityToken { std::uint64_t id; };
std::uint64_t nextWhichSerial() noexcept;   // Which.cpp
// An Array's WHICH serial follows it when its storage changes form (Which.cpp):
// from the Array a list assignment replaces to the packed one that replaces
// it, and from packed words to the list they unpack into
void whichCarry(const Value& from, const Value& to) noexcept;
void whichCarryUnpacked(const Value& packedHolder) noexcept;
inline std::shared_ptr<void> identityToken() { return std::make_shared<IdentityToken>(IdentityToken{nextWhichSerial()}); }
inline Value& identify(Value& v) { v.extM() = identityToken(); return v; }

bool valueEq(const Value& a, const Value& b);   // numeric/str smart equality
// structural eqv over two objects: same class, attrs pairwise-equal via `eq`
bool objectStructEqv(const Value& a, const Value& b,
                     bool (*eq)(const Value&, const Value&));
int valueCmp(const Value& a, const Value& b);   // for <=> / cmp
bool proxyHeld(const Value& v, Value& out);      // what a Proxy container holds; false for any other value
// The text of a NativeCall Pointer / live CArray: `Pointer[int32]<0x1f4>`, and
// `<NULL>` for the null one. Hex, as Rakudo prints it and as every C debugger
// does — this is an ADDRESS, and it is read to be compared with one.
std::string ncPointerText(const std::string& kind, const std::string& of, long long addr);
std::string strSucc(std::string_view s);             // Raku magic string increment
std::string strPred(std::string_view s, bool& ok);  // magic decrement (ok=false on underflow)

// A shaped array's ELEMENT SEQUENCE is its LEAVES, in row-major order. Rakudo
// iterates `my @a[3;2]` as six values — `my @flat = @a` is six elements, and so
// is `for @a` — even though `.elems` answers the FIRST DIMENSION, 3, and `.raku`
// shows the rows. This engine handed out the rows everywhere the leaves were
// wanted, so a caller storing `random-variate($dist, [3, 2])` in a plain `my @m`
// got 3 elements here and 6 under Rakudo.
//
// The walk descends exactly as many levels as there are dimensions, so a leaf
// that is ITSELF an array is not flattened along with the structure.
inline bool isMultiDimShaped(const Value& v) {
    return v.t == VT::Array && v.shape() && v.shape()->size() >= 2 && v.arr();
}
inline void shapedLeaves(const Value& v, ValueList& out) {
    const size_t ndim = v.shape() ? v.shape()->size() : 0;
    struct Walk {
        static void go(const Value& n, size_t d, size_t ndim, ValueList& out) {
            if (d == ndim) { out.push_back(n); return; }
            if (n.t == VT::Array && n.arr())
                for (const auto& e : *n.arr()) go(e, d + 1, ndim, out);
        }
    };
    Walk::go(v, 0, ndim, out);
}
inline ValueList shapedLeaves(const Value& v) { ValueList out; shapedLeaves(v, out); return out; }

// A Range remembers the endpoint OBJECTS it was written with, so `1/2 .. 1/3`
// keeps its Rats and `True .. False` its Bools instead of collapsing to the
// integers it iterates over. Iteration still walks rFrom/rTo (or n/im when
// fractional); these drive only .min/.max/.bounds and rendering. Parked in the
// otherwise-unused `ext`, so a plain `1..5` costs nothing extra.
struct RangeEnds { Value from, to; };
inline const RangeEnds* rangeEnds(const Value& v) {
    return v.t == VT::Range && v.ext() ? static_cast<const RangeEnds*>(v.ext().get()) : nullptr;
}
// Range endpoints render with `.raku` (`Bool::True..Bool::False`, `0.5..<1/3>`),
// which lives in Builtins.cpp. A raw pointer is zero-initialized before any
// dynamic init, so installing it from another TU is order-safe.
using RakuReprFn = std::string (*)(const Value&);
extern RakuReprFn g_rakuRepr;
// A MULTI-character string range (`'aa'..'ad'`) is a Range whose endpoints are
// carried Str values; its elements come from the interpreter's successor walk.
using StrRangeElemsFn = ValueList (*)(const Value& range);
extern StrRangeElemsFn g_strRangeElems;
inline bool isStrEndsRange(const Value& v);
// An OBJECT inside a container renders through its class's own `.gist` /
// `.raku` when it declares one (`[Foo.new].gist`, `any(Foo.new).raku`); the
// interpreter installs this. False: no such user method, render the default.
using ObjMethodStrFn = bool (*)(const Value&, const char* method, std::string& out);
extern ObjMethodStrFn g_objMethodStr;
// `cmp` with an OBJECT operand (valueCmp), as Rakudo orders it: one object is
// Same as itself, two Reals (`does Real`, an `is Int`) compare as numbers, and
// anything else by its .Stringy, which runs a user `method Str`. Installed by
// the interpreter (InterpreterOperators.cpp); false leaves the default order.
using ObjCmpFn = bool (*)(const Value& a, const Value& b, int& out);
extern ObjCmpFn g_objCmp;
// A ROLE PUN's class name is an internal key (`Foo\x01pun3`), because two
// `Foo[Int]` written apart have to be one type and a key is what the registry
// indexes. What a user should SEE is `Foo[Int]`, and only the class registry —
// which lives on the Interpreter — knows the mapping. Installed from there;
// answers an empty string for a name that has no display form of its own.
using TypeDispNameFn = std::string (*)(const std::string&);
extern TypeDispNameFn g_typeDispName;
// Exact binary arithmetic, for the few places in Value that must step or compare
// in the full numeric tower (a Range whose carried endpoints are bignums).
using ApplyArithFn = Value (*)(const std::string&, const Value&, const Value&);
extern ApplyArithFn g_applyArith;
// Building a TYPED exception object (with its attributes, so `$!.range` answers)
// needs the class registry, which lives on the Interpreter. The free runtime
// helpers that raise one — a negative subscript, for instance — reach it
// through this hook, installed when the Interpreter is constructed. Null before
// then, and the caller falls back to the bare type object.
using MakeTypedExFn = Value (*)(const std::string&,
                                std::vector<std::pair<std::string, Value>>,
                                const std::string&);
extern MakeTypedExFn g_makeTypedEx;
// A lazy sequence that has not been pulled from yet — a `gather`, which is not
// run until something asks — has an EMPTY element buffer, so anything reading
// that buffer to RENDER or COMPARE the whole value has to fill it first or it
// sees an empty list. Rendering and comparison live here, away from the
// interpreter that knows how to fill it, so they reach it through this hook;
// it is a no-op for a source that is genuinely unbounded.
using ForceLazyFn = void (*)(const Value&);
extern ForceLazyFn g_forceLazy;
inline void forceLazy(const Value& v) {
    if (v.t == VT::Array && v.ext() && g_forceLazy) g_forceLazy(v);
}
// Is this an ENDLESS lazy sequence (a LazySeqState with infinite set)? Rendering
// must not pass the cached prefix off as the whole list — Rakudo shows "(...)".
// Same hook pattern as g_forceLazy: the struct lives with the interpreter.
using EndlessLazyFn = bool (*)(const Value&);
extern EndlessLazyFn g_endlessLazy;
inline bool endlessLazy(const Value& v) {
    return v.t == VT::Array && v.ext() && g_endlessLazy && g_endlessLazy(v);
}
// …and a FINITE one that is lazy by declaration (`lazy 1..3`, `lazy gather
// {…}`) and not yet pulled to its end. It renders as "[...]" too, but it ENDS:
// iteration and `.eager` run it out, which is why this is not endlessLazy.
using DeclLazyLiveFn = bool (*)(const Value&);
extern DeclLazyLiveFn g_declLazyLive;
inline bool declLazyLive(const Value& v) {
    return v.t == VT::Array && v.ext() && g_declLazyLive && g_declLazyLive(v);
}
// A Date/DateTime built with `:formatter(&code)` renders through THAT block
// wherever it becomes a string — not only `.Str`/`.gist`, but `eq`, `~`,
// `sprintf "%s"`, a hash key, and the gist of a list holding it. Rendering
// lives here and calling a Raku Callable needs the interpreter, so it goes
// through this hook (same pattern as g_forceLazy). False means "no formatter
// to apply" — the caller then renders ISO 8601.
using DateFormatFn = bool (*)(const Value&, std::string&);
extern DateFormatFn g_dateFormat;
// A numeric Range whose START is not a finite number does not step at all:
// `(-Inf).succ` is -Inf and `NaN.succ` is NaN, so the stream stands still, and
// a range that starts at Inf has nowhere left to go. Rakudo's answers, which
// S02-types/range.t pins (rakudo/rakudo#4297, "no floating point drifts"): a
// -Inf start repeats -Inf for ever; a NaN start repeats NaN when the end is NaN
// too and is otherwise empty; an Inf start is always empty. Reading the integer
// fields instead gave the int64 limits and then counted UP from them.
enum class DegenRange { No, Empty, Repeat };
inline DegenRange degenRange(const Value& v) {
    if (v.t != VT::Range) return DegenRange::No;
    const RangeEnds* re = rangeEnds(v);
    if (!re || re->from.t != VT::Num || std::isfinite(re->from.n)) return DegenRange::No;
    if (std::isnan(re->from.n))
        return (re->to.t == VT::Num && std::isnan(re->to.n)) ? DegenRange::Repeat
                                                             : DegenRange::Empty;
    return re->from.n < 0 ? DegenRange::Repeat : DegenRange::Empty;
}

// `+$range` — a Range in NUMERIC context. NOT simply `.elems`: an endless
// range's `.elems` is a Failure, but numifying one is Inf, and a NaN endpoint
// numifies to NaN where it has no count at all (Range sheet RG-08; the
// asymmetry is Rakudo's, asserted by rakudo/rakudo#3637).
//
// The order matters: NaN first, then a start that is after its end — which is 0
// even when the end is -Inf — then an infinite endpoint, and only then the
// count. The count itself is floor(max - min - excludes-min) + 1, one less when
// the span is a whole number and the end is excluded, which is exactly the
// number of integer steps from the start that stay inside.
inline bool rangeNumericSpecial(const Value& r, double& out) {
    const RangeEnds* re = rangeEnds(r);
    double lo, hi;
    if (re && re->from.isNumeric() && re->to.isNumeric()) { lo = re->from.toNum(); hi = re->to.toNum(); }
    else if (r.rNum()) { lo = r.n; hi = r.im(); }
    else if (r.ofType() == "Str") return false;                 // a string range counts its list
    else {
        lo = (double)r.rFrom(); hi = (double)r.rTo();
        if (r.rFrom() <= -9223372036854775807LL) lo = -INFINITY;
        if (r.rTo()   >=  9223372036854775807LL) hi =  INFINITY;
    }
    if (std::isnan(lo) || std::isnan(hi)) { out = NAN; return true; }
    if (lo > hi) { out = 0; return true; }
    if (std::isinf(lo) || std::isinf(hi)) { out = INFINITY; return true; }
    return false;                                               // finite: the ordinary count
}

inline bool isStrEndsRange(const Value& v) {
    if (v.t != VT::Range || v.ofType() != "Str") return false;
    const RangeEnds* re = rangeEnds(v);
    return re && re->from.t == VT::Str && re->to.t == VT::Str;
}
inline void attachRangeEnds(Value& r, Value from, Value to) {
    r.extM() = std::make_shared<RangeEnds>(RangeEnds{std::move(from), std::move(to)});
}
// `^N`, for the readers that spell a range by the ends it carries: the Int
// zero up to and without an Int, however `0..^N` was written.
inline bool rangeIsUpto(const Value& r, const RangeEnds& re) {
    return !r.rExFrom() && r.rExTo() && re.from.t == VT::Int && !re.from.big() && re.from.i == 0 && re.to.t == VT::Int;
}
// A Range's integer fields read an end at or past ±9e18 as "runs away": the
// int64 extremes are how `1..*` and `1..Inf` are stored, and how an end too
// big for the field saturates. An end WRITTEN in that zone — `1..(2**63-1)` —
// is told from those only by the endpoint objects the range carries.
constexpr long long kRangeRunaway = 9000000000000000000LL;
inline bool rangeRunawayZone(long long x) { return x >= kRangeRunaway || x <= -kRangeRunaway; }
// The most elements Value::flatten hands back for a range whose ends are
// carried. A reduction asks rangeTooLongToWalk before it folds them.
constexpr size_t kRangeWalkCap = 1000000;
// `..` keeps a Real or undefined endpoint as the object it is, but NUMIFIES a
// Str ("2" becomes 2) or a list (its element count) — so those must not be
// carried. An Int renders identically either way; carrying it would just cost an
// allocation on the hot `1..n` path.
inline void setRangeEnds(Value& r, const Value& from, const Value& to) {
    auto keep = [](const Value& v) {
        // …and a BIGINT endpoint, which `i` cannot hold: 0..10**42 saturated to
        // 0..Inf, so .max/.elems answered Inf and every number above the top
        // was still "in" the range. A machine-width Int renders identically
        // either way, so carrying one would just cost an allocation on the hot
        // `1..n` path — a bigint already has one.
        if (v.t == VT::Int && v.big()) return true;
        // …and an Int at the edge of int64, which `i` holds but every reader
        // of the range takes for the endless mark: `1..(2**63-1)` summed to
        // Inf, rendered `1..Inf` and held 2**63. It must stay true that a
        // range with such an end carries its ends.
        if (v.t == VT::Int && rangeRunawayZone(v.i)) return true;
        return v.t == VT::Rat || v.t == VT::Num || v.t == VT::Bool ||
               v.t == VT::Nil || v.t == VT::Any || v.t == VT::Type; // `1 .. Any`
    };
    auto renders = [&](const Value& v) { return keep(v) || v.t == VT::Int; };
    if (!keep(from) && !keep(to)) return;       // nothing the numeric path gets wrong
    if (!renders(from) || !renders(to)) return; // the other side must numify anyway
    attachRangeEnds(r, from, to);
}

struct ClassAttr {
    std::string name;
    std::vector<std::string> doesRoles; // `has $.x does R` (AttrDecl::doesRoles)
    std::string pod, podTrail; // declarator pod (.WHY), as AttrDecl carries it
    int declLine = 0;
    char sigil = '$';
    bool pub = true;
    bool rw = false;  // `is rw` — the public accessor is a writable lvalue
    bool required = false; // `is required` — construction without a value throws
    bool built = false;    // `is built` — settable at construction even when private
    bool notBuilt = false; // `is built(False)` — never settable at construction
    std::string requiredWhy;  // `is required("it is a good idea")` — the reason, for the message
    std::string type; // declared type name (`has Int $.x`), "" = Mu
    std::string containerIs; // `has %.a is Set` — container type trait
    const Expr* def = nullptr; // borrowed from AST
    const Expr* shape = nullptr; // `has @.a[3;3]` dimensions, borrowed from AST
    const Expr* defaultTrait = nullptr; // `is default(V)`, borrowed from AST
    std::shared_ptr<std::string> deprecated; // `is DEPRECATED`: the advice for Deprecation.report
    const Expr* where = nullptr; // `where {…}` constraint, borrowed from AST
    Value defVal;              // native codegen: precomputed default value
    bool hasDefVal = false;    // use defVal instead of `def`
    // `$attr.set_build(&closure)` on an Attribute built at RUNTIME: the code that
    // produces this attribute's initial value, per instance. There is no AST
    // `def` for such an attribute — the metaclass made it — and Red's dirty
    // tracking gives each model three of them (a fresh `{}` / SetHash each).
    Value buildFn;
    std::vector<std::string> handles; // `has $.b handles <m1 m2>` — methods delegated to this attr
    std::vector<std::string> handlesTo; // parallel to `handles`: the name called ON the attr
                                        // when the delegation RENAMES (`handles(:terminal<t>)`);
                                        // "" (or a missing entry) = the same name
    int defConstraint = 0; // type smiley on the attr type: 0=none, 1=:D (defined), 2=:U (undefined)
    bool coerce = false;   // `has Int() $.x` — construction coerces rather than type-checks
    bool objKeyed = false; // `has %!h{Mu:U}` — object-keyed hash (type-object keys stay distinct)
    bool inlined = false;  // `HAS` — a CStruct member laid out IN PLACE, not by pointer
    // …and the struct it inlines, resolved once when the class is declared. The
    // layout helpers are static (valueEqv reaches them from a free function),
    // so they cannot consult the class registry themselves.
    std::shared_ptr<ClassInfo> inlineCls;
    const void* declId = nullptr;     // identity of the declaring AttrDecl (diamond-composition dedup)
    // user traits, evaluated at class-declaration time (`is json-name('x')` →
    // {"json-name", Str}; `is unmarshalled-by({…})` → {"unmarshalled-by", Code};
    // a bare `is json-skip` → {"json-skip", True}). Surfaced on the Attribute
    // meta-object so JSON::Unmarshal's role checks and accessors see them.
    std::vector<std::pair<std::string, Value>> userTraits;
    // The Attribute meta-object, built ONCE and shared. A user `trait_mod:<is>`
    // runs against it at class-declaration time and its `$a does SomeRole` state
    // lives in this object's map, so `.^attributes` must hand back the same
    // object every time or the trait's work is invisible (META6's `is customary`).
    // Empty until the class body declares an attribute carrying a user trait.
    Value metaObj;
    // The container a trait mixed a role into (`$a.container.VAR does doc($arg)`),
    // which every instance's slot then starts from. Empty when no trait did.
    Value containerProto;
};

// The Attribute meta-object for one declared attribute, built once and cached on
// the ClassAttr (MethodCallPart2.cpp) — user `is` traits mix roles into it.
Value attributeMetaObject(ClassAttr& a, const std::string& ownerName);
// …and the slot such an attribute keeps in an Attribute or Parameter meta-object
// a role was MIXED INTO (its `.get_value($attr)`), or null for any other object
Value* mixinAttrSlot(const Value& attrMeta, Value& obj);   // Builtins.cpp
// …and the key an object's attribute map keeps the attribute that meta-object
// describes under (bare name `an`, sigil `sigil`): ClassInfo::attrSlot, from
// the class the meta-object names as its package.
struct ObjectData;
const std::string& attributeSlot(const ValueMap& meta, const ObjectData& od, const std::string& an,
                                 char sigil, std::string& buf);

// The box Param::metaBox points at (Ast.h forward-declares it): one Parameter
// meta-object, kept alive by the parameter it describes.
struct ParamMetaBox { Value v; };

// Where `$attr does SomeRole` records the roles a trait mixed in. A \x01 prefix
// keeps it out of the way of any real key: role attributes live in the same map
// under their plain names, which is what makes `$a.where` work afterwards.
inline constexpr const char* ATTR_ROLES_KEY = "\x01roles";
// The hidden type name an ANONYMOUS enum (`my enum <A B>`) files its members
// under; it renders as the empty name Rakudo gives it (`.^name` "", `.raku` `::A`).
inline constexpr const char* kAnonEnumPrefix = "\x01" "anon-enum-";
// …and where `$attr.container` keeps the one placeholder container it hands out
inline constexpr const char* ATTR_CONTAINER_KEY = "\x01container";

// A CStruct's field layout (InterpreterBinding.cpp), worked out on the first
// field access instead of on every one. The slot is owned by the class it lays
// out and published release/acquire, as PublishedOnce does. A COPY of the class
// (a role pun, a concretization) starts empty: its attributes may differ.
struct NcLayout;
struct NcLayoutSlot {
    std::atomic<const NcLayout*> p{nullptr};
    NcLayoutSlot() = default;
    NcLayoutSlot(const NcLayoutSlot&) {}
    NcLayoutSlot& operator=(const NcLayoutSlot&);
    ~NcLayoutSlot();
};

struct AttrLayout;   // the keys an instance stores its declared attributes under (AttrLayout.h)
struct ClassInfo;
std::vector<ClassInfo*> c3ClassMro(ClassInfo* c);   // InterpreterCalls.cpp
// A class's C3 order and what it was made from: every class and role it was
// read through, each with its parent, the number of its extra parents and those,
// in the order they were reached (c3Order).
struct C3Order {
    std::vector<const void*> links;
    std::vector<ClassInfo*> order;
};
const std::vector<ClassInfo*>& c3Order(ClassInfo* c);   // c3ClassMro without the copy: good while `c` lives
struct ClassInfo {
    std::string name;
    // its number, with its address what a SiteCache knows a class by: a later
    // class at the same address has another (a copy keeps its original's)
    uint64_t serial = nextClassSerial();
    // A ROLE composing a role that declares the same attribute: the conflict
    // its pun, or a class composing it, reports (S14-roles/conflicts.t)
    std::string roleAttrConflict;
    // What this type should be CALLED in output, when that differs from the
    // registry key in `name`. Only a role pun has one: its key carries a serial
    // (`Foo\x01pun3`) so that two identical parameterizations stay one type,
    // while what the user wrote — and what `.^name` must answer — is `Foo[Int]`.
    // Empty everywhere else, which is the signal to use `name`.
    std::string dispName;
    // …and how `.^name` SHOWS a pun whose arguments are VALUES: `R[Str]` for
    // `R["x"]`, `R[Block]` for `R[{…}]` (Rakudo). The key above keeps the values,
    // so `C does R[5]` still is no `R[6]`. Empty when the two agree.
    std::string shownName;
    // The name to PRINT: the two above when set, else the registry key.
    const std::string& shown() const { return !shownName.empty() ? shownName : !dispName.empty() ? dispName : name; }
    std::shared_ptr<ClassInfo> parent;
    std::set<std::string> trusts; // `trusts Foo` — packages allowed to call its private methods
    std::string nativeParent; // a built-in parent (`is Str`/`is Cool`/…) that has no user ClassInfo
    std::string nativeOf;     // …and its element type, `is Array[Str]` (Str)
    std::vector<std::shared_ptr<ClassInfo>> extraParents; // additional `is` parents (multiple inheritance)
    std::vector<ClassAttr> attrs;
    // OBJECT-SLOTS-PLAN: the layout of an instance's attributes, built from the
    // chain runAttrDefaults walks (attrLayoutFor); read and replaced atomically
    std::shared_ptr<const AttrLayout> attrLayout;
    // …the same, read by every construction (runAttrDefaults adopts it: SPEED-PLAN
    // S2), and every layout the class has had, freed with it: a construction
    // on another thread may still hold one this class has since replaced
    mutable PublishedOnce<const AttrLayout*> attrLayoutHint{nullptr};
    mutable std::vector<std::shared_ptr<const AttrLayout>> attrLayoutOwned;
    // The C3 order of its ancestors as last made, and every one made, kept for
    // the same reason. Only c3Order reads them: it checks the links first.
    mutable PublishedOnce<const C3Order*> c3Hint{nullptr};
    mutable std::vector<std::shared_ptr<const C3Order>> c3Owned;
    ValueMap methods; // Code values (closures)
    std::set<std::string> exportedMethods; // `method m is export` — `import Class` gives a sub form
    // The rules a type declares. Stamped: a grammar's rule table is kept between
    // parses (grammarTableFor), and what it is built from is these, declEnv and
    // the parents. A new field it reads goes into ruleStamp() too.
    StampedMap<std::string> rules; // grammar token/rule/regex -> pattern
    // …and, for a rule COPIED in from a composed role, the scope it was written
    // in (the role's declEnv): its `<?{ f() }>` sees the role file's imports,
    // not the grammar's. Absent for the type's own rules, whose home is declEnv.
    StampedMap<std::shared_ptr<Env>> ruleHome;
    StampedNames ruleOrder; // rule names in DECLARATION order (proto LTM tie-break)
    StampedMap<std::string> ruleKind; // name -> "token"/"rule"/"regex"
    std::map<std::string, std::tuple<std::string, std::string, int>> rulePod; // name -> (pod, trailing part, line)
    StampedMap<std::vector<std::string>> ruleParams; // name -> positional param var names ($indent…)
    // `multi rule expr(0)` / `multi token pred(3)`: candidates constrained to
    // LITERAL argument values. They share a name, so each is stored in `rules`
    // under a mangled key (name \x1f lit \x1e lit …) and listed here against the
    // plain name, in declaration order. Empty for every grammar that has none.
    StampedMap<std::vector<std::string>> ruleLitCands; // name -> mangled candidate keys
    StampedMap<std::vector<std::string>> ruleLitArgs;  // mangled key -> its literal values
    StampedMap<bool> ruleLitOnly; // names whose candidates are ALL literal (no generic body to fall back on)
    // The last change to any of the above. Stamps only grow, so the latest one
    // stands for all of them.
    uint64_t ruleStamp() const {
        uint64_t s = 0;
        for (uint64_t x : {rules.stamp(), ruleHome.stamp(), ruleOrder.stamp(), ruleKind.stamp(), ruleParams.stamp(),
                           ruleLitCands.stamp(), ruleLitArgs.stamp(), ruleLitOnly.stamp()})
            if (x > s) s = x;
        return s;
    }
    // the table its last parse used (grammarTableFor); read and replaced atomically
    std::shared_ptr<const struct GrammarTable> grammarTable;
    bool isGrammar = false;
    bool isRole = false;
    signed char langRev = -1; // the language revision it was declared under (`.^language-revision`)
    bool isMonitor = false; // `monitor Foo {…}` — per-instance lock around every method call
    bool synthEx = false;   // a built-in exception class made by its first throw (makeTypedEx): its `message` slot is no attribute
    bool unlisted = false;  // a mark's class that classes_ does not have yet (Interpreter::markDied)
    // A `POPULATE` method — Rakudo's name for the routine that runs an object's
    // build plan, and the one a metaclass wraps or supplies to get at every
    // construction (OO::Monitors makes the instance's lock there). Flagged so
    // the construction path can skip the lookup for the classes that have none,
    // which is all of them until a metaclass adds one.
    bool hasPopulate = false;
    std::string repr; // `is repr("CStruct")` — NativeCall native memory layout
    NcLayoutSlot ncLayout; // …and its field offsets, once known (ncFieldOffset)
    std::string ver, auth, api; // :ver<>/:auth<>/:api<> — answered by .^ver/.^auth/.^api
    std::string pod; // `#|` declarator pod (.WHY)
    std::string podTrail; // …its `#=` part alone
    // methods a composing class must implement (role stubs), in the order the
    // first missing one is reported: a role's own stubs as declared, then the
    // requirements of the roles it composes
    std::vector<std::string> requiredMethods;
    // `method loader handles <a b>` — delegated name -> the METHOD to ask for the
    // target object. An attribute's `handles` is in ClassAttr::handles instead.
    std::map<std::string, std::string> methodHandles;
    std::set<std::string> delegatedNames;  // names an attribute `handles` delegates that the class
                                           // does NOT declare itself: the delegation is a method ON
                                           // THE CLASS, so it outranks anything composed from a role
                                           // (a stub, or a role's default implementation)
    std::map<std::string, std::vector<std::string>> requiredMultiSigs; // stubbed MULTI candidates: name -> positional-type sig keys that must each be implemented
    std::set<std::string> doneRoles;
    // the roles a class composed, in `does` order (a role's own roles are in
    // its parent slots) — the 6.e BUILD/TWEAK walk runs their submethods
    std::vector<std::shared_ptr<ClassInfo>> composedRoles;
    // The cycle collector's verdict on this class (Cycle.cpp, cycleClassify):
    // 1 = every attribute, its own, its parents' and its roles', can only
    // hold a value (a native, Int, Str, …), so an instance cannot be on a
    // cycle and needs no tracking; 0 = it can; -1 = not yet decided. Decided
    // at an instance's first release that leaves it alive, and never
    // revisited: a later `augment` that adds a container attribute can only
    // cost collections, never free anything early.
    DecidedOnce<signed char> cycleSafe{-1};
    // a class before 6.e with a 6.e role's BUILD/TWEAK somewhere in its
    // composition (or its ancestry): that role's hooks run as ROLE
    // constructors, not composed (construction checks this before walking)
    bool roleCtorHooks = false;
    // whether the class does Rational (`.new(nu, de)` is then a ratio): -1
    // until the first `.new` asks, then fixed — the answer is a walk of the
    // type's ancestry, and it cannot change once the class is composed
    signed char rationalNew = -1;
    // whether `.new` is the default construction with nothing around it
    // (plainNewClass in ClassLanes.cpp), decided per symbol generation:
    // (generation + 1) << 2 | answer (0 no, 1 plain, 2 plain with checks), 0 = not decided
    mutable DecidedOnce<uint64_t> plainNewKey{0};
    mutable DecidedOnce<uint64_t> plainBlessKey{0};   // …and of its `.bless`
    // …whether a public attribute's accessor may be answered straight after
    // the user-method lookup (plainAccessorClass in Builtins.cpp), the same way
    mutable DecidedOnce<uint64_t> plainAccKey{0};
    // …whether an instance is true for want of a Bool and a Bridge method to
    // ask (Interpreter::boolify): (generation + 1) << 1 | 1, anything else = not known
    mutable DecidedOnce<uint64_t> plainBoolKey{0};
    // …and the default construction's plan for a plain class (PlainFill.h),
    // with the generation + 1 it was last found unchanged under (0: not built)
    mutable PublishedOnce<const struct PlainFill*> plainFill{nullptr};
    mutable PublishedOnce<uint64_t> plainFillKey{0};
    mutable std::vector<std::shared_ptr<const void>> plainFillOwned;   // …and every plan it has had, freed with it
    // …and whether it declares ACCEPTS (typeObjectUserAccepts), the same way
    mutable DecidedOnce<uint64_t> userAcceptsKey{0};
    // Names composed in from a ROLE that are SUBMETHODS. They stay in `methods`
    // so the construction protocol's explicit BUILD/TWEAK walks still find them
    // (Rakudo runs a role's BUILD under 6.e too), but ordinary dispatch hides
    // them from 6.e on. A name the class declares ITSELF is erased again.
    std::set<std::string> roleSubmethods; // names of roles this class/role composes (for ~~ / .does)
    std::set<std::string> roleSubmethodsHidden; // …of those, the ones a 6.e role or class leaves out of .^submethod_table
    Value howObj; // persistent .HOW metaobject — `T.HOW does SomeRole` mixins must stick (Method::Also)
    std::shared_ptr<Env> declEnv; // scope the type was declared in (for evaluating attr defaults)
    std::shared_ptr<Env> perClassEnv; // a role's copy for one class: where its body's `::?CLASS` statements run (RoleBodyPerClass.cpp)
    ClassDecl* decl = nullptr; // the AST declaration (program-lifetime) — carries roleParams for parameterized roles
    // the OTHER declarations of a parametric role group (`role R {}`, `role R[$x] {}`,
    // …), earliest first; this ClassInfo is the latest. `does R[a, b]` picks by arity.
    std::vector<std::shared_ptr<ClassInfo>> roleVariants;
    // the group's DEFAULT candidate: the one declared without a parameter
    // list, else the earliest — whose doc and methods the group answers with
    ClassInfo* roleGroupDefault() {
        if (roleVariants.empty()) return this;
        for (auto& v : roleVariants)
            if (v && v->decl && v->decl->roleParams.empty() && !v->decl->parameterized) return v.get();
        if (decl && decl->roleParams.empty() && !decl->parameterized) return this;
        return roleVariants.front() ? roleVariants.front().get() : this;
    }
    // `role R[$x, %h, Bool :$opt]` composed as `does R[42, %(...), :opt]` — the
    // role's value/type parameters bound to the composition's arguments (name incl.
    // sigil → value). Injected into the scope of the class's methods/submethods so
    // the role body sees them (e.g. Cro::Policy::Timeout[%phase-defaults]).
    std::vector<std::pair<std::string, Value>> roleParamBindings;
    // A type made at RUNTIME by `new_type` is not composed yet: as in Rakudo,
    // a multi added with `.^add_multi_method` joins the method table only when
    // the base `compose` runs (Red's model compose asks `.^can` for a column
    // accessor BEFORE its `nextsame`, and must not see the multis it queued).
    bool awaitingCompose = false;
    bool classRw = false;      // `class C is rw` — what `.^rw` answers
    bool hidden = false;       // `is hidden`: redispatch (nextsame) steps over this class
    mutable signed char shadowsAttrs = -1; // -1 unknown; else attrsShadowed's answer (AttrLayout.h)
    std::vector<std::string> hides; // `hides Parent`: …and over that parent, for this class's invocants
    std::vector<std::pair<std::string, Value>> pendingMultis;
    // `state` inside a COMPOSED ROLE method belongs to the composition, not to the
    // role: two classes doing the same role each get their own slot. The Callable
    // is shared (it carries a once_flag and the native-call caches, so it must not
    // be copied), so the per-class env lives here, keyed by it. Empty for all but
    // the few role methods that declare `state`.
    std::map<const Callable*, std::shared_ptr<Env>> roleStateEnvs;

    // `is also<alias>` (Method::Also) on a DISPATCHER method inside a ROLE: Rakudo
    // adds the alias not to the role but to every class that composes it, in
    // AliasableRoleHOW.specialize — and only for a proto/multi group (the
    // `is_dispatcher` guard), never a plain method. rakupp records (real name →
    // alias names) here when the role's method trait runs; the composition loop
    // points each alias at the multi group it copied into the consumer. Empty for
    // the vast majority of roles, which carry no `is also`.
    std::map<std::string, std::vector<std::string>> alsoRoleAliases;

    // Does this class do a role named `rn` — directly, transitively via a
    // composed role, or through a parent? (A role also "does" itself.)
    bool doesRole(const std::string& rn) const {
        if (isRole && name == rn) return true;
        if (doneRoles.count(rn)) return true;
        if (parent && parent->doesRole(rn)) return true;
        for (auto& p : extraParents) if (p && p->doesRole(rn)) return true;
        return false;
    }

    // Does `f` hold for this class or any ancestor — through EVERY parent, not
    // only the first? `class D does Iterable is Exception` puts the role in the
    // `parent` slot and Exception among the extras, so a walk up `parent` alone
    // never met Exception, and `die D.new` came out an X::AdHoc (Text::CSV).
    template <class F> bool anyAncestor(const F& f) const {
        if (f(this)) return true;
        if (parent && parent->anyAncestor(f)) return true;
        for (auto& p : extraParents) if (p && p->anyAncestor(f)) return true;
        return false;
    }
    bool isException() const {
        return anyAncestor([](const ClassInfo* c) { return c->name == "Exception" || c->nativeParent == "Exception"; });
    }

    // Ordinary method dispatch: like findMethod, but a SUBMETHOD is visible only
    // on the class that declares it — `class C is P {}` does not get P's
    // submethods. findMethod itself still inherits them, because the object
    // construction path deliberately walks the whole hierarchy calling each
    // class's BUILD and TWEAK, which are submethods and must keep being found.
    // `roleSubs`: does a submethod composed from a ROLE stay visible on the
    // consuming class? Yes up to 6.d — composition flattens the role into the
    // class. Since 6.e submethods are NOT composed, and only a class-qualified
    // `$obj.Role::name` call reaches them.
    // `owner` (if given) receives the ClassInfo the method was found in, exactly as
    // findMethod's does — so a caller that resolves here can hand the result to
    // invokeMethodChain instead of making it walk the MRO a second time.
    Value* findMethodForCall(const std::string& m, bool roleSubs = true, ClassInfo** owner = nullptr) {
        auto it = methods.find(m);
        if (it != methods.end()) {
            if (!roleSubs && roleSubmethods.count(m)) return nullptr; // 6.e: not composed
            if (owner) *owner = this;
            return &it->second;
        }
        // A PUBLIC attribute of this class is a generated accessor method of
        // its own, and it hides a parent's method of the same name (`our $.bar`
        // in the parent, `has $.bar` here): answer "none" so the call takes
        // the accessor, rather than inheriting past it.
        if (!isRole)
            for (auto& at : attrs)
                if (at.pub && at.name == m) { if (owner) *owner = nullptr; return nullptr; }
        // A submethod reached through a real ancestor CLASS is never inherited.
        auto inherited = [&](ClassInfo* c) -> Value* {
            if (!c) return nullptr;
            Value* r = c->findMethodForCall(m, roleSubs, owner);
            if (r && r->code() && (!c->isRole || !roleSubs)) {
                if (r->code()->ci().isSubmethod) return nullptr;
                // …and a `multi submethod` group is no more inheritable
                if (r->code()->ci().isMultiDispatcher && !r->code()->cold().candidates.empty()) {
                    bool allSub = true;
                    for (auto& cd : r->code()->cold().candidates)
                        if (!cd.code() || !cd.code()->ci().isSubmethod) { allSub = false; break; }
                    if (allSub) return nullptr;
                }
            }
            return r;
        };
        // More than one CLASS parent: the classes are searched in C3 order,
        // as `.^mro` lists them (`C4 is C2 is C1`, both `is C0`, takes C1's
        // method before C0's, where a depth-first walk found C0's via C2)
        if (!isRole && multiClassParents()) return findInC3(m, owner, true, roleSubs);
        if (Value* r = inherited(parent.get())) return r;
        for (auto& p : extraParents) if (Value* r = inherited(p.get())) return r;
        if (owner) *owner = nullptr;
        return nullptr;
    }
    bool multiClassParents() const {
        for (auto& p : extraParents) if (p && !p->isRole) return true;
        return false;
    }
    // Every class of the ancestry in C3 order (`.^mro`), each followed by the
    // roles it does (those spliced into its parent slot, then its sibling
    // roles): the order `.*`, `.can` and the attribute walks go through.
    std::vector<ClassInfo*> c3WithRoles() {
        std::vector<ClassInfo*> out;
        auto put = [&](ClassInfo* k) { if (k && std::find(out.begin(), out.end(), k) == out.end()) out.push_back(k); };
        for (ClassInfo* k : c3Order(this)) {
            put(k);
            k->eachRole([&](ClassInfo* r) { put(r); return false; });
        }
        return out;
    }
    // The roles this class or role does, theirs right after each, until `f`
    // answers true. The first `does` sits in the parent slot, the others among
    // the extra parents, whatever classes are there with them.
    template <class F> bool eachRole(const F& f) {
        auto visit = [&](ClassInfo* r) { return r && r->isRole && (f(r) || r->eachRole(f)); };
        if (visit(parent.get())) return true;
        for (auto& r : extraParents) if (visit(r.get())) return true;
        return false;
    }
    // The C3 search behind both lookups: this class's roles (a method of its own
    // the caller has looked for), then each class past this one, with the
    // roles it does, for a method of its own (its parents come later in the
    // order). `forCall`: findMethodForCall's rules, a class's submethods not
    // inherited and its public attribute's accessor passed over.
    Value* findInC3(const std::string& m, ClassInfo** owner, bool forCall, bool roleSubs) {
        auto take = [&](ClassInfo* k, bool role) -> Value* {
            auto it = k->methods.find(m);
            if (it == k->methods.end()) return nullptr;
            Value* r = &it->second;
            if (forCall && r->code() && (!role || !roleSubs)) {
                if (r->code()->ci().isSubmethod) return nullptr;
                if (r->code()->ci().isMultiDispatcher && !r->code()->cold().candidates.empty()) {
                    bool allSub = true;
                    for (auto& cd : r->code()->cold().candidates)
                        if (!cd.code() || !cd.code()->ci().isSubmethod) { allSub = false; break; }
                    if (allSub) return nullptr;
                }
            }
            if (forCall && role && !roleSubs && k->roleSubmethods.count(m)) return nullptr;
            if (owner) *owner = k;
            return r;
        };
        Value* found = nullptr;
        auto inRole = [&](ClassInfo* r) { return (found = take(r, true)) != nullptr; };
        if (eachRole(inRole)) return found;
        const std::vector<ClassInfo*>& lin = c3Order(this);
        for (size_t i = 1; i < lin.size(); i++) {
            ClassInfo* k = lin[i];
            if (forCall) {
                bool accessor = false;
                for (auto& at : k->attrs) if (at.pub && at.name == m) { accessor = true; break; }
                if (accessor) continue;
            }
            if (Value* r = take(k, false)) return r;
            if (k->eachRole(inRole)) return found;
        }
        if (owner) *owner = nullptr;
        return nullptr;
    }
    Value* findMethod(const std::string& m) { return findMethod(m, nullptr); }
    // Is `m` answered by a `handles` (an attribute's or a method's) named here or
    // above, before any class that declares `m` itself? Such a method is in no
    // table: an operator that asks an object for `Numeric`, `Bool`, `Stringy` or
    // `gist` asks this too, and then calls it by name. (`handles *` is only a
    // fallback, which an operator does not reach.)
    bool delegates(const std::string& m) const {
        for (auto& a : attrs)
            for (auto& h : a.handles) if (h == m) return true;
        if (methodHandles.count(m)) return true;
        if (methods.count(m)) return false;
        if (parent && parent->delegates(m)) return true;
        for (auto& p : extraParents) if (p && p->delegates(m)) return true;
        return false;
    }
    // `owner` (if given) receives the ClassInfo the method was found in — used to seed
    // the next method (that class's parent) for callsame/nextsame.
    Value* findMethod(const std::string& m, ClassInfo** owner) {
        auto it = methods.find(m);
        if (it != methods.end()) { if (owner) *owner = this; return &it->second; }
        if (!isRole && multiClassParents()) return findInC3(m, owner, false, true);   // (as findMethodForCall)
        if (parent) { if (Value* r = parent->findMethod(m, owner)) return r; }
        for (auto& p : extraParents) if (p) { if (Value* r = p->findMethod(m, owner)) return r; }
        if (owner) *owner = nullptr;
        return nullptr;
    }
    const std::string* findRule(const std::string& n) const {
        auto it = rules.find(n);
        if (it != rules.end()) return &it->second;
        if (parent) if (const std::string* r = parent->findRule(n)) return r;
        // sibling roles land in extraParents and carry rules too (see the
        // grammar collect walk) — without this a grammar composing two roles
        // answered "not a grammar" for every rule of the second one
        for (auto& p : extraParents) if (p) if (const std::string* r = p->findRule(n)) return r;
        return nullptr;
    }
    const std::vector<std::string>* findRuleParams(const std::string& n) const {
        auto it = ruleParams.find(n);
        if (it != ruleParams.end()) return &it->second;
        if (parent) if (auto* r = parent->findRuleParams(n)) return r;
        for (auto& p : extraParents) if (p) if (auto* r = p->findRuleParams(n)) return r;
        return nullptr;
    }
    // Install one declared grammar rule, as the interpreter and a binary's class
    // registration both do. A `multi token NAME(0)` candidate goes under a mangled
    // key (NAME \x1f lit \x1e lit …, a name the parser never makes) listed against
    // NAME in declaration order; the plain name must resolve to SOMETHING, or
    // `<e(3)>` is an unknown subrule before dispatch ever runs, so the first
    // candidate's body stands in, reached only when no generic one is declared.
    void installRule(const std::string& name, const std::string& pattern, const std::string& kind,
                     const std::vector<std::string>& params, const std::vector<std::string>& lits) {
        if (!lits.empty()) {
            std::string key = name; key += '\x1f';
            for (size_t i = 0; i < lits.size(); i++) { if (i) key += '\x1e'; key += lits[i]; }
            rules[key] = pattern; ruleKind[key] = kind; ruleLitArgs[key] = lits;
            std::vector<std::string> cands = ruleLitCands.value(name);
            if (std::find(cands.begin(), cands.end(), key) == cands.end()) { cands.push_back(key); ruleLitCands[name] = cands; }
            if (!rules.count(name)) { rules[name] = pattern; ruleKind[name] = kind; ruleOrder.push_back(name); ruleLitOnly[name] = true; }
            return;
        }
        rules[name] = pattern; ruleKind[name] = kind;
        ruleLitOnly.erase(name);   // a generic candidate: the group has a fallback body
        if (!params.empty()) ruleParams[name] = params; else ruleParams.erase(name);
        if (std::find(ruleOrder.begin(), ruleOrder.end(), name) == ruleOrder.end()) ruleOrder.push_back(name);
    }
    const std::vector<std::string>* findRuleLitCands(const std::string& n) const {
        auto it = ruleLitCands.find(n);
        if (it != ruleLitCands.end()) return &it->second;
        if (parent) if (auto* r = parent->findRuleLitCands(n)) return r;
        for (auto& p : extraParents) if (p) if (auto* r = p->findRuleLitCands(n)) return r;
        return nullptr;
    }
    const ClassAttr* findAttr(std::string_view n) const {
        for (auto& a : attrs) if (a.name == n) return &a;
        if (parent) { if (const ClassAttr* r = parent->findAttr(n)) return r; }
        for (auto& p : extraParents) if (p) { if (const ClassAttr* r = p->findAttr(n)) return r; }
        return nullptr;
    }
    // Where an instance of this class keeps `at`, an attribute `owner`
    // declares (Interpreter::runAttrDefaults decides it): under "Owner\x01name"
    // when a more-derived class declares the name too, whatever its sigil
    // (`class B is A { has %.data }` over A's `has @.data`); under its sigil
    // twin "@name" when `owner` declares the name with another sigil too
    // (`has @.x; has $!x`); otherwise under the name itself.
    const std::string& attrSlot(const ClassInfo* owner, const ClassAttr& at, std::string& buf) const {
        bool shadowed = false;
        const ClassInfo* c = this;
        for (; c && c != owner; c = c->parent.get())
            for (auto& a : c->attrs)
                if (a.name == at.name) { shadowed = true; break; }
        if (!c) return at.name;   // inherited through a SECOND parent: the bare name
        if (shadowed) { buf = owner->name + "\x01" + at.name; return buf; }
        if (at.sigil != '$')
            for (auto& a : owner->attrs)
                if (a.sigil != at.sigil && a.name == at.name) { buf = std::string(1, at.sigil) + at.name; return buf; }
        return at.name;
    }
    // The attribute the generated accessor `.n` reads, and its slot (attrSlot).
    // It is the most-derived PUBLIC declaration: a subclass's private `$!n`
    // does not hide its parent's `$.n`. `from`, an ancestor, starts the search
    // there instead, for the qualified `$o.A::n`.
    const ClassAttr* findAccessorAttr(const std::string& n, const std::string*& key, std::string& buf,
                                      const ClassInfo* from = nullptr) const {
        for (const ClassInfo* c = this; c; c = c->parent.get()) {
            if (c == from) from = nullptr;
            if (from) continue;
            for (auto& a : c->attrs)
                if (a.pub && a.name == n) { key = &attrSlot(c, a, buf); return &a; }
        }
        if (from) return nullptr;
        // one inherited through a SECOND parent sits under its bare name
        for (const ClassInfo* c = this; c; c = c->parent.get())
            for (auto& p : c->extraParents)
                if (p) if (const ClassAttr* r = p->findAccessorAttr(n, key, buf)) { key = &r->name; return r; }
        return nullptr;
    }
};

struct ObjectData {
    std::shared_ptr<ClassInfo> cls;
    AttrTable attrs;
    // The rare parts, behind one pointer allocated on first use, so the objects
    // that have neither (nearly all of them) carry 8 bytes where they carried
    // 24, and an 80-byte Value before that:
    //   boxed — for a `but`/`does` mixin over a non-object base (`5 but Role`,
    //     `{} does R`) the original value, to which the object delegates
    //     coercions, operators and unfound methods; and for a class deriving a
    //     built-in (`class D is Int`);
    //   monitorLock — a `monitor` instance's reentrant lock, held around every
    //     method call (created by invokeMethod's guard). Reentrant, so a monitor
    //     method calling another method on self does not deadlock — OO::Monitors'
    //     semantics, native.
    // The block is published by a compare-and-swap: the first monitor call may
    // come from two threads at once. Copying an ObjectData copies the block, the
    // boxed value with it and the lock shared, as the two fields were copied.
    struct Cold {
        Value boxed;
        std::shared_ptr<std::recursive_mutex> monitorLock;
    };
    struct ColdSlot {
        std::atomic<Cold*> p{nullptr};
        ColdSlot() = default;
        ColdSlot(const ColdSlot& o) {
            if (const Cold* c = o.get()) p.store(new Cold(*c), std::memory_order_relaxed);
        }
        ColdSlot& operator=(const ColdSlot& o) {
            if (this != &o) {
                const Cold* c = o.get();
                delete p.exchange(c ? new Cold(*c) : nullptr, std::memory_order_acq_rel);
            }
            return *this;
        }
        ColdSlot(ColdSlot&& o) noexcept : p(o.p.exchange(nullptr, std::memory_order_relaxed)) {}
        ColdSlot& operator=(ColdSlot&& o) noexcept {
            if (this != &o) delete p.exchange(o.p.exchange(nullptr, std::memory_order_relaxed), std::memory_order_acq_rel);
            return *this;
        }
        ~ColdSlot() { delete p.load(std::memory_order_relaxed); }
        Cold* get() const { return p.load(std::memory_order_acquire); }
        Cold& make() {
            Cold* c = get();
            if (c) return *c;
            Cold* mine = new Cold();
            if (p.compare_exchange_strong(c, mine, std::memory_order_acq_rel, std::memory_order_acquire)) return *mine;
            delete mine;
            return *c;
        }
    } cold;
    Value& boxed() { return cold.make().boxed; }
    const Value& boxed() const {
        static const Value kNone;
        const Cold* c = cold.get();
        return c ? c->boxed : kNone;
    }
    const Value* boxedIfAny() const { const Cold* c = cold.get(); return c ? &c->boxed : nullptr; }
    std::shared_ptr<std::recursive_mutex>& monitorLockM() { return cold.make().monitorLock; }
    bool hasBoxed = false;
};

// An object's block: the body, then the ValueHash its attributes are kept in
// (makePayload, Ref.h; AttrTable)
inline std::size_t objectTailSize() noexcept { return sizeof(ValueHash); }
inline void objectAdoptTail(ObjectData& od, void* tail) noexcept {
    od.attrs.x_ = ::new (tail) ValueHash();
    od.attrs.inBody_ = true;
}
inline std::size_t objectTailOf(const ObjectData& od) noexcept { return od.attrs.inBody_ ? sizeof(ValueHash) : 0; }

// Collapsing a junction to a Bool, SHORT-CIRCUITING. Feed one eigenstate's
// verdict at a time and stop as soon as `done()` says the remaining eigenstates
// cannot change the answer — which is what Rakudo does (an `any` whose first
// eigenstate matches never looks at the rest: a 2000-wide junction answers in
// 1.8us where the full sweep takes 116us) and what the spec permits, since both
// autothread order and short-circuiting are explicitly undefined.
//
//   any   settles True  on the first true    all   settles False on the first false
//   none  settles False on the first true    one   settles False on the SECOND true
//
// `one` must NOT stop at the first true — `one(1, 1)` is False, and only a
// second true proves it. Nothing settles `one` or `none` TRUE early, and
// nothing settles `all` true early: those verdicts need the whole list.
//
// `all` is deliberately `!sawFalse` rather than a count comparison. Every one of
// these loops used to read `t == total` with `total` counted INSIDE the loop, and
// under an early exit that is trivially true — the trap this type exists to make
// unreachable. The empty junction falls out right: all() and none() are True,
// any() and one() are False.
// The kind is resolved ONCE here, not per eigenstate: `done()` is called on every
// pass, and comparing `enumName` against string literals inside the loop would
// charge each eigenstate for what the junction already knows.
struct JunctionCollapse {
    enum Kind { Any, All, One, None } kind;
    int trues = 0;
    bool sawFalse = false;
    explicit JunctionCollapse(const std::string& k)
        : kind(k == "any" ? Any : k == "all" ? All : k == "one" ? One : None) {}
    void feed(bool m) { if (m) trues++; else sawFalse = true; }
    bool done() const {
        switch (kind) {
            case Any: case None: return trues > 0;
            case All:            return sawFalse;
            case One:            return trues > 1;
        }
        return false;
    }
    bool verdict() const {
        switch (kind) {
            case Any:  return trues > 0;
            case All:  return !sawFalse;
            case None: return trues == 0;
            case One:  return trues == 1;
        }
        return false;
    }
};

} // namespace rakupp
