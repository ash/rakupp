// ValueHash — the hash payload behind `Value.hash` (and the method/attr
// tables): a compact, insertion-ordered hash map in the perl 5 mold
// (docs/dev/findings/engines/PERL5-TECHNIQUES.md, item 6).
//
// What it fixes: the payload used to be std::map<std::string, Value> — a
// red-black tree, O(log n) per touch with a full string comparison at every
// level and a 344-byte Value in every node. Perl computes a key's hash once,
// stores it beside the key, and compares hashes before bytes; lookups are
// O(1) probes that usually decide on a single integer compare.
//
// Layout (Python-dict style): entries live densely in insertion order; a
// separate power-of-two index of slot numbers does the probing. Two contracts
// carried over from std::map that the interpreter genuinely relies on:
//
//   * REFERENCE STABILITY. rtIndexRef and the lvalue paths hold `Value&`
//     into the payload across further inserts (autovivification). Entries
//     therefore live in a ChunkList (below: an append never moves existing
//     elements) and erase only marks — an entry is never moved or destroyed until
//     clear(). A long-lived hash that churns keys carries its tombstones;
//     that is the price of stable references, same as perl's lazy deletes.
//
//   * ITERATION over a `pair<const std::string, Value>` shape — `kv.first`,
//     `it->second` — skipping dead entries, in insertion order. (Sorted
//     output — gist/raku — sorts explicitly at the printing site, which is
//     what Rakudo does; iteration order itself is spec-unordered.)
//
// The converting constructor from std::map preserves the map's sorted order
// as insertion order, so the deliberate sorted locals (Capture nameds and
// friends) keep their semantics when copied into a payload.
#pragma once

#include "IntOps.h"
#include "SlabPool.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace rakupp {

// A list whose elements never move once constructed (VALUEHASH-SMALL-PLAN.md):
// the one guarantee ValueHash took std::deque for. Storage is a run of chunks:
// a first chunk of `cap0_` elements — 4 by default, or exactly what reserve()
// asked for (an object's attribute count: five attributes were given eight
// entries when it was rounded to a power of two) — and then chunks of
// `(1 << shift_) << k`, each twice the one before. libc++'s deque block
// is 4 KB whatever the element, which is 24 entries of 168 bytes: every hash
// that received one key paid for 24, and every object's attribute table is a
// hash. The first chunk's pointer lives inline and later ones in `more_`,
// which a hash never allocates until it outgrows its first chunk.
template <class T>
class ChunkList {
    T* first_ = nullptr;
    std::vector<T*> more_;   // chunks 1, 2, … (chunk k holds cap0 << k elements)
    size_t n_ = 0;
    unsigned shift_ = 2;     // log2 of the later chunks' base, 1 << shift_ >= cap0_
    uint32_t cap0_ = 4;      // the first chunk's capacity (in shift_'s padding)

