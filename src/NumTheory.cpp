#include "NumTheory.h"
#include "IntOps.h"
#include <algorithm>
#include <vector>

namespace rakupp {

namespace {

// ---------------------------------------------------------------------------
// One 64-bit word: Montgomery products for any odd modulus below 2^64
// ---------------------------------------------------------------------------

struct Wide { uint64_t hi, lo; };

inline Wide mulWide(uint64_t a, uint64_t b) {
#if RAKUPP_HAS_INT128
    const unsigned __int128 p = (unsigned __int128)a * b;
    return {(uint64_t)(p >> 64), (uint64_t)p};
#elif defined(_MSC_VER) && defined(_M_X64)
    Wide r;
    r.lo = _umul128(a, b, &r.hi);
    return r;
#else
    const uint64_t al = (uint32_t)a, ah = a >> 32, bl = (uint32_t)b, bh = b >> 32;
    const uint64_t ll = al * bl, lh = al * bh, hl = ah * bl;
    const uint64_t mid = (ll >> 32) + (uint32_t)lh + (uint32_t)hl;   // under 3·2^32
    return {ah * bh + (lh >> 32) + (hl >> 32) + (mid >> 32), mid << 32 | (uint32_t)ll};
#endif
}

// The inverse of an odd x mod 2^64. x is its own inverse mod 8, and each step
// doubles the bits that are right.
inline uint64_t inverse64(uint64_t x) {
    uint64_t v = x;
    for (int i = 0; i < 5; i++) v *= 2 - x * v;
    return v;
}

// Residues mod an odd n are held as x·2^64 mod n, fully reduced, so two are
// equal exactly when their words are.
struct Mont64 {
    const uint64_t n, inv, one;   // inv = n^-1 mod 2^64, one = 2^64 mod n
    explicit Mont64(uint64_t m) : n(m), inv(inverse64(m)), one((0 - m) % m) {}