    // element i lives in the first chunk below cap0_, else in chunk k >= 1 at
    // offset o, where with j = i - cap0_ chunk k starts at j = base * (2^k - 2):
    // k = floor(log2(j / base + 2)). With cap0_ == base that is the layout of
    // one geometric run from the first chunk.
    void locate(size_t i, size_t& k, size_t& o) const {
        if (i < cap0_) { k = 0; o = i; return; }
        const size_t j = i - cap0_;
        const size_t q = (j >> shift_) + 2;
        k = 63 - (size_t)clzll((unsigned long long)q);
        o = j - (((size_t(1) << k) - 2) << shift_);
    }
    size_t capOf(size_t k) const { return k == 0 ? cap0_ : size_t(1) << (shift_ + k); }
    T* chunk(size_t k) const { return k == 0 ? first_ : more_[k - 1]; }
    // A chunk of up to SlabPool's largest block comes from the thread's slab
    // (an object's attributes, a small hash's first entries): the allocator
    // was a malloc and a free per object made, and per small hash.
    static T* allocChunk(size_t cap) { return static_cast<T*>(SlabPool::alloc(cap * sizeof(T))); }
    void release() {
        for (size_t i = n_; i-- > 0; ) (*this)[i].~T();
        if (first_) SlabPool::dealloc(first_, capOf(0) * sizeof(T));
        for (size_t k = 0; k < more_.size(); k++) SlabPool::dealloc(more_[k], capOf(k + 1) * sizeof(T));
        first_ = nullptr; more_.clear(); n_ = 0;
    }

public:
    ChunkList() = default;
    ChunkList(const ChunkList&) = delete;
    ChunkList& operator=(const ChunkList&) = delete;
    ChunkList(ChunkList&& o) noexcept
        : first_(o.first_), more_(std::move(o.more_)), n_(o.n_), shift_(o.shift_), cap0_(o.cap0_) {
        o.first_ = nullptr; o.more_.clear(); o.n_ = 0;
    }
    ChunkList& operator=(ChunkList&& o) noexcept {
        if (this != &o) {
            release();
            first_ = o.first_; more_ = std::move(o.more_); n_ = o.n_; shift_ = o.shift_; cap0_ = o.cap0_;
            o.first_ = nullptr; o.more_.clear(); o.n_ = 0;
        }
        return *this;
    }
    ~ChunkList() { release(); }

    size_t size() const { return n_; }
    // The elements in order as runs of contiguous storage, f(first, count),
    // until f answers false: a scan without locate()'s arithmetic per element.
    template <class F>
    void runs(F&& f) const {
        size_t left = n_;
        for (size_t k = 0; left; k++) {
            const size_t cap = capOf(k);
            const size_t m = left < cap ? left : cap;
            if (!f(static_cast<const T*>(chunk(k)), m)) return;
            left -= m;
        }
    }
    T& operator[](size_t i) { size_t k, o; locate(i, k, o); return chunk(k)[o]; }
    const T& operator[](size_t i) const { size_t k, o; locate(i, k, o); return chunk(k)[o]; }
    T& back() { return (*this)[n_ - 1]; }
    void clear() { release(); }
    // Size the FIRST chunk for exactly `n` elements — only before anything is
    // stored; later chunks grow from the power of two at or above it.
    void reserve(size_t n) {
        if (n_ || first_ || n == 0) return;
        if (n > (size_t(1) << 20)) n = size_t(1) << 20;
        unsigned s = 0;
        while ((size_t(1) << s) < n) s++;
        shift_ = s;
        cap0_ = (uint32_t)n;
    }
    template <class... A>
    T& emplace_back(A&&... a) {
        size_t k, o;
        locate(n_, k, o);
        if (o == 0) {                       // the first element of a new chunk
            const size_t cap = capOf(k);
            if (k == 0) { if (!first_) first_ = allocChunk(cap); }
            else if (more_.size() < k) more_.push_back(allocChunk(cap));
        }
        T* p = chunk(k) + o;
        ::new (static_cast<void*>(p)) T(std::forward<A>(a)...);
        n_++;
        return *p;
    }
};

class ValueHash {
public:
    using value_type = std::pair<const std::string, Value>;

private:
    // Entry: the exposed pair (const key — nobody may rewrite a key in
    // place, the index holds its hash) plus the bookkeeping beside it. A key's
    // hash is 63 bits (hashKey), and the top bit of `h` marks the entry dead
    // (erase): a dead entry's `h` therefore equals no key's, so a scan's hash
    // compare is its liveness test too. Was a bool beside it: 120 bytes an
    // entry, 112 now.
    static constexpr uint64_t kDead = 1ull << 63;
    struct Entry {
        std::pair<const std::string, Value> kv;
        uint64_t h;
        Entry(std::string k, Value v, uint64_t hh)
            : kv(std::move(k), std::move(v)), h(hh) {}
        bool dead() const { return (h & kDead) != 0; }
    };

    static constexpr int32_t EMPTY = -1;
    static constexpr int32_t TOMB  = -2;

    // Insertion order; holes stay (dead flag). The entries live in `own_`, and
    // every access goes there. Once something ALIASES one of them — a Pair that
    // a plain Hash hands out holds the hash's own container, as Rakudo's do —
    // the generation (Cold::gen) the aliases co-own (aliasOf). It stays EMPTY while
    // the hash holds its entries: a clear, an assignment or the hash's own end
    // hands them over to it (retireEntries) and lets it go when its last alias
    // does, so a Pair taken before `%h = ()` keeps its container, and nothing
    // piles up for a hash that is refilled in a loop.
    //
    // Taking the generation therefore moves nothing and leaves `own_` as every
    // reader sees it. It used to move the entries into the generation there and
    // then, which made handing out a Pair a WRITE to the hash: two threads
    // reading one shared hash with `.pairs` both moved it, the second moving an
    // emptied list — the hash read as `{}`, or its Pairs pointed into a list
    // already freed — and a thread iterating a hash (`run` reading %*ENV) while
    // another took its first Pair read the list mid-move (issue #193).
    ChunkList<Entry> own_;
    // The rare parts, behind one pointer a plain hash never allocates: the
    // aliases' generation (`gen`, made once under genMutex() and published by
    // `genPub`: a thread that sees the flag set sees gen — aliasOf,
    // entriesAliased) and an object-keyed hash's original keys (below). They
    // were 48 bytes inline in every hash, and so in every object's attribute
    // table. The block itself is made under genMutex() too, and published by
    // its pointer, because the readers that make a generation may be several.
    struct Cold {
        std::shared_ptr<ChunkList<Entry>> gen;
        std::atomic<bool> genPub{false};
        std::map<std::string, Value> objKeys;
    };
    std::atomic<Cold*> cold_{nullptr};
    Cold* cold() const { return cold_.load(std::memory_order_acquire); }
    Cold& coldMake() {
        if (Cold* c = cold()) return *c;
        std::lock_guard<std::mutex> lk(genMutex());
        if (Cold* c = cold_.load(std::memory_order_relaxed)) return *c;
        Cold* c = new Cold();
        cold_.store(c, std::memory_order_release);
        return *c;
    }
    ChunkList<Entry>& E() { return own_; }
    const ChunkList<Entry>& E() const { return own_; }
    void retireEntries() {
        Cold* c = cold();
        if (c && c->gen) {   // the entries leave with the generation, which keeps them while a Pair does
            *c->gen = std::move(own_);
            c->gen.reset();
            c->genPub.store(false, std::memory_order_relaxed);
        }
        own_.clear();
    }
    static std::mutex& genMutex() { static std::mutex m; return m; }
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((noinline))
#endif
    void makeGeneration() {
        Cold& c = coldMake();
        std::lock_guard<std::mutex> lk(genMutex());
        if (c.genPub.load(std::memory_order_relaxed)) return;   // another thread made it while we waited
        c.gen = std::make_shared<ChunkList<Entry>>();
        c.genPub.store(true, std::memory_order_release);
    }
    std::vector<int32_t> index_;   // power-of-two probe table of entry numbers
    size_t live_ = 0;              // entries not dead
    size_t used_ = 0;              // index slots not EMPTY (live + tombstones)
    // An OBJECT-KEYED hash (`my %h{Mu}`) subscripts by an object, and the
    // payload is keyed by strings — so `%h.keys` handed back the STRINGIFICATION
    // and the original was gone. `.print(…) for %connections.keys` then called
    // .print on a stringified socket (Log::Timeline), and
    // `keys.first(* eqv [1,2,3])` matched nothing (CBOR::Simple). The originals
    // live HERE rather than on the stored value, because the lvalue path hands
    // back a slot pointer the caller overwrites — and here they travel with the
    // payload's shared_ptr, so every copy of the Value sees them. Empty, and
    // never touched, for an ordinary string-keyed hash (Cold::objKeys).