    // x·2^-64 mod n, for x.hi < n. m·n has x's low word, so x - m·n is the
    // difference of the high words, short by one n when that is negative.
    uint64_t reduce(Wide x) const {
        const uint64_t h = mulWide(x.lo * inv, n).hi;
        return x.hi >= h ? x.hi - h : x.hi - h + n;
    }
    uint64_t mul(uint64_t a, uint64_t b) const { return reduce(mulWide(a, b)); }
    uint64_t dbl(uint64_t a) const { return a >= n - a ? a - (n - a) : a + a; }
    uint64_t add(uint64_t a, uint64_t b) const { return a >= n - b ? a - (n - b) : a + b; }
    // 2^64 as a residue, that is 2^128 mod n: 2, squared six times
    uint64_t r2() const {
        uint64_t x = dbl(one);
        for (int i = 0; i < 6; i++) x = mul(x, x);
        return x;
    }
    uint64_t pow(uint64_t a, uint64_t e) const {
        uint64_t r = one;
        for (;;) {
            if (e & 1) r = mul(r, a);
            if (!(e >>= 1)) return r;
            a = mul(a, a);
        }
    }
};

inline uint64_t oddPart(uint64_t n, int& twos) { twos = ctzll(n); return n >> twos; }

// Is odd n > 2 a strong probable prime to base a? n - 1 = d·2^s; `am` is the
// residue of a, not zero.
bool strongU64(const Mont64& M, uint64_t am, bool two, uint64_t d, int s) {
    uint64_t x = am;
    int top = 63;
    while (!(d >> top)) top--;
    for (int i = top - 1; i >= 0; i--) {
        x = M.mul(x, x);
        if (d >> i & 1) x = two ? M.dbl(x) : M.mul(x, am);
    }
    const uint64_t minus1 = M.n - M.one;
    if (x == M.one || x == minus1) return true;
    for (int r = 1; r < s; r++) {
        x = M.mul(x, x);
        if (x == minus1) return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Many words
// ---------------------------------------------------------------------------

#if RAKUPP_HAS_INT128
typedef uint64_t Word;
typedef unsigned __int128 DWord;
#else
typedef uint32_t Word;
typedef uint64_t DWord;
#endif
const int WORD_BITS = 8 * (int)sizeof(Word);
typedef std::vector<Word> Words;

Words wordsOf(const BigInt& x) {
    const std::vector<uint64_t> w = x.toBinary();
#if RAKUPP_HAS_INT128
    return Words(w.begin(), w.end());
#else
    Words r;
    for (uint64_t v : w) { r.push_back((Word)v); r.push_back((Word)(v >> 32)); }
    while (!r.empty() && r.back() == 0) r.pop_back();
    return r;
#endif
}

BigInt bigOf(const Words& w) {
#if RAKUPP_HAS_INT128
    return BigInt::fromBinary(w.data(), w.size(), 1);
#else
    std::vector<uint64_t> v((w.size() + 1) / 2);
    for (std::size_t i = 0; i < w.size(); i++) v[i / 2] |= (uint64_t)w[i] << (32 * (i % 2));
    return BigInt::fromBinary(v.data(), v.size(), 1);
#endif
}

// w has no leading zero word
std::size_t bitsOf(const Words& w) {
    if (w.empty()) return 0;
    int b = 0;
    for (Word t = w.back(); t; t >>= 1) b++;
    return (w.size() - 1) * WORD_BITS + b;
}
inline bool bitAt(const Words& w, std::size_t i) { return w[i / WORD_BITS] >> (i % WORD_BITS) & 1; }

std::size_t trailingZeros(const Words& w) {   // w is not zero
    std::size_t i = 0;
    while (!w[i]) i++;
    return i * WORD_BITS + ctzll(w[i]);
}

void shiftRight(Words& w, std::size_t by) {
    const std::size_t k = by / WORD_BITS;
    const int b = (int)(by % WORD_BITS);
    w.erase(w.begin(), w.begin() + (std::ptrdiff_t)std::min(k, w.size()));
    if (b)
        for (std::size_t i = 0; i < w.size(); i++)
            w[i] = w[i] >> b | (i + 1 < w.size() ? w[i + 1] << (WORD_BITS - b) : 0);
    while (!w.empty() && w.back() == 0) w.pop_back();
}

// r[0, k) = a - b; returns the borrow
Word subInto(Word* r, const Word* a, const Word* b, std::size_t k) {
    Word borrow = 0;
    for (std::size_t i = 0; i < k; i++) {
        const Word x = a[i], d = x - b[i];
        r[i] = d - borrow;
        borrow = (Word)((x < b[i]) | (d < borrow));
    }
    return borrow;
}

bool atLeast(const Word* a, const Word* b, std::size_t k) {
    for (std::size_t i = k; i-- > 0;)
        if (a[i] != b[i]) return a[i] > b[i];
    return true;
}

// A running sum of word products, three words wide. Columns of a product are
// summed here (product scanning): the only thing one term hands the next is
// this sum, where a row-by-row product hands on a carry through every word.
struct Column {
    DWord lo = 0;
    Word hi = 0;
    inline void add(Word a, Word b) {
        const DWord p = (DWord)a * b;
        lo += p;
        hi += lo < p;
    }
    // a[0]·b[0] + a[1]·b[-1] + … , count products. Four to a turn: the counter
    // of the loop needs the processor's flags as the carries do, and with one
    // product to a turn it cost a third as much as the product.
    inline void addAll(const Word* a, const Word* b, std::size_t count) {
        std::ptrdiff_t j = 0;
        const std::ptrdiff_t n = (std::ptrdiff_t)count;
        if (n & 1) { add(a[0], b[0]); j = 1; }
        if (n & 2) { add(a[j], b[-j]); add(a[j + 1], b[-j - 1]); j += 2; }
        for (; j < n; j += 4) {
            add(a[j], b[-j]);
            add(a[j + 1], b[-j - 1]);
            add(a[j + 2], b[-j - 2]);
            add(a[j + 3], b[-j - 3]);
        }
    }
    inline void twice() {
        hi = (Word)(hi << 1 | (Word)(lo >> (2 * WORD_BITS - 1)));
        lo <<= 1;
    }
    inline void add(const Column& c) {
        lo += c.lo;
        hi += c.hi + (lo < c.lo);
    }
    inline Word next() {   // the column's word; the rest moves down
        const Word w = (Word)lo;
        lo = lo >> WORD_BITS | (DWord)hi << WORD_BITS;
        hi = 0;
        return w;
    }
};

// Arithmetic mod an odd n of k words, residues held as x·2^(WORD_BITS·k) mod n
// and fully reduced. The output of mul and sqr may be one of the inputs.
class Mont {
public:
    explicit Mont(const Words& m) : n(m), k(m.size()), m_(k), one(k), rr(k) {
        ninv = (Word)(0 - (Word)inverse64(n[0]));
        // 2^(bits-1) is below n; doubled up to 2^(WORD_BITS·k)
        const std::size_t bits = bitsOf(n);
        one[(bits - 1) / WORD_BITS] = (Word)1 << ((bits - 1) % WORD_BITS);
        for (std::size_t i = bits - 1; i < k * WORD_BITS; i++) dbl(one.data());
        // the residue of 2^(WORD_BITS·k) itself: that power of 2
        const std::size_t e = k * WORD_BITS;
        int top = 0;
        while (e >> (top + 1)) top++;
        rr = one;
        dbl(rr.data());
        for (int i = top - 1; i >= 0; i--) {
            sqr(rr.data(), rr.data());
            if (e >> i & 1) dbl(rr.data());
        }
    }

    const Words n;
    const std::size_t k;

private:
    Words m_;
    Word ninv = 0;
    // t = hi·2^(WORD_BITS·k) + r, below 2n: brought below n
    void settle(Word* r, Word hi) const {
        if (hi || atLeast(r, n.data(), k)) subInto(r, r, n.data(), k);
    }

public:
    Words one, rr;   // the residues of 1 and of 2^(WORD_BITS·k)
    std::size_t size() const { return k; }

    void mul(Word* r, const Word* a, const Word* b) {
        const Word* const N = n.data();
        Word* const m = m_.data();
        Column c;
        for (std::size_t i = 0; i < k; i++) {
            Column p, q;
            p.addAll(a, b + i, i + 1);
            q.addAll(m, N + i, i);
            c.add(p);
            c.add(q);
            m[i] = (Word)c.lo * ninv;
            c.add(m[i], N[0]);
            c.next();
        }
        // r[i - k] is written after the last read of a, b and m at that index
        for (std::size_t i = k; i < 2 * k; i++) {
            const std::size_t from = i - k + 1;
            Column p, q;
            p.addAll(a + from, b + k - 1, k - from);
            q.addAll(m + from, N + k - 1, k - from);
            c.add(p);
            c.add(q);
            r[i - k] = c.next();
        }
        settle(r, (Word)c.lo);
    }

    // a·a: the products off the diagonal once, then doubled
    void sqr(Word* r, const Word* a) {
        const Word* const N = n.data();
        Word* const m = m_.data();
        Column c;
        for (std::size_t i = 0; i < k; i++) {
            Column s, q;
            s.addAll(a, a + i, (i + 1) / 2);
            s.twice();
            if (i % 2 == 0) s.add(a[i / 2], a[i / 2]);
            q.addAll(m, N + i, i);
            c.add(s);
            c.add(q);
            m[i] = (Word)c.lo * ninv;
            c.add(m[i], N[0]);
            c.next();
        }
        for (std::size_t i = k; i < 2 * k; i++) {
            const std::size_t from = i - k + 1;
            Column s, q;
            s.addAll(a + from, a + k - 1, (i + 1) / 2 - from);
            s.twice();
            if (i % 2 == 0) s.add(a[i / 2], a[i / 2]);
            q.addAll(m + from, N + k - 1, k - from);
            c.add(s);
            c.add(q);
            r[i - k] = c.next();
        }
        settle(r, (Word)c.lo);
    }

    void dbl(Word* r) const {
        Word c = 0;
        for (std::size_t i = 0; i < k; i++) {
            const Word x = r[i];
            r[i] = (Word)(x << 1 | c);
            c = x >> (WORD_BITS - 1);
        }
        settle(r, c);
    }
    void add(Word* r, const Word* b) const {
        Word c = 0;
        for (std::size_t i = 0; i < k; i++) {
            const DWord t = (DWord)r[i] + b[i] + c;
            r[i] = (Word)t;
            c = (Word)(t >> WORD_BITS);
        }
        settle(r, c);
    }
    void sub(Word* r, const Word* b) const {
        if (!subInto(r, r, b, k)) return;
        Word c = 0;
        for (std::size_t i = 0; i < k; i++) {
            const DWord t = (DWord)r[i] + n[i] + c;
            r[i] = (Word)t;
            c = (Word)(t >> WORD_BITS);
        }
    }

    // The residue of a number of any length, k words at a time from the top.
    // A product by rr multiplies by 2^(WORD_BITS·k): it takes a slice into the
    // residues, and moves what stands above it up by one slice. No division.
    Words residue(const Words& a) {
        Words r(k), slice(k);
        for (std::size_t s = (a.size() + k - 1) / k; s-- > 0;) {
            mul(r.data(), r.data(), rr.data());
            for (std::size_t i = 0; i < k; i++) slice[i] = s * k + i < a.size() ? a[s * k + i] : 0;
            mul(slice.data(), slice.data(), rr.data());
            add(r.data(), slice.data());
        }
        return r;
    }
    Words small(Word v) { return residue(Words(1, v)); }
    Words value(const Words& r) {
        Words u(k), out(k);
        u[0] = 1;
        mul(out.data(), r.data(), u.data());
        return out;
    }
};

// Arithmetic mod 2^(WORD_BITS·k): the low half of each product
class LowWords {
public:
    explicit LowWords(std::size_t words) : one(words), k(words), t(words) { one[0] = 1; }
    Words one;
    std::size_t size() const { return k; }
    void mul(Word* r, const Word* a, const Word* b) {
        Column c;
        for (std::size_t i = 0; i < k; i++) {
            c.addAll(a, b + i, i + 1);
            t[i] = c.next();
        }
        std::copy(t.begin(), t.end(), r);
    }
    void sqr(Word* r, const Word* a) { mul(r, a, a); }
    // the inverse of an odd q: each step doubles the bits that are right
    Words inverse(const Words& q) {
        Words v(k), e(k);
        v[0] = (Word)inverse64(q[0]);
        for (std::size_t have = 1; have < k; have *= 2) {
            mul(e.data(), q.data(), v.data());       // v·(2 - q·v)
            Word c = 1;                              // 2 - e = ~e + 3
            for (std::size_t i = 0; i < k; i++) {
                const DWord s = (DWord)(Word)~e[i] + c + (i == 0 ? 2 : 0);
                e[i] = (Word)s;
                c = (Word)(s >> WORD_BITS);
            }
            mul(v.data(), v.data(), e.data());
        }
        return v;
    }

private:
    std::size_t k;
    Words t;
};

// a**e in either ring, by a sliding window over the odd powers of a. e > 0,
// with no leading zero word.
template <class Ring>
Words power(Ring& R, const Words& a, const Words& e) {
    const std::size_t bits = bitsOf(e), k = R.size();
    const int w = bits < 8 ? 1 : bits < 25 ? 2 : bits < 81 ? 3 : bits < 241 ? 4 : bits < 673 ? 5 : 6;
    std::vector<Words> odd((std::size_t)1 << (w - 1), Words(k));   // a, a^3, a^5, …
    odd[0] = a;
    if (w > 1) {
        Words sq(k);
        R.sqr(sq.data(), a.data());
        for (std::size_t i = 1; i < odd.size(); i++) R.mul(odd[i].data(), odd[i - 1].data(), sq.data());
    }
    Words x = R.one;
    bool started = false;
    for (std::size_t i = bits; i > 0;) {
        if (!bitAt(e, i - 1)) {
            R.sqr(x.data(), x.data());               // the top bit is set, so it has started
            i--;
            continue;
        }
        std::size_t lo = i > (std::size_t)w ? i - w : 0;   // the window is bits lo .. i-1, its lowest set
        while (!bitAt(e, lo)) lo++;
        std::size_t v = 0;
        for (std::size_t j = i; j-- > lo;) v = v << 1 | (bitAt(e, j) ? 1 : 0);
        if (started) {
            for (std::size_t j = lo; j < i; j++) R.sqr(x.data(), x.data());
            R.mul(x.data(), x.data(), odd[v >> 1].data());
        }
        else { x = odd[v >> 1]; started = true; }
        i = lo;
    }
    return x;
}

// |a|**e mod m for e > 0 and m > 1. Montgomery needs an odd modulus, so m is
// split as q·2^t: the power mod q, the power mod 2^t, and the one number below
// m that is both.
Words powWords(const Words& a, const Words& e, const Words& m) {
    const std::size_t t = trailingZeros(m);
    Words q = m, x;
    if (t) shiftRight(q, t);
    const bool odd = q.size() > 1 || q[0] > 1;
    if (odd) {
        Mont M(q);
        x = M.value(power(M, M.residue(a), e));
        if (!t) return x;
    }
    const std::size_t k = (t + WORD_BITS - 1) / WORD_BITS;
    LowWords L(k);
    Words low(k), d;
    std::copy(a.begin(), a.begin() + (std::ptrdiff_t)std::min(k, a.size()), low.begin());
    d = power(L, low, e);
    if (odd) {                                       // d = (d - x)/q mod 2^t
        Words xl = x, ql = q;
        xl.resize(k);
        ql.resize(k);
        subInto(d.data(), d.data(), xl.data(), k);
        L.mul(d.data(), d.data(), L.inverse(ql).data());
    }
    if (t % WORD_BITS) d[k - 1] &= ((Word)1 << (t % WORD_BITS)) - 1;
    if (!odd) return d;
    Words r(q.size() + k);                           // x + q·d
    std::copy(x.begin(), x.end(), r.begin());
    for (std::size_t i = 0; i < k; i++) {
        Word c = 0;
        for (std::size_t j = 0; j < q.size(); j++) {
            const DWord p = (DWord)d[i] * q[j] + r[i + j] + c;
            r[i + j] = (Word)p;
            c = (Word)(p >> WORD_BITS);
        }
        for (std::size_t j = i + q.size(); c && j < r.size(); j++) { r[j] += c; c = r[j] < c; }
    }
    return r;
}

// ---------------------------------------------------------------------------
// Primality past 64 bits
// ---------------------------------------------------------------------------

uint32_t modSmall(const BigInt& n, uint32_t p) {
    uint64_t r = 0;
    for (std::size_t i = n.mag.size(); i-- > 0;) r = (r * BigInt::BASE + n.mag[i]) % p;
    return (uint32_t)r;
}

bool isZeroWords(const Words& w) {
    for (Word x : w) if (x) return false;
    return true;
}

// Is odd n a strong probable prime to the small base a?
bool strongBig(Mont& M, Word a) {
    Words d = M.n;                                   // n - 1 = d·2^s
    d[0] -= 1;
    const std::size_t s = trailingZeros(d);
    shiftRight(d, s);
    Words x;
    if (a == 2) {                                    // a product by the base is a doubling
        x = M.one;
        for (std::size_t i = bitsOf(d); i-- > 0;) {
            M.sqr(x.data(), x.data());
            if (bitAt(d, i)) M.dbl(x.data());
        }
    }
    else x = power(M, M.small(a), d);
    Words minus1(M.k);
    M.sub(minus1.data(), M.one.data());
    if (x == M.one || x == minus1) return true;
    for (std::size_t r = 1; r < s; r++) {
        M.sqr(x.data(), x.data());
        if (x == minus1) return true;
    }
    return false;
}

// The Jacobi symbol (a/n) for odd n
int jacobiSmall(uint32_t a, uint32_t n) {
    int j = 1;
    a %= n;
    while (a) {
        while (!(a & 1)) {
            a >>= 1;
            if (n % 8 == 3 || n % 8 == 5) j = -j;
        }
        std::swap(a, n);
        if (a % 4 == 3 && n % 4 == 3) j = -j;
        a %= n;
    }
    return n == 1 ? j : 0;
}
// …and for a big odd n and a > 0: reciprocity turns it round at once
int jacobiBig(uint32_t a, const BigInt& n, unsigned nMod8) {
    int j = 1;
    while (!(a & 1)) {
        a >>= 1;
        if (nMod8 == 3 || nMod8 == 5) j = -j;
    }
    if (a == 1) return j;
    if (a % 4 == 3 && nMod8 % 4 == 3) j = -j;
    return j * jacobiSmall(modSmall(n, a), a);
}

// The extra strong Lucas test (Grantham, with Baillie's parameters): Q = 1 and
// the first P from 3 with (P² - 4 / n) = -1. For a prime, V of n+1 = d·2^s is
// 2, and going down by halves the first one that is not ±2 is 0; or none is,
// and then U_d is 0 as well. With Q = 1 a step costs two products:
//     V_2k = V_k² - 2,   V_2k+1 = V_k·V_k+1 - P
bool extraStrongLucas(Mont& M, const BigInt& n) {
    const unsigned nMod8 = (unsigned)(M.n[0] & 7);
    uint32_t P = 3;
    for (;; P++) {
        const int j = jacobiBig(P * P - 4, n, nMod8);
        if (j < 0) break;
        if (j == 0) return false;                    // a common factor, far below n
        // A square has no such P. One number in a million gets this far.
        if (P == 23 && isSquare(n)) return false;
        if (P == 65535) return false;                // (P² is 32 bits; no n is known past P = 100)
    }
    Words d = M.n;                                   // n + 1 = d·2^s
    Word c = 1;
    for (std::size_t i = 0; c && i < d.size(); i++) { d[i] += c; c = d[i] < c; }
    if (c) d.push_back(c);
    const std::size_t s = trailingZeros(d);
    shiftRight(d, s);

    const Words p = M.small(P), two = M.small(2);
    Words v = two, w = p;                            // V_k and V_k+1, from k = 0
    for (std::size_t i = bitsOf(d); i-- > 0;) {
        Words& other = bitAt(d, i) ? v : w;
        Words& same = bitAt(d, i) ? w : v;
        M.mul(other.data(), v.data(), w.data());
        M.sub(other.data(), p.data());
        M.sqr(same.data(), same.data());
        M.sub(same.data(), two.data());
    }
    Words minus2(M.k);
    M.sub(minus2.data(), two.data());
    if (v == two || v == minus2) {                   // U_d is 0 when 2·V_d+1 is P·V_d
        Words pv(M.k);
        M.mul(pv.data(), p.data(), v.data());
        M.dbl(w.data());
        if (w == pv) return true;
    }
    for (std::size_t r = 0; r + 1 < s; r++) {
        if (isZeroWords(v)) return true;
        M.sqr(v.data(), v.data());
        M.sub(v.data(), two.data());
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------------------

uint64_t powModU64(uint64_t a, uint64_t e, uint64_t m) {
    if (!e) return 1;
    int t;
    const uint64_t q = oddPart(m, t);
    uint64_t x = 0;
    if (q > 1) {
        const Mont64 M(q);
        x = M.reduce({0, M.pow(M.mul(a % q, M.r2()), e)});
        if (!t) return x;
    }
    uint64_t d = 1;                                  // the power mod 2^64, then as in powWords
    for (uint64_t b = a, f = e; f; f >>= 1, b *= b)
        if (f & 1) d *= b;
    d = (d - x) * inverse64(q) & (((uint64_t)1 << t) - 1);
    return x + q * d;
}

BigInt powMod(const BigInt& base, const BigInt& e, const BigInt& m) {
    if (e.isZero()) return BigInt(1);
    BigInt r;
    if (m.fitsU64() && e.fitsU64() && base.fitsU64())
        r = BigInt::fromU64(powModU64(base.toU64Wrap() * (uint64_t)(base.sign < 0 ? -1 : 1),
                                      e.abs().toU64Wrap(), m.toU64Wrap()));
    else if (m.fitsU64() && m.toU64Wrap() == 1) return BigInt();
    else r = bigOf(powWords(wordsOf(base), wordsOf(e), wordsOf(m)));
    // the power of |base|; an odd power of a negative one is its opposite
    if (base.sign < 0 && !r.isZero() && (e.mag[0] & 1)) r = m - r;
    return r;
}

bool isPrimeU64(uint64_t n) {
    if (n < 2) return false;
    if (!(n & 1)) return n == 2;
    // p divides n when n·p^-1 mod 2^64 is at most (2^64 - 1)/p
    static constexpr struct { uint64_t inv, most; uint32_t p; } SMALL[] = {
#define P(p, inv) {inv, ~0ull / p, p}
        P(3, 0xaaaaaaaaaaaaaaabull),  P(5, 0xcccccccccccccccdull),  P(7, 0x6db6db6db6db6db7ull),
        P(11, 0x2e8ba2e8ba2e8ba3ull), P(13, 0x4ec4ec4ec4ec4ec5ull), P(17, 0xf0f0f0f0f0f0f0f1ull),
        P(19, 0x86bca1af286bca1bull), P(23, 0xd37a6f4de9bd37a7ull), P(29, 0x34f72c234f72c235ull),
        P(31, 0xef7bdef7bdef7bdfull), P(37, 0x14c1bacf914c1badull)
#undef P
    };
    static_assert(SMALL[0].inv * 3 == 1 && SMALL[1].inv * 5 == 1 && SMALL[2].inv * 7 == 1 &&
                  SMALL[3].inv * 11 == 1 && SMALL[4].inv * 13 == 1 && SMALL[5].inv * 17 == 1 &&
                  SMALL[6].inv * 19 == 1 && SMALL[7].inv * 23 == 1 && SMALL[8].inv * 29 == 1 &&
                  SMALL[9].inv * 31 == 1 && SMALL[10].inv * 37 == 1, "an inverse mod 2^64");
    for (const auto& s : SMALL)
        if (n * s.inv <= s.most) return n == s.p;
    if (n < 41 * 41) return true;

    const Mont64 M(n);
    int s;
    const uint64_t d = oddPart(n - 1, s);
    if (!strongU64(M, M.dbl(M.one), true, d, s)) return false;
    // Base 2 and these settle every n below the bound beside them (Jaeschke;
    // Sinclair for the last, which covers 64 bits)
    static const uint64_t B2[] = {3}, B3[] = {7, 61},
                          B7[] = {325, 9375, 28178, 450775, 9780504, 1795265022};
    const uint64_t* bases = B7;
    int count = 6;
    if (n < 1373653) { bases = B2; count = 1; }
    else if (n < 4759123141ull) { bases = B3; count = 2; }
    const uint64_t r2 = count == 1 ? 0 : M.r2();
    for (int i = 0; i < count; i++) {
        const uint64_t a = count == 1 ? M.add(M.dbl(M.one), M.one) : M.mul(bases[i] % n, r2);
        if (a && !strongU64(M, a, false, d, s)) return false;
    }
    return true;
}

bool isPrime(const BigInt& n) {
    if (n.sign <= 0) return false;
    if (n.fitsU64()) return isPrimeU64(n.toU64Wrap());
    if (!(n.mag[0] & 1)) return false;               // (1e9 is even)
    // 3 to 97, several to a remainder: three composites in four end here
    static const struct { uint32_t product; uint8_t p[9]; } SCREEN[] = {
        {3234846615u, {3, 5, 7, 11, 13, 17, 19, 23, 29}},
        {95041567u, {31, 37, 41, 43, 47}},
        {907383479u, {53, 59, 61, 67, 71}},
        {4132280413u, {73, 79, 83, 89, 97}},
    };
    for (const auto& s : SCREEN) {
        const uint32_t r = modSmall(n, s.product);
        for (uint8_t p : s.p) if (p && r % p == 0) return false;
    }
    Mont M(wordsOf(n));
    if (!strongBig(M, 2)) return false;
    // Below this bound, the first number to pass all thirteen, the prime bases
    // to 41 are a proof (Sorenson and Webster, 2015)
    static const BigInt PROVEN = BigInt::fromString("3317044064679887385961981");
    if (BigInt::cmp(n, PROVEN) < 0) {
        for (Word a : {3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41})
            if (!strongBig(M, a)) return false;
        return true;
    }
    return extraStrongLucas(M, n);
}

bool isSquare(const BigInt& n) {
    if (n.sign <= 0) return n.sign == 0;
    const BigInt two(2);
    BigInt x(1), q, r, rem;                          // Newton, down from a power of 1e9 above the root
    x.mag.assign((n.mag.size() + 1) / 2 + 1, 0);
    x.mag.back() = 1;
    for (;;) {
        BigInt::divmod(n, x, q, rem);
        const BigInt sum = x + q;
        BigInt::divmod(sum, two, r, rem);
        if (BigInt::cmp(r, x) >= 0) return BigInt::cmp(x * x, n) == 0;
        x = r;
    }
}

// ---------------------------------------------------------------------------
// Digits
// ---------------------------------------------------------------------------

namespace {

// A base's largest power that fits in one limb, and how many digits that is
struct LimbPower {
    uint32_t value;
    std::size_t digits = 1;
    explicit LimbPower(unsigned base) : value(base) {
        while ((uint64_t)value * base < BigInt::BASE) { value *= base; digits++; }
    }
};

// The powers both directions split at: at(k) = value^(2^k), which is
// digits·2^k digits long, each the square of the one before
class SplitPowers {
public:
    const LimbPower limb;
    explicit SplitPowers(unsigned base) : limb(base) {}
    const BigInt& at(std::size_t k) {
        if (pow_.empty()) pow_.push_back(BigInt((long long)limb.value));
        while (pow_.size() <= k) pow_.push_back(pow_.back() * pow_.back());
        return pow_[k];
    }
    std::size_t digits(std::size_t k) const { return limb.digits << k; }
private:
    std::vector<BigInt> pow_;
};

// A number's digits in a base that is no power of two: divide by a power of the
// base about half as long, and write the quotient and the remainder the same
// way. The divisions cost what products do, so the whole is subquadratic.
class RadixSplit {
public:
    RadixSplit(unsigned base, const char* letters) : base_(base), letters_(letters), pow_(base) {}
    void write(const BigInt& n, std::string& out) {
        // the first k with n < at(k)^2: at(k)^2 has at least 2·size - 1 limbs
        std::size_t k = 0;
        while (2 * pow_.at(k).mag.size() < n.mag.size() + 2) k++;
        part(n, k + 1, false, out);
    }
private:
    // Up to here the digits come off a limb-sized power at a time (20 to 60
    // limbs measured alike)
    static constexpr std::size_t PEEL_MAX = 32;

    // n < at(k), in full width when it is not the leading part
    void part(const BigInt& n, std::size_t k, bool full, std::string& out) {
        if (k == 0 || n.mag.size() <= PEEL_MAX) { peel(n, full ? pow_.digits(k) : 0, out); return; }
        BigInt hi, lo;
        BigInt::divmod(n, pow_.at(k - 1), hi, lo);
        if (full || !hi.isZero()) { part(hi, k - 1, full, out); full = true; }
        part(lo, k - 1, full, out);
    }
    void peel(const BigInt& n, std::size_t width, std::string& out) const {
        const std::size_t from = out.size();
        LimbVec m = n.mag;
        while (!m.empty()) {
            uint64_t r = 0;
            for (std::size_t i = m.size(); i-- > 0;) {
                const uint64_t t = r * BigInt::BASE + m[i];
                m[i] = (uint32_t)(t / pow_.limb.value);
                r = t % pow_.limb.value;
            }
            while (!m.empty() && m.back() == 0) m.pop_back();
            for (std::size_t i = 0; i < pow_.limb.digits && (r || !m.empty()); i++, r /= base_)
                out += letters_[r % base_];
        }
        if (out.size() - from < width) out.append(width - (out.size() - from), '0');
        std::reverse(out.begin() + (std::ptrdiff_t)from, out.end());
    }

    const unsigned base_;
    const char* const letters_;
    SplitPowers pow_;
};

// …and the way back: the two halves' numbers, joined by a product
class RadixJoin {
public:
    RadixJoin(const std::string& values, unsigned base) : v_(values), base_(base), pow_(base) {}
    BigInt of(std::size_t at, std::size_t n) {
        if (n <= pow_.limb.digits * RUN_MAX) return run(at, n);
        std::size_t k = 0;
        while (pow_.digits(k + 1) < n) k++;
        const std::size_t low = pow_.digits(k);
        const BigInt hi = of(at, n - low), lo = of(at + n - low, low);
        return hi * pow_.at(k) + lo;
    }
private:
    static constexpr std::size_t RUN_MAX = 32;       // limbs

    BigInt run(std::size_t at, std::size_t n) const {
        BigInt r;
        const std::size_t per = pow_.limb.digits;
        for (std::size_t i = 0; i < n;) {
            const std::size_t k = i == 0 && n % per ? n % per : per;   // the odd ones first
            uint32_t carry = 0;
            for (std::size_t j = 0; j < k; j++) carry = carry * base_ + (unsigned char)v_[at + i++];
            for (uint32_t& x : r.mag) {
                const uint64_t t = (uint64_t)x * pow_.limb.value + carry;
                carry = (uint32_t)(t / BigInt::BASE);
                x = (uint32_t)(t - (uint64_t)carry * BigInt::BASE);
            }
            if (carry) r.mag.push_back(carry);
        }
        r.trim();
        return r;
    }

    const std::string& v_;
    const unsigned base_;
    SplitPowers pow_;
};

} // namespace

static const char UPPER[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const char LOWER[] = "0123456789abcdefghijklmnopqrstuvwxyz";

std::string magnitudeDigits(uint64_t n, unsigned base, bool upper) {
    const char* const D = upper ? UPPER : LOWER;
    char buf[64];
    char* p = buf + sizeof buf;
    if ((base & (base - 1)) == 0) {
        const int b = ctzll(base);
        do { *--p = D[n & (base - 1)]; n >>= b; } while (n);
    }
    else do { *--p = D[n % base]; n /= base; } while (n);
    return std::string(p, buf + sizeof buf);
}

std::string magnitudeDigits(const BigInt& n, unsigned base, bool upper) {
    if (n.fitsU64()) return magnitudeDigits((uint64_t)n.abs().toU64Wrap(), base, upper);
    if (base == 10) return n.abs().toString();
    const char* const D = upper ? UPPER : LOWER;
    if ((base & (base - 1)) == 0) {                  // a digit is a run of bits
        const std::vector<uint64_t> w = n.toBinary();
        const int b = ctzll(base);
        std::size_t bits = w.size() * 64;
        while (!(w[(bits - 1) / 64] >> ((bits - 1) % 64) & 1)) bits--;
        const std::size_t count = (bits + b - 1) / b;
        std::string out(count, '0');
        for (std::size_t i = 0; i < count; i++) {
            const std::size_t at = i * b, k = at / 64;
            const int s = (int)(at % 64);
            uint64_t d = w[k] >> s;
            if (s + b > 64 && k + 1 < w.size()) d |= w[k + 1] << (64 - s);
            out[count - 1 - i] = D[d & (base - 1)];
        }
        return out;
    }
    std::string out;
    RadixSplit(base, D).write(n, out);
    return out;
}

BigInt fromDigits(const std::string& values, unsigned base) {
    if (base < 2) return BigInt();                   // `:1<0>`: 0 is all it can say
    return RadixJoin(values, base).of(0, values.size());
}

std::string fractionDigits(BigInt& rem, const BigInt& den, unsigned base, long long most, bool pad) {
    // A run of k digits is floor(rem·base^k / den). The runs double, so digits
    // that end early cost little, and the work is that of the last division.
    std::string out;
    long long run = 16;
    while ((long long)out.size() < most && !rem.isZero()) {
        const long long k = std::min(run, most - (long long)out.size());
        BigInt q;
        BigInt::divmod(rem * BigInt(base).pow(k), den, q, rem);
        const std::string s = magnitudeDigits(q, base);
        out.append((std::size_t)k - s.size(), '0');
        out += s;
        run = std::min(run * 2, 1LL << 20);
    }
    if (pad) out.append((std::size_t)(most - (long long)out.size()), '0');
    else if (rem.isZero()) while (!out.empty() && out.back() == '0') out.pop_back();
    return out;
}

} // namespace rakupp