    // (a string_view hashes as the std::string of its text does: [string.view.hash])
    static uint64_t hashKey(std::string_view k) { return std::hash<std::string_view>{}(k) & ~kDead; }

public:
    // The object a key was subscripted with, when this hash is object-keyed.
    void setObjKey(const std::string& k, const Value& v) { coldMake().objKeys[k] = v; }
    const Value* objKey(const std::string& k) const {
        const Cold* c = cold();
        if (!c) return nullptr;
        auto it = c->objKeys.find(k);
        return it == c->objKeys.end() ? nullptr : &it->second;
    }
    bool hasObjKeys() const { const Cold* c = cold(); return c && !c->objKeys.empty(); }

private:

    size_t mask() const { return index_.size() - 1; }

    void rehash(size_t want) {
        size_t cap = 8;
        while (cap < want * 2) cap <<= 1;
        index_.assign(cap, EMPTY);
        used_ = 0;
        ChunkList<Entry>& es = E();
        for (size_t i = 0; i < es.size(); i++) {
            if (es[i].dead()) continue;
            size_t s = es[i].h & mask();
            while (index_[s] != EMPTY) s = (s + 1) & mask();
            index_[s] = (int32_t)i;
            used_++;
        }
    }

    // A hash of at most kSmall entries has no index (VALUEHASH-SMALL-PLAN step
    // 4): its lookups scan the entries, comparing the stored hash before the
    // key, which costs about what a probe does at this size and spares most
    // objects' attribute tables — and every small hash — the index's
    // allocation. (At 8 a lookup of the 7th key measured +14%.) The
    // index is built the first time an insert would pass kSmall entries, and
    // stays until clear().
    static constexpr size_t kSmall = 4;

    // The entry holding `key`, or -1; *insertAt as findSlot gives it (SIZE_MAX
    // for a hash with no index). The probe comes first and the scan is out of
    // line, so an indexed hash's lookup costs what it did before.
    int32_t findEntry(std::string_view key, uint64_t h, size_t* insertAt = nullptr) const {
        if (!index_.empty()) {
            int32_t s = findSlot(key, h, insertAt);
            return s < 0 ? -1 : index_[s];
        }
        if (insertAt) *insertAt = SIZE_MAX;
        return E().size() ? scanSmall(key, h) : -1;
    }
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((noinline))
#endif
    int32_t scanSmall(std::string_view key, uint64_t h) const {
        int32_t found = -1;
        size_t base = 0;
        E().runs([&](const Entry* p, size_t m) {
            for (size_t j = 0; j < m; j++)
                if (p[j].h == h && p[j].kv.first == key) { found = (int32_t)(base + j); return false; }   // (a dead h has kDead)
            base += m;
            return true;
        });
        return found;
    }

    // The probe slot holding `key`, or the first insertable slot (EMPTY or
    // the earliest tombstone on the path) when absent.
    int32_t findSlot(std::string_view key, uint64_t h, size_t* insertAt = nullptr) const {
        if (index_.empty()) { if (insertAt) *insertAt = SIZE_MAX; return -1; }
        size_t s = h & mask();
        size_t firstTomb = SIZE_MAX;
        for (;;) {
            int32_t e = index_[s];
            if (e == EMPTY) {
                if (insertAt) *insertAt = firstTomb != SIZE_MAX ? firstTomb : s;
                return -1;
            }
            if (e == TOMB) {
                if (firstTomb == SIZE_MAX) firstTomb = s;
            }
            else if (E()[e].h == h && E()[e].kv.first == key)
                return (int32_t)s;
            s = (s + 1) & mask();
        }
    }

    Value& insertNew(std::string_view key, uint64_t h, Value v, size_t slot) {
        if (index_.empty() && E().size() < kSmall) {   // still small: no index to keep
            ChunkList<Entry>& es = E();
            es.emplace_back(std::string(key), std::move(v), h);
            live_++;
            return es.back().kv.second;
        }
        if (index_.empty() || (used_ + 1) * 4 > index_.size() * 3) {
            // Sized for the entries that are THERE, dead ones included. A
            // hash whose keys come and go keeps an entry for every key it
            // held (they do not move: reference stability, above), and an
            // index sized for the ten live ones filled with tombstones every
            // few inserts, each rehash a walk of the whole list: 200,000
            // keys through a hash of ten cost 23 Gi. This way a rehash is
            // paid for by as many inserts as it has entries to walk.
            rehash(std::max(live_ + 1, E().size() / 4));
            size_t s2;
            findSlot(key, h, &s2);
            slot = s2;
        }
        ChunkList<Entry>& es = E();
        es.emplace_back(std::string(key), std::move(v), h);
        if (index_[slot] == EMPTY) used_++;   // a tombstone reused does not grow `used_`
        index_[slot] = (int32_t)(es.size() - 1);
        live_++;
        return es.back().kv.second;
    }

public:
    ValueHash() = default;
    ValueHash(const ValueHash& o) { *this = o; }
    ValueHash& operator=(const ValueHash& o) {
        if (this == &o) return *this;
        retireEntries(); index_.clear(); live_ = used_ = 0;
        const ChunkList<Entry>& oe = o.E();
        E().reserve(o.live_);   // one right-sized first chunk for the copy
        for (size_t i = 0; i < oe.size(); i++)
            if (!oe[i].dead()) (*this)[oe[i].kv.first] = oe[i].kv.second;
        // …and the objects its keys were (`my %c{K} = %o` kept "(K)", a Str)
        if (Cold* c = cold()) c->objKeys.clear();
        if (const Cold* oc = o.cold())
            for (const auto& kv : oc->objKeys)
                if (count(kv.first)) coldMake().objKeys.insert(kv);
        return *this;
    }
    // A hash that ends while a Pair still holds one of its entries hands the
    // entries to the generation, as a clear does (retireEntries)
    ~ValueHash() {
        Cold* c = cold_.load(std::memory_order_relaxed);
        if (c && c->gen) *c->gen = std::move(own_);
        delete c;
    }
    // (the moves take the other hash's cold block whole: its generation, its
    // flag and its object keys, as they took the three fields)
    ValueHash(ValueHash&& o) noexcept
        : own_(std::move(o.own_)), cold_(o.cold_.exchange(nullptr, std::memory_order_relaxed)),
          index_(std::move(o.index_)), live_(o.live_), used_(o.used_) {
        o.index_.clear();
        o.live_ = o.used_ = 0;
    }
    ValueHash& operator=(ValueHash&& o) noexcept {
        if (this == &o) return *this;
        retireEntries();   // this hash's own entries go to its aliases, if any hold them
        own_ = std::move(o.own_);
        delete cold_.exchange(o.cold_.exchange(nullptr, std::memory_order_relaxed), std::memory_order_acq_rel);
        index_ = std::move(o.index_);
        o.index_.clear();
        live_ = o.live_; used_ = o.used_;
        o.live_ = o.used_ = 0;
        return *this;
    }
    // `*this = o`, where o is nobody else's and is done with: its entries are
    // moved in. What this hash's cold block says of the container stays.
    void takeEntries(ValueHash&& o) {
        if (cold() || o.cold()) { *this = static_cast<const ValueHash&>(o); return; }
        *this = std::move(o);
    }
    // Bridge from the deliberate sorted locals: sorted order becomes
    // insertion order, so downstream iteration keeps what the caller built.
    ValueHash(const std::map<std::string, Value>& m) {
        for (const auto& kv : m) (*this)[kv.first] = kv.second;
    }

    template <bool Const>
    class iter {
        using Owner = std::conditional_t<Const, const ValueHash, ValueHash>;
        Owner* m_ = nullptr;
        size_t i_ = 0;
        void skip() { while (m_ && i_ < m_->E().size() && m_->E()[i_].dead()) i_++; }
        friend class ValueHash;
    public:
        iter() = default;
        iter(Owner* m, size_t i) : m_(m), i_(i) { skip(); }
        // const_iterator constructible from iterator, as with std::map
        template <bool C2, typename = std::enable_if_t<Const && !C2>>
        iter(const iter<C2>& o) : m_(o.m_), i_(o.i_) {}
        template <bool C2> friend class iter;

        using ref = std::conditional_t<Const, const std::pair<const std::string, Value>&,
                                              std::pair<const std::string, Value>&>;
        using ptr = std::conditional_t<Const, const std::pair<const std::string, Value>*,
                                              std::pair<const std::string, Value>*>;
        // std::iterator_traits (std::advance in ExtCtx.h walks these)
        using iterator_category = std::forward_iterator_tag;
        using value_type = std::pair<const std::string, Value>;
        using difference_type = std::ptrdiff_t;
        using pointer = ptr;
        using reference = ref;
        ref operator*() const { return m_->E()[i_].kv; }
        ptr operator->() const { return &m_->E()[i_].kv; }
        iter& operator++() { i_++; skip(); return *this; }
        iter operator++(int) { iter t = *this; ++*this; return t; }
        bool operator==(const iter& o) const { return m_ == o.m_ && i_ == o.i_; }
        bool operator!=(const iter& o) const { return !(*this == o); }
    };
    using iterator = iter<false>;
    using const_iterator = iter<true>;

    iterator begin() { return iterator(this, 0); }
    iterator end() { return iterator(this, E().size()); }
    const_iterator begin() const { return const_iterator(this, 0); }
    const_iterator end() const { return const_iterator(this, E().size()); }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }

    size_t size() const { return live_; }
    bool empty() const { return live_ == 0; }
    // A first chunk for `n` entries, for a caller that knows the count (an
    // object's attributes). Only before anything is stored; a hint, not a cap.
    void reserve(size_t n) { if (E().size() == 0) E().reserve(n); }
    void clear() { retireEntries(); index_.clear(); live_ = used_ = 0; }

    // A shared_ptr to `v`, the Value of one of THIS hash's entries, that keeps
    // the entry alive whatever later happens to the hash (see Cold::gen). Threads
    // that only READ the hash call this — `.pairs` on a hash several `start`
    // blocks share — so the first makes the generation under the lock and the
    // rest find it published.
    PRef<Value> aliasOf(Value& v) {
        const Cold* c = cold();
        if (!c || !c->genPub.load(std::memory_order_acquire)) makeGeneration();
        return makeValueAlias(cold()->gen, &v);
    }

    // The cycle collector's view (Cycle.cpp): every Value this hash holds a
    // count through — a dead entry keeps its Value until clear(), and an
    // object-keyed hash keeps its keys' originals — until `f` answers false;
    // and whether a live Pair over an entry (aliasOf) can still reach the
    // entries from outside.
    template <class F>
    void forEachHeld(F&& f) const {
        const ChunkList<Entry>& es = E();
        for (size_t i = 0; i < es.size(); i++) if (!f(es[i].kv.second)) return;
        if (const Cold* c = cold())
            for (const auto& kv : c->objKeys) if (!f(kv.second)) return;
    }
    bool entriesAliased() const {
        const Cold* c = cold();
        return c && c->genPub.load(std::memory_order_acquire) && c->gen.use_count() > 1;
    }
    bool holdsNothing() const { return E().size() == 0 && !hasObjKeys(); }

    iterator find(std::string_view key) {
        int32_t e = findEntry(key, hashKey(key));
        return e < 0 ? end() : iterator(this, (size_t)e);
    }
    const_iterator find(std::string_view key) const {
        int32_t e = findEntry(key, hashKey(key));
        return e < 0 ? end() : const_iterator(this, (size_t)e);
    }
    size_t count(std::string_view key) const { return findEntry(key, hashKey(key)) >= 0 ? 1 : 0; }

    // For the engine's fixed-shape hashes (a Proxy's hidden keys, read on every
    // access through a binding): the caller hashes its constant key ONCE
    // (keyHash) and looks it up by that, and builds the hash by appending keys
    // it knows are absent.
    static uint64_t keyHash(std::string_view k) { return hashKey(k); }
    // AttrTable's layout (AttrLayout.h): whether the first keys.size() entries
    // are exactly `keys`, live and in that order (hs: their keyHash), and an
    // entry's value or index by its place in the insertion order
    bool startsWith(const std::vector<std::string>& keys, const std::vector<uint64_t>& hs) const {
        const ChunkList<Entry>& es = E();
        if (es.size() < keys.size()) return false;
        for (size_t i = 0; i < keys.size(); i++)
            if (es[i].h != hs[i] || es[i].kv.first != keys[i]) return false;   // (a dead h has kDead)
        return true;
    }
    Value& entryValue(size_t i) { return E()[i].kv.second; }
    size_t entryCount() const { return E().size(); }   // (dead ones too)
    int32_t entryOf(std::string_view key, uint64_t h) const { return findEntry(key, h); }
    Value* findPre(std::string_view key, uint64_t h) {
        int32_t e = findEntry(key, h);
        return e < 0 ? nullptr : &E()[e].kv.second;
    }
    const Value* findPre(std::string_view key, uint64_t h) const {
        int32_t e = findEntry(key, h);
        return e < 0 ? nullptr : &E()[e].kv.second;
    }
    Value& addFresh(std::string_view key, uint64_t h, Value v) {
        size_t slot = SIZE_MAX;
        if (!index_.empty()) findSlot(key, h, &slot);
        return insertNew(key, h, std::move(v), slot);
    }

    Value& operator[](std::string_view key) {
        uint64_t h = hashKey(key);
        size_t slot;
        int32_t e = findEntry(key, h, &slot);
        if (e >= 0) return E()[e].kv.second;
        return insertNew(key, h, Value{}, slot);
    }

    Value& at(std::string_view key) {
        int32_t e = findEntry(key, hashKey(key));
        if (e < 0) throw std::out_of_range(std::string("ValueHash::at: ").append(key));
        return E()[e].kv.second;
    }
    const Value& at(std::string_view key) const {
        int32_t e = findEntry(key, hashKey(key));
        if (e < 0) throw std::out_of_range(std::string("ValueHash::at: ").append(key));
        return E()[e].kv.second;
    }

    // The entry stays (marked dead) for reference stability, but its VALUE is
    // let go: a hash used as a cache or a work queue held every deleted
    // payload until clear() (`%h<k> = "x" x 1e6; %h<k>:delete` 300 times kept
    // 300 MB). Not while a Pair or a binding aliases an entry (aliasOf): it
    // may be reading this one. `dropped` is released after the bookkeeping,
    // so a DESTROY it runs sees a consistent hash.
    size_t erase(std::string_view key) {
        Value dropped;
        int32_t e;
        if (index_.empty()) {   // a small hash: the entry is only marked
            e = findEntry(key, hashKey(key));
            if (e < 0) return 0;
        }
        else {
            int32_t s = findSlot(key, hashKey(key));
            if (s < 0) return 0;
            e = index_[s];
            index_[s] = TOMB;   // stays `used_` — the probe path must not break
        }
        E()[e].h |= kDead;
        live_--;
        if (!entriesAliased()) std::swap(dropped, E()[e].kv.second);
        return 1;
    }
    iterator erase(iterator it) {
        size_t i = it.i_;
        if (i < E().size() && !E()[i].dead()) erase(E()[i].kv.first);
        return iterator(this, i + 1);
    }

    std::pair<iterator, bool> insert(const value_type& kv) {
        uint64_t h = hashKey(kv.first);
        size_t slot;
        int32_t e = findEntry(kv.first, h, &slot);
        if (e >= 0) return {iterator(this, (size_t)e), false};
        insertNew(kv.first, h, kv.second, slot);
        return {iterator(this, E().size() - 1), true};
    }
    template <typename... A>
    std::pair<iterator, bool> emplace(const std::string& k, A&&... a) {
        return insert(value_type(k, Value(std::forward<A>(a)...)));
    }
};

using ValueMap = ValueHash;

} // namespace rakupp
