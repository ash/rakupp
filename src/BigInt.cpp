#include "BigInt.h"
#include "CNumeric.h"
#include "IntOps.h"
#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <future>
#include <memory>
#include <string>
#include <system_error>
#include <thread>

namespace rakupp {

thread_local unsigned long long* g_bigIntBudget = nullptr;

// A number as m × BASE**ex, m truncated (toward zero) to its top K limbs.
namespace {
struct TopLimbs { BigInt m; long long ex = 0; };
void keepTop(TopLimbs& x, size_t k) {
    const size_t n = x.m.mag.size();
    if (n <= k) return;
    x.m.mag.erase(x.m.mag.begin(), x.m.mag.begin() + (long)(n - k));
    x.ex += (long long)(n - k);
}
TopLimbs topPow(const BigInt& b, unsigned long long e, size_t k) {
    TopLimbs r, base;
    r.m = BigInt(1);
    base.m = b.abs();
    keepTop(base, k);
    while (e) {
        if (e & 1) { r.m = r.m * base.m; r.ex += base.ex; keepTop(r, k); }
        e >>= 1;
        if (e) { base.m = base.m * base.m; base.ex += base.ex; keepTop(base, k); }
    }
    return r;
}
}  // namespace

double bigRatioPowToDouble(const BigInt& n, const BigInt& d, unsigned long long e) {
    const bool neg = ((n.sign < 0) != (d.sign < 0)) && (e & 1);
    if (n.isZero()) return e == 0 ? 1.0 : 0.0;
    const size_t k = 6;
    TopLimbs pn = topPow(n, e, k), pd = topPow(d, e, k);
    // the ratio of the two mantissas to 20 significant digits, placed by the
    // decimal digits the limb counts stand for; strtod rounds it once, and says
    // Inf or 0 when the exponent is past a double's range
    std::string sn = pn.m.toString(), sd = pd.m.toString();
    long long scale = 20 - ((long long)sn.size() - (long long)sd.size());
    BigInt num = pn.m, den = pd.m, q, rem;
    if (scale > 0) num = num * BigInt(10).pow(scale);
    else if (scale < 0) den = den * BigInt(10).pow(-scale);
    BigInt::divmod(num, den, q, rem);
    long long dexp = 9LL * (pn.ex - pd.ex) - scale;
    std::string lit = q.toString() + "e" + std::to_string(dexp);
    double v = cnum::strtod(lit.c_str(), nullptr);
    return neg ? -v : v;
}

void BigInt::trim() {
    while (!mag.empty() && mag.back() == 0) mag.pop_back();
    if (mag.empty()) sign = 0;
    else if (sign == 0) sign = 1;
}

BigInt::BigInt(long long v) {
    if (v == 0) { sign = 0; return; }
    sign = v < 0 ? -1 : 1;
    unsigned long long u = v < 0 ? (unsigned long long)(-(v + 1)) + 1ull : (unsigned long long)v;
    while (u) { mag.push_back((uint32_t)(u % BASE)); u /= BASE; }
}

BigInt BigInt::fromString(const std::string& s) {
    BigInt r;
    size_t i = 0;
    int sgn = 1;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) { if (s[i] == '-') sgn = -1; i++; }
    std::string digits;
    for (; i < s.size(); i++) if (s[i] >= '0' && s[i] <= '9') digits += s[i];
    if (digits.empty()) return r;
    // parse from the right in chunks of 9
    for (int p = (int)digits.size(); p > 0; p -= 9) {
        int start = std::max(0, p - 9);
        r.mag.push_back((uint32_t)std::stoul(digits.substr(start, p - start)));
    }
    r.sign = sgn;
    r.trim();
    return r;
}

int BigInt::cmpMag(const BigInt& a, const BigInt& b) {
    if (a.mag.size() != b.mag.size()) return a.mag.size() < b.mag.size() ? -1 : 1;
    for (int i = (int)a.mag.size() - 1; i >= 0; i--)
        if (a.mag[i] != b.mag[i]) return a.mag[i] < b.mag[i] ? -1 : 1;
    return 0;
}

int BigInt::cmp(const BigInt& a, const BigInt& b) {
    if (a.sign != b.sign) return a.sign < b.sign ? -1 : 1;
    if (a.sign == 0) return 0;
    int m = cmpMag(a, b);
    return a.sign > 0 ? m : -m;
}

// ---------------------------------------------------------------------------
// Adding and subtracting runs of limbs.
//
// Limb by limb, each carry waits for the one before it: 1.3 ns a limb on an M4,
// whatever the width of the core. So a block of limbs is added with no carries,
// and then each limb takes the carry of its neighbour, which can be read off
// that neighbour's own sum. Both passes vectorise, and a limb costs 0.15 ns.
//
// The one thing this misses is a carry that runs on: a limb of 999,999,999 that
// takes a carry in reaches BASE itself. The block notices, and goes over its
// limbs once more in order.
// ---------------------------------------------------------------------------
namespace {

const std::size_t CARRY_BLOCK = 64;

// r[0, n) = a[0, n) + b[0, n), base 1e9; returns the carry out. r may be a or b.
uint32_t sumLimbs(uint32_t* r, const uint32_t* a, const uint32_t* b, std::size_t n) {
    const uint32_t B = BigInt::BASE;
    uint32_t c = 0;
    std::size_t i = 0;
    for (; i + CARRY_BLOCK <= n; i += CARRY_BLOCK) {
        uint32_t t[CARRY_BLOCK + 1], full = 0;       // t[k + 1] is limb k's sum
        t[0] = c ? B : 0;
        for (std::size_t k = 0; k < CARRY_BLOCK; k++) t[k + 1] = a[i + k] + b[i + k];
        for (std::size_t k = 0; k < CARRY_BLOCK; k++) {
            const uint32_t s = t[k + 1], v = (s >= B ? s - B : s) + (t[k] >= B);
            full |= v == B;
            r[i + k] = v;
        }
        c = t[CARRY_BLOCK] >= B;
        if (full) {
            uint32_t on = 0;
            for (std::size_t k = 0; k < CARRY_BLOCK; k++) {
                const uint32_t v = r[i + k] + on;
                on = v >= B;
                r[i + k] = on ? v - B : v;
            }
            c += on;                                 // never both: a sum is under 2·BASE^n
        }
    }
    for (; i < n; i++) {
        const uint32_t t = a[i] + b[i] + c;
        c = t >= B;
        r[i] = c ? t - B : t;
    }
    return c;
}

// r[0, n) = a[0, n) - b[0, n); returns the borrow out. r may be a or b. The top
// bit of a 32-bit difference is its borrow, for limbs are under 2^30.
uint32_t diffLimbs(uint32_t* r, const uint32_t* a, const uint32_t* b, std::size_t n) {
    const uint32_t B = BigInt::BASE;
    uint32_t c = 0;
    std::size_t i = 0;
    for (; i + CARRY_BLOCK <= n; i += CARRY_BLOCK) {
        uint32_t t[CARRY_BLOCK + 1], below = 0;
        t[0] = c << 31;
        for (std::size_t k = 0; k < CARRY_BLOCK; k++) t[k + 1] = a[i + k] - b[i + k];
        for (std::size_t k = 0; k < CARRY_BLOCK; k++) {
            const uint32_t s = t[k + 1], v = s + ((0u - (s >> 31)) & B) - (t[k] >> 31);
            below |= v;
            r[i + k] = v;
        }
        c = t[CARRY_BLOCK] >> 31;
        if (below >> 31) {
            uint32_t on = 0;
            for (std::size_t k = 0; k < CARRY_BLOCK; k++) {
                const uint32_t v = r[i + k] - on;
                on = v >> 31;
                r[i + k] = on ? v + B : v;
            }
            c += on;
        }
    }
    for (; i < n; i++) {
        const uint32_t s = b[i] + c;
        c = a[i] < s;
        r[i] = c ? a[i] + B - s : a[i] - s;
    }
    return c;
}

} // namespace

BigInt BigInt::addMag(const BigInt& a, const BigInt& b) {
    // Sized once, the shorter one's limbs added into the longer one's
    const BigInt& lo = a.mag.size() >= b.mag.size() ? a : b;
    const BigInt& sh = &lo == &a ? b : a;
    const size_t n = lo.mag.size(), m = sh.mag.size();
    BigInt r;
    r.mag.resizeRaw(n + 1);
    uint32_t* o = r.mag.data();
    const uint32_t* x = lo.mag.data();
    uint32_t carry = sumLimbs(o, x, sh.mag.data(), m);
    size_t i = m;
    for (; carry && i < n; i++) { const uint32_t c = x[i] + 1; carry = c == BASE; o[i] = carry ? 0 : c; }
    std::copy(x + i, x + n, o + i);
    o[n] = carry;
    r.sign = 1;
    r.trim();
    return r;
}

BigInt BigInt::subMag(const BigInt& a, const BigInt& b) { // assumes |a| >= |b|
    const size_t n = a.mag.size(), m = b.mag.size();
    BigInt r;
    r.mag.resizeRaw(n);
    uint32_t* o = r.mag.data();
    const uint32_t* x = a.mag.data();
    uint32_t borrow = diffLimbs(o, x, b.mag.data(), m);
    size_t i = m;
    for (; borrow && i < n; i++) { borrow = x[i] == 0; o[i] = borrow ? BASE - 1 : x[i] - 1; }
    std::copy(x + i, x + n, o + i);
    r.sign = 1;
    r.trim();
    return r;
}

BigInt BigInt::operator-() const { BigInt c = *this; c.sign = -c.sign; return c; }

// a + b, with b's sign read as `bSign`, so a difference copies nothing
static BigInt addSigned(const BigInt& a, const BigInt& b, int bSign) {
    if (a.sign == 0) { BigInt r = b; r.sign = bSign; return r; }
    if (bSign == 0) return a;
    BigInt r;
    if (a.sign == bSign) { r = BigInt::addMag(a, b); r.sign = bSign; return r; }
    const int m = BigInt::cmpMag(a, b);
    if (m == 0) return r;
    r = m > 0 ? BigInt::subMag(a, b) : BigInt::subMag(b, a);
    r.sign = m > 0 ? a.sign : bSign;
    return r;
}
BigInt BigInt::operator+(const BigInt& o) const { return addSigned(*this, o, o.sign); }
BigInt BigInt::operator-(const BigInt& o) const { return addSigned(*this, o, -o.sign); }

// The magnitude as a uint64. Only valid when fitsU64(), which is what the two
// fast paths below check first; the intermediate never overflows because that
// guarantee bounds the whole value by 2^64-1.
static inline unsigned long long magU64(const BigInt& x) {
    unsigned long long v = 0;
    for (std::size_t i = x.mag.size(); i-- > 0;) v = v * 1000000000ull + x.mag[i];
    return v;
}
// Rebuild a BigInt from a magnitude and a sign; a zero magnitude is sign 0,
// which is the invariant trim() maintains everywhere else.
static inline BigInt fromMagU64(unsigned long long m, int sign) {
    BigInt r;
    while (m) { r.mag.push_back((uint32_t)(m % 1000000000ull)); m /= 1000000000ull; }
    r.sign = r.mag.empty() ? 0 : sign;
    return r;
}
BigInt BigInt::fromU64(unsigned long long m) { return fromMagU64(m, 1); }

#if defined(__SIZEOF_INT128__)
// The same two helpers one limb-width up. Values in the 64-128 bit band are
// where real arithmetic lives once it stops fitting a machine word — Pollard
// rho squares a ~1e17 modulus into ~1e34 on every step — and the base-1e9 long
// division below pays a heap allocation per quotient limb to get there.
static inline unsigned __int128 magU128(const BigInt& x) {
    unsigned __int128 v = 0;
    for (std::size_t i = x.mag.size(); i-- > 0;) v = v * 1000000000u + x.mag[i];
    return v;
}
static inline BigInt fromMagU128(unsigned __int128 m, int sign) {
    BigInt r;
    while (m) { r.mag.push_back((uint32_t)(m % 1000000000u)); m /= 1000000000u; }
    r.sign = r.mag.empty() ? 0 : sign;
    return r;
}
#endif

// Multiply a magnitude by a SINGLE limb. The general kernel below
// (mulSchoolLimbs) sums its products into 64-bit columns and carries them in a
// second pass, through a scratch array; with one limb on one side there is
// nothing to batch, and keeping the carry in a register does the whole product
// in one pass. A running product (`$f *= $_`, factorials, radix scaling) is
// entirely this shape.
//
// One limb of that pass: `d[i] = s[i]*m + carry`, base 1e9.
//
// This folds the carry into the product BEFORE splitting it, which puts the
// division by 1e9 on the carry chain — deliberately. The alternative, splitting
// s[i]*m first so that only an add and a conditional subtract depend on the
// carry, has a three-cycle chain instead of seven, and it WAS the faster form
// while the loop ran one chain. It is not any more: mulRunK below runs eight
// independent chains, so no chain's latency is on the critical path, and what is
// left to pay is instructions. This shape is six of them — load, umaddl, umulh,
// shift, msub, store — against the split form's twelve. Measured on the
// factorial kernel at K=8, all three forms in one harness: fold-first 2.46 ms,
// a reciprocal-of-m form 2.80 (M = ceil(2^64*m/1e9), two multiply-highs in place
// of the divide — same three multiply-class ops, the real floor here, and four
// more scalar ones), split-first 3.48.
//
// p cannot overflow, and carry stays below BASE, by induction: s[i] and m are
// both < BASE and carry < BASE, so p <= (BASE-1)^2 + BASE-1 < 1e18 < 2^63 and
// q = p/BASE <= BASE-1.
static inline void mulStep(uint32_t* d, const uint32_t* s, std::size_t i,
                           uint32_t m, uint32_t& carry) {
    uint64_t p = (uint64_t)s[i] * m + carry;
    uint64_t q = p / BigInt::BASE;              // a multiply-high and a shift
    d[i] = (uint32_t)(p - q * BigInt::BASE);    // one fused multiply-subtract
    carry = (uint32_t)q;
}

// Add one limb into position k and let it ripple. Both addends are < BASE, so
// the sum is < 2^31 and the carry out is 0 or 1; the ripple stops at the first
// limb that does not overflow, which is the first one on all but a vanishing
// fraction of calls. It cannot run past `n`: the caller's array is sized to hold
// the whole product, and a partial sum of a value is bounded by that value —
// the `k <= n` guard is a belt on top of that, not the reason it terminates.
static inline void addLimbAt(uint32_t* d, std::size_t k, std::size_t n, uint32_t c) {
    while (c && k <= n) {
        uint32_t v = d[k] + c;
        if (v >= BigInt::BASE) { d[k] = v - BigInt::BASE; c = 1; }
        else { d[k] = v; c = 0; }
        k++;
    }
}

// dst[0..n] = src[0..n-1] * m, dst == src allowed. n >= 1, m in [2, BASE).
//
// THE CARRY CHAIN WAS THE WHOLE COST. Every limb's carry feeds the next one, so
// a single-chain loop can only retire one limb per round trip through that
// dependency however wide the core is — measured, about five cycles a limb where
// the instruction count says one and a half.
//
// So run K chains. Cut the magnitude into K contiguous segments, give each its
// own carry starting at zero, and interleave their steps in one loop body. The
// chains are independent, so they issue in parallel and the loop becomes
// throughput-bound instead of latency-bound.
//
// What that owes afterwards is K-1 carries: segment j's carry-out belongs at the
// first limb of segment j+1, which was computed as if nothing came in from below.
// Paying it back is addLimbAt, and the payments commute — each is an addition of
// a fixed amount at a fixed position — so the order does not matter and a ripple
// running on into a later segment is still just an addition on the array.
//
// Short magnitudes keep a single chain: K chains need K segments' worth of work
// in flight to pay for the fold-back, and below a couple of dozen limbs there is
// nothing to overlap.
template <std::size_t K>
static inline void mulRunK(uint32_t* d, const uint32_t* s, std::size_t n, uint32_t m) {
    const std::size_t q = n / K;
    uint32_t c[K] = {0};
    for (std::size_t i = 0; i < q; i++)
        for (std::size_t j = 0; j < K; j++) mulStep(d + j * q, s + j * q, i, m, c[j]);
    // n % K leftovers belong to the last segment, which runs past q
    for (std::size_t i = q; i < n - (K - 1) * q; i++)
        mulStep(d + (K - 1) * q, s + (K - 1) * q, i, m, c[K - 1]);
    d[n] = c[K - 1];
    for (std::size_t j = 0; j + 1 < K; j++) addLimbAt(d, (j + 1) * q, n, c[j]);
}

static void mulRun(uint32_t* d, const uint32_t* s, std::size_t n, uint32_t m) {
    // Eight measured best on an M1 over the factorial kernel: 4 and 6 are within
    // 3%, 2 is 1.5x worse, 16 gives the fold-back more segments than the loop
    // saves. Below 32 limbs there are fewer than four limbs per segment and the
    // single chain wins outright.
    if (n >= 32) { mulRunK<8>(d, s, n, m); return; }
    uint32_t carry = 0;
    for (std::size_t i = 0; i < n; i++) mulStep(d, s, i, m, carry);
    d[n] = carry;
}

static BigInt mulLimb(const BigInt& a, uint32_t m) {
    BigInt r;
    if (m == 0 || a.sign == 0) return r;
    const std::size_t n = a.mag.size();
    r.mag.resizeRaw(n + 1);
    mulRun(r.mag.data(), a.mag.data(), n, m);
    r.sign = a.sign;
    r.trim();
    return r;
}

// The same kernel over the magnitude it is handed rather than a fresh one. The
// extra limb is pushed FIRST so the carry always has somewhere to land, and
// push_back grows geometrically — so a product that runs for thousands of steps
// pays an amortised O(1) reallocation per step instead of an allocation, a
// zero-fill and a free every step.
void BigInt::mulLimbInPlace(uint32_t m) {
    if (sign == 0) return;
    if (m == 1) return;
    if (m == 0) { mag.clear(); sign = 0; return; }
    const std::size_t n = mag.size();
    mag.push_back(0);
    mulRun(mag.data(), mag.data(), n, m);
    trim();
}

// ---------------------------------------------------------------------------
// Multiplication past a limb: schoolbook below KARATSUBA_LIMBS_MIN limbs,
// Karatsuba above it, the longer operand in slices when the two differ.
//
// Measured on an M3 against the schoolbook loop this replaces, which split
// every product with a `% BASE` and a `/ BASE`: 1.2x at 12 limbs, 4x at 32,
// 6.5x at 64 (the kernel alone), then 17x at 1,000 limbs, 36x at 7,000 and
// 54x at 20,000 as Karatsuba takes over. `2 ** 1_000_000` went from 1.46 s
// to 0.04 s.
//
// The `**` work budget (g_bigIntBudget) is paid in mulSchoolLimbs, before each
// block of products runs: every limb product any multiplication makes is made
// there, at the Karatsuba leaves too, so it counts the work actually done.
// ---------------------------------------------------------------------------
static std::atomic<int>& rangeProductFree();   // the spare threads, below
static bool rangeProductTakeThread();

namespace {

typedef std::vector<uint32_t> Limbs;
const uint32_t LBASE = BigInt::BASE;

// r[0, n) += a[0, n) and r[0, n) -= a[0, n): the carry or the borrow out
inline uint32_t addLimbs(uint32_t* r, const uint32_t* a, std::size_t n) { return sumLimbs(r, r, a, n); }
inline uint32_t subLimbs(uint32_t* r, const uint32_t* a, std::size_t n) { return diffLimbs(r, r, a, n); }

// a carry of 0 or 1 added at r[0] and carried up through r[0, n); returns
// what carries out
uint32_t rippleLimbs(uint32_t* r, std::size_t n, uint32_t c) {
    for (std::size_t i = 0; c && i < n; i++) {
        if (++r[i] == LBASE) r[i] = 0;
        else c = 0;
    }
    return c;
}

// r[0, na + nb) = a·b, with acc scratch of na + nb words. Columns are summed
// in 64 bits and carried once every 18 rows instead of once per product: a
// row adds at most one product under 1e18 to a column, and 18 of them on top
// of a carried limb stay under 1.8e19 < 2^64. The inner loop is then a bare
// widening multiply-add, which vectorises — fast enough that Karatsuba only
// pays from about a hundred limbs.
void mulSchoolLimbs(uint32_t* r, const uint32_t* a, std::size_t na,
                    const uint32_t* b, std::size_t nb, uint64_t* acc) {
    if (unsigned long long* const budget = g_bigIntBudget) {   // paid before it runs
        const unsigned long long cost = (unsigned long long)na * nb;
        if (*budget < cost) throw BigIntBudgetExceeded{};
        *budget -= cost;
    }
    const std::size_t n = na + nb;
    std::fill(acc, acc + n, (uint64_t)0);
    std::size_t from = 0;                            // the first row not carried yet
    for (std::size_t i = 0; i < na; i++) {
        const uint64_t x = a[i];
        uint64_t* p = acc + i;
        for (std::size_t j = 0; j < nb; j++) p[j] += x * b[j];
        if (i + 1 == na || i + 1 - from == 18) {
            uint64_t c = 0;
            for (std::size_t k = from; k < n && (k < i + nb || c); k++) {
                const uint64_t t = acc[k] + c;
                c = t / LBASE;
                acc[k] = t - c * LBASE;
            }
            from = i + 1;
        }
    }
    for (std::size_t k = 0; k < n; k++) r[k] = (uint32_t)acc[k];
}

// Converting 1M and 10M random bits back, 96 and 128 measured alike and
// best; 64 and 192 were 5-10% slower, 32 and 256 slower still. Over plain
// products of 100 to 20,000 limbs (48 to 160 tried), 96 was best or within a
// few percent at every size but 3,000 limbs, where it was 15% behind.
const std::size_t KARATSUBA_LIMBS_MIN = 96;

std::size_t karatsubaLimbsScratch(std::size_t n) {
    if (n < KARATSUBA_LIMBS_MIN) return 0;
    const std::size_t h = (n + 1) / 2;
    return 4 * h + std::max(2 * h + 1, karatsubaLimbsScratch(h));
}

// d = |x - y| over n limbs; true when x < y
bool absDiffLimbs(uint32_t* d, const uint32_t* x, const uint32_t* y, std::size_t n) {
    std::size_t i = n;
    while (i > 0 && x[i - 1] == y[i - 1]) i--;
    const bool neg = i > 0 && x[i - 1] < y[i - 1];
    if (neg) std::swap(x, y);
    std::copy(x, x + n, d);
    subLimbs(d, y, n);
    return neg;
}

// r[0, 2n) = a·b for two n-limb operands, s scratch of karatsubaLimbsScratch(n)
// limbs: karatsuba() below (in the binary section), step for step, in base 1e9
void karatsubaLimbs(uint32_t* r, const uint32_t* a, const uint32_t* b, std::size_t n, uint32_t* s) {
    if (n < KARATSUBA_LIMBS_MIN) {
        uint64_t acc[2 * KARATSUBA_LIMBS_MIN];
        mulSchoolLimbs(r, a, n, b, n, acc);
        return;
    }
    const std::size_t h = (n + 1) / 2, l = n - h;
    uint32_t* da = s;
    uint32_t* db = s + h;
    uint32_t* t = s + 2 * h;
    uint32_t* rest = s + 4 * h;
    std::copy(a + h, a + n, t);
    if (l < h) t[l] = 0;
    const bool negA = absDiffLimbs(da, a, t, h);
    std::copy(b + h, b + n, t);
    if (l < h) t[l] = 0;
    const bool negB = absDiffLimbs(db, b, t, h);
    karatsubaLimbs(r, a, b, h, rest);
    karatsubaLimbs(r + 2 * h, a + h, b + h, l, rest);
    karatsubaLimbs(t, da, db, h, rest);
    uint32_t* mid = rest;
    std::copy(r, r + 2 * h, mid);
    mid[2 * h] = 0;
    rippleLimbs(mid + 2 * l, 2 * h + 1 - 2 * l, addLimbs(mid, r + 2 * h, 2 * l));
    if (negA == negB) mid[2 * h] -= subLimbs(mid, t, 2 * h);
    else mid[2 * h] += addLimbs(mid, t, 2 * h);
    const std::size_t len = std::min(2 * h + 1, 2 * n - h);
    rippleLimbs(r + h + len, 2 * n - h - len, addLimbs(r + h, mid, len));
}

// ---------------------------------------------------------------------------
// Multiplication by number-theoretic transform, for operands too long for
// Karatsuba to be the fast way. The limbs are the coefficients of two
// polynomials in x = 1e9; their product's coefficients are a convolution,
// which a transform turns into a pointwise product. Each coefficient of the
// convolution is under nb * 1e18, so it is computed modulo three primes whose
// product (7.9e25) is larger, and put back together by the Chinese remainder
// theorem straight into base-1e9 limbs and their carry. Everything is 32-bit
// residues and 64-bit products: no 128-bit type, so it builds everywhere.
//
// The cost grows as n log n where Karatsuba's grows as n^1.58: over a few
// thousand limbs the transform wins, and by a hundred thousand limbs (900,000
// digits) it is many times faster.
// ---------------------------------------------------------------------------

// Arithmetic modulo a prime P < 2^30 in Montgomery form (x·2^32 mod P), the
// prime a template argument so every reduction is by a constant.
template <uint32_t P, uint32_t G>
struct NttPrime {
    static constexpr uint32_t mod = P;
    static constexpr uint32_t ninv() {   // -P^-1 mod 2^32, by Newton's iteration
        uint32_t x = P;
        for (int i = 0; i < 5; i++) x *= 2u - P * x;
        return 0u - x;
    }
    static constexpr uint32_t NINV = ninv();
    static constexpr uint32_t R2 = (uint32_t)((((uint64_t)1 << 32) % P) * (((uint64_t)1 << 32) % P) % P);
    static uint32_t reduce(uint64_t x) {   // x < P·2^32 → x·2^-32 mod P
        const uint32_t m = (uint32_t)x * NINV;
        const uint32_t t = (uint32_t)((x + (uint64_t)m * P) >> 32);
        return t >= P ? t - P : t;
    }
    static uint32_t mul(uint32_t a, uint32_t b) { return reduce((uint64_t)a * b); }
    static uint32_t add(uint32_t a, uint32_t b) { const uint32_t s = a + b; return s >= P ? s - P : s; }
    static uint32_t sub(uint32_t a, uint32_t b) { return a >= b ? a - b : a + P - b; }
    static uint32_t to(uint32_t a) { return mul(a, R2); }
    static uint32_t from(uint32_t a) { return reduce(a); }
    static uint32_t pow(uint32_t b, uint64_t e) {   // b in Montgomery form
        uint32_t r = to(1);
        for (; e; e >>= 1, b = mul(b, b)) if (e & 1) r = mul(r, b);
        return r;
    }
    // w[len + j] = (the 2len-th root of unity)^j for every power-of-two len < n,
    // forward or inverse
    static std::vector<uint32_t> roots(std::size_t n, bool inverse) {
        std::vector<uint32_t> w(std::max<std::size_t>(n, 2));
        for (std::size_t len = 1; len < n; len <<= 1) {
            uint32_t z = pow(to(G), (P - 1) / (2 * len));
            if (inverse) z = pow(z, P - 2);
            uint32_t c = to(1);
            for (std::size_t j = 0; j < len; j++) { w[len + j] = c; c = mul(c, z); }
        }
        return w;
    }
    // decimation in frequency: natural order in, bit-reversed order out
    static void forward(uint32_t* a, std::size_t n, const uint32_t* w) {
        for (std::size_t len = n >> 1; len >= 1; len >>= 1)
            for (std::size_t i = 0; i < n; i += 2 * len)
                for (std::size_t j = 0; j < len; j++) {
                    const uint32_t u = a[i + j], v = a[i + j + len];
                    a[i + j] = add(u, v);
                    a[i + j + len] = mul(sub(u, v), w[len + j]);
                }
    }
    // decimation in time with the inverse roots: bit-reversed in, natural out
    // (times n, which the caller divides out)
    static void inverse(uint32_t* a, std::size_t n, const uint32_t* w) {
        for (std::size_t len = 1; len < n; len <<= 1)
            for (std::size_t i = 0; i < n; i += 2 * len)
                for (std::size_t j = 0; j < len; j++) {
                    const uint32_t u = a[i + j], v = mul(a[i + j + len], w[len + j]);
                    a[i + j] = add(u, v);
                    a[i + j + len] = sub(u, v);
                }
    }
    // the cyclic convolution of a and b (both n long, n a power of two) mod P,
    // as plain residues
    static std::vector<uint32_t> convolve(const uint32_t* a, std::size_t na, const uint32_t* b, std::size_t nb,
                                          std::size_t n) {
        // (a limb is under 1e9 < 2^32, which `to` takes as it is: no `% P`)
        // A square transforms its one operand once: two transforms, not three
        const bool square = a == b && na == nb;
        std::vector<uint32_t> fa(n, 0), fb(square ? 0 : n, 0);
        for (std::size_t i = 0; i < na; i++) fa[i] = to(a[i]);
        if (!square) for (std::size_t i = 0; i < nb; i++) fb[i] = to(b[i]);
        // The tables depend only on each len, not on n, so one table serves
        // every shorter transform: kept per thread and grown when a longer
        // product comes along (a product tree asks for every size many times)
        thread_local std::vector<uint32_t> w, wi;
        if (w.size() < n) { w = roots(n, false); wi = roots(n, true); }
        forward(fa.data(), n, w.data());
        if (square) for (std::size_t i = 0; i < n; i++) fa[i] = mul(fa[i], fa[i]);
        else {
            forward(fb.data(), n, w.data());
            for (std::size_t i = 0; i < n; i++) fa[i] = mul(fa[i], fb[i]);
        }
        inverse(fa.data(), n, wi.data());
        const uint32_t ninvN = pow(to((uint32_t)(n % P)), P - 2);
        for (std::size_t i = 0; i < n; i++) fa[i] = from(mul(fa[i], ninvN));
        return fa;
    }
};
using NttP1 = NttPrime<998244353u, 3u>;   // 119·2^23 + 1
using NttP2 = NttPrime<167772161u, 3u>;   //   5·2^25 + 1
using NttP3 = NttPrime<469762049u, 3u>;   //   7·2^26 + 1

// From here the transform is the faster multiply; NTT_LIMBS_MAX is the longest
// product the first prime's roots of unity reach (2^23 limbs, 75M digits).
const std::size_t NTT_LIMBS_MIN = 1500;
const std::size_t NTT_LIMBS_MAX = (std::size_t)1 << 23;

uint64_t mulModSmall(uint64_t a, uint64_t b, uint64_t m) { return a * b % m; }   // a, b < m < 2^30
uint64_t powModSmall(uint64_t b, uint64_t e, uint64_t m) {
    uint64_t r = 1;
    for (b %= m; e; e >>= 1, b = b * b % m) if (e & 1) r = r * b % m;
    return r;
}

// r[0, na + nb) = a·b by transform; na + nb <= NTT_LIMBS_MAX
void nttMulMag(uint32_t* r, const uint32_t* a, std::size_t na, const uint32_t* b, std::size_t nb) {
    std::size_t n = 1;
    while (n < na + nb - 1) n <<= 1;
    if (unsigned long long* const budget = g_bigIntBudget) {   // the work, in the leaf kernel's units
        unsigned long long lg = 0;
        for (std::size_t k = n; k > 1; k >>= 1) lg++;
        const unsigned long long cost = 9ull * n * (lg + 1);
        if (*budget < cost) throw BigIntBudgetExceeded{};
        *budget -= cost;
    }
    // The three primes' transforms share nothing: a large product runs the
    // second and third on spare threads when there are any
    auto spare = [&](auto conv) -> std::future<std::vector<uint32_t>> {
        if (n < ((std::size_t)1 << 15) || g_bigIntBudget || !rangeProductTakeThread()) return {};
        try {
            return std::async(std::launch::async, [=] {
                struct Give { ~Give() { rangeProductFree().fetch_add(1, std::memory_order_release); } } give;
                return conv(a, na, b, nb, n);
            });
        }
        catch (const std::system_error&) { rangeProductFree().fetch_add(1, std::memory_order_release); return {}; }
    };
    std::future<std::vector<uint32_t>> f2 = spare(&NttP2::convolve), f3 = spare(&NttP3::convolve);
    const std::vector<uint32_t> c1 = NttP1::convolve(a, na, b, nb, n);
    const std::vector<uint32_t> c2 = f2.valid() ? f2.get() : NttP2::convolve(a, na, b, nb, n);
    const std::vector<uint32_t> c3 = f3.valid() ? f3.get() : NttP3::convolve(a, na, b, nb, n);
    const uint64_t p1 = NttP1::mod, p2 = NttP2::mod, p3 = NttP3::mod;
    const uint64_t p1inv2 = powModSmall(p1, p2 - 2, p2);              // p1^-1 mod p2
    const uint64_t p12 = p1 * p2;                                      // 1.7e17
    const uint64_t p12inv3 = powModSmall(p12 % p3, p3 - 2, p3);       // (p1·p2)^-1 mod p3
    const uint64_t p12hi = p12 / LBASE, p12lo = p12 % LBASE;
    uint64_t carry = 0;
    const std::size_t len = na + nb;
    for (std::size_t k = 0; k < len; k++) {
        uint64_t x1 = 0, x2 = 0, x3 = 0;
        if (k < n) { x1 = c1[k]; x2 = c2[k]; x3 = c3[k]; }
        // Garner: x = x1 + p1·u + p1·p2·v with u < p2, v < p3
        const uint64_t u = mulModSmall((x2 + p2 - x1 % p2) % p2, p1inv2, p2);
        const uint64_t t = x1 + p1 * u;                                // < p1·p2
        const uint64_t v = mulModSmall((x3 + p3 - t % p3) % p3, p12inv3, p3);
        // x + carry = t + v·p12 + carry, split at 1e9: v·p12lo and v·p12hi each fit
        const uint64_t s = t + v * p12lo + carry;                       // < 1e18
        r[k] = (uint32_t)(s % LBASE);
        carry = s / LBASE + v * p12hi;
    }
}

// r[0, na + nb) = a·b for na, nb >= 1: below the Karatsuba size the shorter
// operand in rows of the schoolbook kernel; from NTT_LIMBS_MIN, by transform;
// between, the longer operand in slices the length of the shorter, each a
// balanced Karatsuba product added in at its offset. The slice left over is a
// product of its own length: padded to a whole one it cost a whole one, and
// 1,001 limbs by 1,000 took twice as long as 1,000 by 1,000. (Padding is the
// cheaper way from about two thirds of a slice, measured at 100 to 1,400 limbs.)
void mulMag(uint32_t* r, const uint32_t* a, std::size_t na, const uint32_t* b, std::size_t nb) {
    if (na < nb) { std::swap(a, b); std::swap(na, nb); }
    if (nb < KARATSUBA_LIMBS_MIN) {
        uint64_t small[4 * KARATSUBA_LIMBS_MIN];
        if (na + nb <= 4 * KARATSUBA_LIMBS_MIN) { mulSchoolLimbs(r, b, nb, a, na, small); return; }
        std::vector<uint64_t> acc(na + nb);
        mulSchoolLimbs(r, b, nb, a, na, acc.data());
        return;
    }
    if (nb >= NTT_LIMBS_MIN && na + nb <= NTT_LIMBS_MAX) { nttMulMag(r, a, na, b, nb); return; }
    std::fill(r, r + na + nb, 0u);
    Limbs scratch(karatsubaLimbsScratch(nb)), prod(2 * nb), slice;
    for (std::size_t at = 0; at < na; at += nb) {
        const std::size_t k = std::min(nb, na - at);
        const uint32_t* as = a + at;
        if (3 * k < 2 * nb) mulMag(prod.data(), b, nb, as, k);
        else {
            if (k < nb) {
                slice.assign(as, as + k);
                slice.resize(nb);
                as = slice.data();
            }
            karatsubaLimbs(prod.data(), as, b, nb, scratch.data());
        }
        const std::size_t len = nb + k;
        rippleLimbs(r + at + len, na + nb - at - len, addLimbs(r + at, prod.data(), len));
    }
}

// a·b at any sizes, with no leading zero limbs
Limbs mulLimbs(const Limbs& a, const Limbs& b) {
    if (a.empty() || b.empty()) return Limbs();
    Limbs r(a.size() + b.size());
    mulMag(r.data(), a.data(), a.size(), b.data(), b.size());
    while (!r.empty() && r.back() == 0) r.pop_back();
    return r;
}

} // namespace

BigInt BigInt::operator*(const BigInt& o) const {
    if (sign == 0 || o.sign == 0) return BigInt();
#if defined(__SIZEOF_INT128__)
    // (2^64-1)^2 < 2^128, so two u64 magnitudes always multiply exactly into a
    // u128 — one hardware multiply in place of any base-1e9 loop.
    if (fitsU64() && o.fitsU64())
        return fromMagU128((unsigned __int128)magU64(*this) * magU64(o), sign * o.sign);
#endif
    // Exactly one of the two is a single limb: one pass, carry in a register.
    if (o.mag.size() == 1) { BigInt r = mulLimb(*this, o.mag[0]); if (r.sign) r.sign = sign * o.sign; return r; }
    if (mag.size() == 1)   { BigInt r = mulLimb(o, mag[0]);       if (r.sign) r.sign = sign * o.sign; return r; }
    BigInt r;
    r.mag.resizeRaw(mag.size() + o.mag.size());
    mulMag(r.mag.data(), mag.data(), mag.size(), o.mag.data(), o.mag.size());
    r.sign = sign * o.sign;
    r.trim();
    return r;
}

// The product of every integer from lo to hi, 1 <= lo <= hi — `[*] 1..n`.
//
// Multiplying them in order is a running product: each step multiplies an
// accumulator that is already most of the answer by one small number, so the
// whole costs the square of the answer's length. Splitting the range in half
// and multiplying the two halves' products makes the large multiplications
// few and balanced, which is the shape Karatsuba is fast on. `[*] 1..100000`
// went from 1.39 s to 0.10 s on an M-series Mac, `[*] 1..10000` from 13 ms to
// 2. Below two dozen numbers a part is a running product again, in a machine
// word for as long as it fits.
//
// The recursion splits by count, so it is log2(n) deep and holds no more than
// one partial product per level.
static BigInt rangeProductSerial(unsigned long long lo, unsigned long long hi) {
    if (hi - lo < 24) {
        BigInt r(1);
        unsigned long long p = 1;
        for (unsigned long long k = lo;; k++) {
            if (p > ~0ull / k) { r = r * BigInt::fromU64(p); p = 1; }
            p *= k;
            if (k == hi) break;
        }
        return r * BigInt::fromU64(p);
    }
    const unsigned long long mid = lo + (hi - lo) / 2;
    return rangeProductSerial(lo, mid) * rangeProductSerial(mid + 1, hi);
}

// The two halves of a node share nothing, so the top of the tree runs on
// several cores: each split hands its left half to a new thread while the
// calling thread takes the right, as long as a spare thread is free and the
// halves are big enough to repay one. Below that, each thread is the serial
// tree. A node's own multiply, once it is large, spreads its three transforms
// over spare threads too (nttMulMag), but no further, so at the root the gain
// is well under the core count.
//
// The spare threads are counted for the whole process, not per call: one fewer
// than the cores, at most seven. Ten Raku threads each computing a big
// factorial share those seven instead of starting seventy, and a split that
// finds none free runs on its own thread and asks again one level down, where
// a thread another call has finished with may be waiting.
//
// Serial when RAKUPP_GIL=1 or RAKUPP_PARALLEL=0 (the switches the hyper pool
// reads), in a WebAssembly build without threads, and under the `**` work
// budget, whose counter is the calling thread's alone. A thread that will not
// start leaves that half to the caller.
static std::atomic<int>& rangeProductFree() {
    static std::atomic<int> spare{[] {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
        return 0;
#else
        const char* g = std::getenv("RAKUPP_GIL");
        const char* p = std::getenv("RAKUPP_PARALLEL");
        if ((g && *g && std::string(g) != "0") || (p && std::string(p) == "0")) return 0;
        const unsigned hc = std::thread::hardware_concurrency();
        return hc > 1 ? (int)std::min(hc, 8u) - 1 : 0;
#endif
    }()};
    return spare;
}

static bool rangeProductTakeThread() {
    std::atomic<int>& f = rangeProductFree();
    int n = f.load(std::memory_order_relaxed);
    while (n > 0)
        if (f.compare_exchange_weak(n, n - 1, std::memory_order_acquire)) return true;
    return false;
}

static BigInt rangeProductPar(unsigned long long lo, unsigned long long hi) {
    static constexpr unsigned long long kMinHalf = 20000;   // numbers per half worth a thread
    if (hi - lo < 2 * kMinHalf) return rangeProductSerial(lo, hi);
    const unsigned long long mid = lo + (hi - lo) / 2;
    if (!rangeProductTakeThread()) return rangeProductPar(lo, mid) * rangeProductPar(mid + 1, hi);
    std::future<BigInt> left;
    try {
        left = std::async(std::launch::async, [lo, mid] {
            struct Give { ~Give() { rangeProductFree().fetch_add(1, std::memory_order_release); } } give;
            return rangeProductPar(lo, mid);
        });
    }
    catch (const std::system_error&) {
        rangeProductFree().fetch_add(1, std::memory_order_release);
        return rangeProductSerial(lo, hi);
    }
    BigInt right = rangeProductPar(mid + 1, hi);
    return left.get() * right;
}

// n! by prime swing (Luschny): n! = ((n/2)!)² · swing(n), where swing(n) =
// n!/((n/2)!)² holds each prime p <= n to the power sum over k of
// floor(n/p^k) mod 2 — a prime past n/2 once, one in (n/3, n/2] not at all —
// and every such prime power is at most n. So the large multiplications are
// squares of numbers half the size, which the transform does with two
// passes in place of three, and the products of the swing's primes are
// trees over n/ln n inputs where the range tree has n.
static BigInt listProduct(const uint64_t* v, std::size_t n) {
    if (n < 24) {
        BigInt r(1);
        unsigned long long p = 1;
        for (std::size_t i = 0; i < n; i++) {
            if (p > ~0ull / v[i]) { r = r * BigInt::fromU64(p); p = 1; }
            p *= v[i];
        }
        return r * BigInt::fromU64(p);
    }
    const std::size_t h = n / 2;
    return listProduct(v, h) * listProduct(v + h, n - h);
}

static BigInt swingOf(unsigned long long n, const std::vector<uint32_t>& primes) {
    std::vector<uint64_t> f;
    for (const uint32_t p : primes) {
        if (p > n) break;
        if (p > n / 2) { f.push_back(p); continue; }
        if (p > n / 3) continue;
        unsigned long long pe = 1;
        for (unsigned long long q = n / p; q; q /= p)
            if (q & 1) pe *= p;
        if (pe > 1) f.push_back(pe);
    }
    return listProduct(f.data(), f.size());
}

// The swings of n, n/2, n/4… share nothing, so they are all computed first,
// on spare threads where there are any; the squarings that join them follow,
// from the smallest
static BigInt swingFactorial(unsigned long long n, const std::vector<uint32_t>& primes) {
    std::vector<unsigned long long> levels;
    for (unsigned long long m = n; m >= 64; m /= 2) levels.push_back(m);
    std::vector<BigInt> sw(levels.size());
    std::vector<std::future<void>> pending;
    for (std::size_t i = 0; i < levels.size(); i++) {
        if (rangeProductTakeThread()) {
            try {
                pending.push_back(std::async(std::launch::async, [&sw, &levels, &primes, i] {
                    struct Give { ~Give() { rangeProductFree().fetch_add(1, std::memory_order_release); } } give;
                    sw[i] = swingOf(levels[i], primes);
                }));
                continue;
            }
            catch (const std::system_error&) { rangeProductFree().fetch_add(1, std::memory_order_release); }
        }
        sw[i] = swingOf(levels[i], primes);
    }
    for (auto& f : pending) f.get();
    BigInt r = rangeProductSerial(1, levels.empty() ? std::max(n, 1ull) : levels.back() / 2);
    for (std::size_t i = levels.size(); i-- > 0;) r = r * r * sw[i];
    return r;
}

static BigInt primeSwingFactorial(unsigned long long n) {
    std::vector<uint8_t> comp(n / 2 + 1, 0);   // comp[i]: 2i+1 is composite
    std::vector<uint32_t> primes{2};
    for (unsigned long long i = 1; 2 * i + 1 <= n; i++) {
        if (comp[i]) continue;
        const unsigned long long p = 2 * i + 1;
        primes.push_back((uint32_t)p);
        for (unsigned long long m = p * p; m <= n; m += 2 * p) comp[m / 2] = 1;
    }
    return swingFactorial(n, primes);
}

// `[*] 1..n` is a factorial and goes by prime swing, from the size where that
// wins up to where its sieve (a byte per odd number) would pass 32 MB; any
// other range, and a factorial outside those bounds, is the range tree.
BigInt BigInt::rangeProduct(unsigned long long lo, unsigned long long hi) {
    if (g_bigIntBudget) return rangeProductSerial(lo, hi);
    if (lo == 1 && hi >= 2000 && hi <= (1ull << 26)) return primeSwingFactorial(hi);
    return rangeProductPar(lo, hi);
}

// ---------------------------------------------------------------------------
// Division past 128 bits.
//
// Long division works out one limb of the quotient at a time and subtracts that
// limb times the whole divisor, a limb-by-limb pass each time. Splitting it
// turns nearly all of those passes into a few large products (Burnikel and
// Ziegler): half of the quotient comes from the top of the dividend and the top
// half of the divisor alone, and what the rest of the divisor owes is one
// product, subtracted at once. The halves split in turn, down to
// DIVIDE_LIMBS_MIN limbs.
//
// So a division costs what its products do, and they are mulMag's: columns
// that vectorise, then Karatsuba, then the transform. Halving also beat
// Newton's iteration for the reciprocal at every length measured, 2,000 to
// 128,000 digits; the table is in docs/dev/plans/NUMERIC-KERNELS-PLAN.md.
//
// Everywhere below, v is the divisor scaled so that its top limb is at least
// BASE/2. That is what bounds an estimate made from the top limbs alone to two
// too many.
// ---------------------------------------------------------------------------
namespace {

// 8 to 16 measured alike from 100 to 64,000 digits, 24 and up were slower
const std::size_t DIVIDE_LIMBS_MIN = 12;

// q[0, n) = a[0, n) / d for one limb d; returns the remainder. q may be a.
uint32_t divideByLimb(uint32_t* q, const uint32_t* a, std::size_t n, uint32_t d) {
    uint64_t r = 0;
    for (std::size_t i = n; i-- > 0;) {
        const uint64_t t = r * LBASE + a[i], h = t / d;
        q[i] = (uint32_t)h;
        r = t - h * d;
    }
    return (uint32_t)r;
}

// u[0, n + qn) divided by v[0, n): q[0, qn) is the quotient and u[0, n) the
// remainder; u[n, n + qn) ends as zeros. Needs n >= 2 and u[qn, qn + n) < v, so that the
// quotient fits. Knuth's algorithm D; tmp is n + 1 limbs.
void divideSchool(uint32_t* q, uint32_t* u, const uint32_t* v, std::size_t n, std::size_t qn, uint32_t* tmp) {
    const uint64_t v1 = v[n - 1], v2 = v[n - 2];
    for (std::size_t j = qn; j-- > 0;) {
        uint32_t* const w = u + j;
        const uint64_t top = (uint64_t)w[n] * LBASE + w[n - 1];
        uint64_t h = top / v1, left = top - h * v1;
        while (h >= LBASE || h * v2 > left * LBASE + w[n - 2]) {
            h--;
            left += v1;
            if (left >= LBASE) break;
        }
        uint64_t owed = 0;                           // w -= h·v
        if (n < 32) {
            for (std::size_t i = 0; i < n; i++) {
                const uint64_t p = h * v[i] + owed;
                owed = p / LBASE;
                const uint32_t d = (uint32_t)(p - owed * LBASE), x = w[i];
                const bool under = x < d;
                w[i] = under ? x + LBASE - d : x - d;
                owed += under;
            }
        }
        else {                                       // (long enough for mulRun's chains)
            mulRun(tmp, v, n, (uint32_t)h);
            owed = (uint64_t)tmp[n] + diffLimbs(w, w, tmp, n);
        }
        if (w[n] < owed) {                           // one too many: add v back
            h--;
            addLimbs(w, v, n);
        }
        w[n] = 0;
        q[j] = (uint32_t)h;
    }
}

// The same for any qn <= n, by halves. tmp is n + 1 limbs.
void divideLimbs(uint32_t* q, uint32_t* u, const uint32_t* v, std::size_t n, std::size_t qn, uint32_t* tmp) {
    if (n <= DIVIDE_LIMBS_MIN || qn <= 2) { divideSchool(q, u, v, n, qn, tmp); return; }
    if (qn == n) {
        const std::size_t l = n / 2;
        divideLimbs(q + l, u + l, v, n, n - l, tmp);
        divideLimbs(q, u, v, n, l, tmp);
        return;
    }
    // A quotient shorter than the divisor: from the top qn limbs of v alone,
    // then less what the other k limbs of v owe
    const std::size_t k = n - qn;
    const uint32_t* const vtop = v + k;
    int64_t over = 0;                                // what u[0, n) stands for past its n limbs
    if (std::equal(vtop, vtop + qn, u + n)) {        // the quotient would be BASE^qn: one less
        std::fill(q, q + qn, LBASE - 1);
        std::fill(u + n, u + n + qn, 0u);
        over = addLimbs(u + k, vtop, qn);
    }
    else divideLimbs(q, u + k, vtop, qn, qn, tmp);
    mulMag(tmp, q, qn, v, k);
    over -= subLimbs(u, tmp, n);
    while (over < 0) {                               // twice at most
        for (std::size_t i = 0; q[i]-- == 0; i++) q[i] = LBASE - 1;
        over += addLimbs(u, v, n);
    }
}

} // namespace

// truncated division: q = trunc(a/b), r = a - q*b (sign of a)
void BigInt::divmod(const BigInt& a, const BigInt& b, BigInt& q, BigInt& r) {
    if (b.sign == 0) { q = BigInt(); r = BigInt(); return; }   // (the caller guards)
    if (cmpMag(a, b) < 0) {
        BigInt rem = a;
        q = BigInt();
        r = std::move(rem);
        return;
    }
    // One hardware divide when both fit 64 bits. Almost every Rat in real code
    // is small, and making one takes a gcd and two of these.
    if (a.fitsU64() && b.fitsU64()) {
        unsigned long long am = magU64(a), bm = magU64(b);
        const int sa = a.sign, sq = a.sign * b.sign;
        q = fromMagU64(am / bm, sq);
        r = fromMagU64(am % bm, sa);
        return;
    }
#if defined(__SIZEOF_INT128__)
    // …and one 128-bit divide for the next band up. `($x * $x + $c) % $n` with a
    // ~1e17 modulus lands here on every Pollard-rho step: the dividend is ~1e34.
    if (a.fitsU128() && b.fitsU128()) {
        unsigned __int128 am = magU128(a), bm = magU128(b);
        const int sa = a.sign, sq = a.sign * b.sign;
        q = fromMagU128(am / bm, sq);
        r = fromMagU128(am % bm, sa);
        return;
    }
#endif
    const std::size_t m = a.mag.size(), n = b.mag.size();
    BigInt quot, rem;                                // (q and r may be a and b)
    if (n == 1) {
        quot.mag.resizeRaw(m);
        rem.mag.push_back(divideByLimb(quot.mag.data(), a.mag.data(), m, b.mag[0]));
    }
    else {
        // The scaled dividend, the scaled divisor and the products, in one
        // piece: on the stack for the lengths a Rat's parts mostly have
        const std::size_t need = (m + 1) + (n + 1) + (n + 1), qn = m + 1 - n;
        uint32_t small[128];
        std::unique_ptr<uint32_t[]> large;
        if (need > 128) large.reset(new uint32_t[need]);
        uint32_t* const u = large ? large.get() : small;
        uint32_t* const v = u + m + 1;
        uint32_t* const tmp = v + n + 1;
        const uint32_t f = (uint32_t)((uint64_t)BASE / ((uint64_t)b.mag.back() + 1));
        mulRun(u, a.mag.data(), m, f);
        mulRun(v, b.mag.data(), n, f);
        quot.mag.resizeRaw(qn);
        // From the top, as many limbs of quotient at a time as the divisor has;
        // the odd ones first
        std::size_t at = qn, k = qn % n ? qn % n : n;
        for (; at; k = n) {
            at -= k;
            divideLimbs(quot.mag.data() + at, u + at, v, n, k, tmp);
        }
        rem.mag.resizeRaw(n);
        divideByLimb(rem.mag.data(), u, n, f);       // the scale divides it exactly
    }
    quot.sign = a.sign * b.sign;
    rem.sign = a.sign;
    quot.trim();
    rem.trim();
    q = std::move(quot);
    r = std::move(rem);
}

// A quotient of qn limbs is decided, nearly always, by the first qn + 2 limbs of
// the divisor and the dividend's down to the same place: call them v and u, and
// u = q·v + r. What was dropped can only lower a/b as far as u/(v + 1), which
// still has the quotient q when r >= q, and can never raise it to q + 1. An
// exact division is the case that has to go the long way.
BigInt BigInt::quotient(const BigInt& a, const BigInt& b) {
    BigInt q, r;
    const std::size_t m = a.mag.size(), n = b.mag.size(), keep = m + 1 - n + 2;
    if (m >= n && n >= 16 && keep + 8 <= n) {
        const std::size_t drop = n - keep;
        BigInt u, v;
        u.mag.assignFrom(a.mag.data() + drop, m - drop);
        v.mag.assignFrom(b.mag.data() + drop, keep);
        u.sign = v.sign = 1;
        divmod(u, v, q, r);
        if (cmpMag(r, q) >= 0) {
            if (q.sign) q.sign = a.sign * b.sign;
            return q;
        }
    }
    divmod(a, b, q, r);
    return q;
}

BigInt BigInt::pow(long long e) const {
    BigInt result(1), base = *this;
    while (e > 0) {
        if (e & 1) result = result * base;
        e >>= 1;
        if (e) base = base * base;   // not past the top bit: that square was never used
    }
    return result;
}

// ---------------------------------------------------------------------------
// The magnitude in binary.
//
// Base 1e9 answers most bit questions from a few limbs — bitLength and
// lowestSetBit below say which — but not all of them: 2**N and 2**N - 1 agree
// in every digit but the last, and divisibility by 2**N depends on all of
// them. Those convert, and so do `+&`, `+|` and `+^`, which are defined on the
// bits throughout (toBinary there, and fromBinary for the answer).
//
// Divide and conquer: split the limbs at a power of two h, convert both
// halves, and join them as hi·1e9^h + lo. Only the powers 1e9^(2^k) ever
// occur, each the square of the one before, so a conversion builds log2(limbs)
// of them. The joins are Karatsuba products, and that is what makes the whole
// subquadratic: each level of the split costs two thirds of the one above, so
// the top join dominates. 2**1_000_000 (33,448 limbs) converts in 23 ms.
// Converting a limb at a time instead (acc = acc·1e9 + next) is quadratic
// however tight the loop — 70 ms for the same number at two limbs a step — and
// so is peeling bits off the bottom by repeated division, which is how `.msb`
// used to do it: about forty minutes for that number.
// ---------------------------------------------------------------------------
namespace {

#if RAKUPP_HAS_INT128
typedef uint64_t Word;
typedef unsigned __int128 DWord;
#else
typedef uint32_t Word;
typedef uint64_t DWord;
#endif
const int WORD_BITS = 8 * (int)sizeof(Word);
typedef std::vector<Word> Words;

// r[0, n) += a[0, n); returns the carry out
Word addWords(Word* r, const Word* a, std::size_t n) {
    Word c = 0;
    for (std::size_t i = 0; i < n; i++) {
        DWord t = (DWord)r[i] + a[i] + c;
        r[i] = (Word)t;
        c = (Word)(t >> WORD_BITS);
    }
    return c;
}

// r[0, n) -= a[0, n); returns the borrow out
Word subWords(Word* r, const Word* a, std::size_t n) {
    Word b = 0;
    for (std::size_t i = 0; i < n; i++) {
        Word x = r[i], y = a[i];
        r[i] = x - y - b;
        b = (x < y || (x == y && b)) ? 1 : 0;
    }
    return b;
}

// c added at r[0] and carried up through r[0, n); returns what carries out
Word rippleWords(Word* r, std::size_t n, Word c) {
    for (std::size_t i = 0; c && i < n; i++) { r[i] += c; c = r[i] < c ? 1 : 0; }
    return c;
}

// r[0, na + nb) = a·b
void mulSchool(Word* r, const Word* a, std::size_t na, const Word* b, std::size_t nb) {
    std::fill(r, r + na + nb, (Word)0);
    for (std::size_t i = 0; i < na; i++) {
        Word c = 0;
        for (std::size_t j = 0; j < nb; j++) {
            DWord t = (DWord)a[i] * b[j] + r[i + j] + c;
            r[i + j] = (Word)t;
            c = (Word)(t >> WORD_BITS);
        }
        r[i + nb] = c;
    }
}

// d = |x - y| over n words; true when x < y
bool absDiff(Word* d, const Word* x, const Word* y, std::size_t n) {
    std::size_t i = n;
    while (i > 0 && x[i - 1] == y[i - 1]) i--;
    const bool neg = i > 0 && x[i - 1] < y[i - 1];
    if (neg) std::swap(x, y);
    std::copy(x, x + n, d);
    subWords(d, y, n);
    return neg;
}

// Below this many words a schoolbook product beats splitting it. Converting
// 33,448 random limbs, anything from 16 to 28 measured the same (23.5 ms on an
// M1, 64-bit words); 40 was 8% slower and 64 was 38% slower.
const std::size_t KARATSUBA_MIN = 24;

std::size_t karatsubaScratch(std::size_t n) {
    if (n < KARATSUBA_MIN) return 0;
    const std::size_t h = (n + 1) / 2;
    return 4 * h + std::max(2 * h + 1, karatsubaScratch(h));
}

// r[0, 2n) = a·b for two n-word operands, s scratch of karatsubaScratch(n)
// words. With a = a1·W^h + a0 and b likewise, the middle term costs ONE more
// half-size product:
//     a0·b1 + a1·b0 = a0·b0 + a1·b1 - (a0 - a1)(b0 - b1)
// The subtractive form, because its factors stay h words where the additive
// (a0 + a1)(b0 + b1) grows a carry word.
void karatsuba(Word* r, const Word* a, const Word* b, std::size_t n, Word* s) {
    if (n < KARATSUBA_MIN) { mulSchool(r, a, n, b, n); return; }
    const std::size_t h = (n + 1) / 2, l = n - h;   // low halves h words, high l <= h
    Word* da = s;
    Word* db = s + h;
    Word* t = s + 2 * h;       // 2h words
    Word* rest = s + 4 * h;    // the recursion's scratch, then the middle term
    std::copy(a + h, a + n, t);
    if (l < h) t[l] = 0;       // a1, zero-extended to h words
    const bool negA = absDiff(da, a, t, h);
    std::copy(b + h, b + n, t);
    if (l < h) t[l] = 0;
    const bool negB = absDiff(db, b, t, h);
    karatsuba(r, a, b, h, rest);                   // a0·b0 -> r[0, 2h)
    karatsuba(r + 2 * h, a + h, b + h, l, rest);   // a1·b1 -> r[2h, 2n)
    karatsuba(t, da, db, h, rest);                 // |a0 - a1|·|b0 - b1|
    Word* mid = rest;                              // 2h + 1 words
    std::copy(r, r + 2 * h, mid);
    mid[2 * h] = 0;
    rippleWords(mid + 2 * l, 2 * h + 1 - 2 * l, addWords(mid, r + 2 * h, 2 * l));
    if (negA == negB) mid[2 * h] -= subWords(mid, t, 2 * h);
    else mid[2 * h] += addWords(mid, t, 2 * h);
    // the middle term lands at W^h; the product fits 2n words, so whatever
    // of it would reach past them is zero
    const std::size_t len = std::min(2 * h + 1, 2 * n - h);
    rippleWords(r + h + len, 2 * n - h - len, addWords(r + h, mid, len));
}

// r[0, nx + ny) = x·y for nx, ny >= 1: the longer operand in slices the length
// of the shorter, the slice left over at its own length (see mulMag)
void mulMagWords(Word* r, const Word* x, std::size_t nx, const Word* y, std::size_t ny) {
    if (nx < ny) { std::swap(x, y); std::swap(nx, ny); }
    if (ny < KARATSUBA_MIN) { mulSchool(r, x, nx, y, ny); return; }
    std::fill(r, r + nx + ny, (Word)0);
    Words scratch(karatsubaScratch(ny)), prod(2 * ny), slice;
    for (std::size_t at = 0; at < nx; at += ny) {
        const std::size_t k = std::min(ny, nx - at);
        const Word* xs = x + at;
        if (3 * k < 2 * ny) mulMagWords(prod.data(), y, ny, xs, k);
        else {
            if (k < ny) {
                slice.assign(xs, xs + k);
                slice.resize(ny);
                xs = slice.data();
            }
            karatsuba(prod.data(), xs, y, ny, scratch.data());
        }
        const std::size_t len = ny + k;
        rippleWords(r + at + len, nx + ny - at - len, addWords(r + at, prod.data(), len));
    }
}

// a·b at any sizes, with no leading zero words
Words mulWords(const Words& a, const Words& b) {
    if (a.empty() || b.empty()) return Words();
    Words r(a.size() + b.size());
    mulMagWords(r.data(), a.data(), a.size(), b.data(), b.size());
    while (!r.empty() && r.back() == 0) r.pop_back();
    return r;
}

// Base-1e9 limbs to binary: of(at, n) is the sum of L[at + i]·1e9^i for i < n,
// with no leading zero words (empty for zero).
class ToBinary {
public:
    explicit ToBinary(const uint32_t* limbs) : L_(limbs) {}

    Words of(std::size_t at, std::size_t n) {
        if (n <= HORNER_MAX) return horner(at, n);
        unsigned k = 0;
        while (((std::size_t)2 << k) < n) k++;     // 2^k < n <= 2^(k+1)
        const std::size_t h = (std::size_t)1 << k;
        Words lo = of(at, h);
        Words hi = of(at + h, n - h);
        return join(hi, power(k), lo);
    }

    // 1e9^(2^k)
    const Words& power(unsigned k) {
        if (pow_.empty()) pow_.push_back(Words(1, (Word)BigInt::BASE));
        while (pow_.size() <= k) pow_.push_back(mulWords(pow_.back(), pow_.back()));
        return pow_[k];
    }

    // hi·p + lo, for lo < p
    static Words join(const Words& hi, const Words& p, const Words& lo) {
        Words r = mulWords(hi, p);
        if (r.size() < lo.size()) r.resize(lo.size(), 0);
        if (rippleWords(r.data() + lo.size(), r.size() - lo.size(),
                        addWords(r.data(), lo.data(), lo.size())))
            r.push_back(1);
        return r;
    }

private:
    // A few dozen limbs are cheaper one at a time than split (32, 64 and 128
    // measured alike).
    static constexpr std::size_t HORNER_MAX = 64;

    Words horner(std::size_t at, std::size_t n) const {
        Words w;
        for (std::size_t i = n; i-- > 0;) {
            Word c = L_[at + i];
            for (Word& x : w) {
                DWord t = (DWord)x * BigInt::BASE + c;
                x = (Word)t;
                c = (Word)(t >> WORD_BITS);
            }
            if (c) w.push_back(c);
        }
        return w;
    }

    const uint32_t* L_;
    std::vector<Words> pow_;
};

// the index of the lowest set bit of a binary magnitude, -1 for zero
long long lowestBit(const Words& w) {
    for (std::size_t i = 0; i < w.size(); i++)
        if (w[i]) return (long long)i * WORD_BITS + ctzll(w[i]);
    return -1;
}

// ---------------------------------------------------------------------------
// Binary back to base 1e9.
//
// The same split run the other way: convert the low h words and the rest,
// and join them as hi·2^(WORD_BITS·h) + lo. The joins are base-1e9 products,
// the Karatsuba ones operator* makes (mulLimbs). A million bits converts back
// in about 51 ms on an M3 (against 24 ms forward), ten million in 1.9 s.
// ---------------------------------------------------------------------------
// Binary words to base-1e9 limbs: of(at, n) is the sum of W[at + i]·2^(WORD_BITS·i)
// for i < n, with no leading zero limbs (empty for zero).
class FromBinary {
public:
    explicit FromBinary(const Word* words) : W_(words) {}

    Limbs of(std::size_t at, std::size_t n) {
        if (n <= DIVIDE_MAX) return divide(at, n);
        unsigned k = 0;
        while (((std::size_t)2 << k) < n) k++;     // 2^k < n <= 2^(k+1)
        const std::size_t h = (std::size_t)1 << k;
        Limbs lo = of(at, h);
        Limbs hi = of(at + h, n - h);
        return join(hi, power(k), lo);
    }

    // 2^(WORD_BITS·2^k)
    const Limbs& power(unsigned k) {
        if (pow_.empty()) {
            Limbs p(1, 1);
            for (int b = 0; b < WORD_BITS; b += 16) {
                uint64_t c = 0;
                for (uint32_t& x : p) {
                    const uint64_t t = ((uint64_t)x << 16) + c;
                    c = t / LBASE;
                    x = (uint32_t)(t - c * LBASE);
                }
                if (c) p.push_back((uint32_t)c);
            }
            pow_.push_back(p);
        }
        while (pow_.size() <= k) pow_.push_back(mulLimbs(pow_.back(), pow_.back()));
        return pow_[k];
    }

    // hi·p + lo, for lo < p
    static Limbs join(const Limbs& hi, const Limbs& p, const Limbs& lo) {
        Limbs r = mulLimbs(hi, p);
        if (r.size() < lo.size()) r.resize(lo.size(), 0);
        if (rippleLimbs(r.data() + lo.size(), r.size() - lo.size(),
                        addLimbs(r.data(), lo.data(), lo.size())))
            r.push_back(1);
        return r;
    }

private:
    // A few words are cheaper divided down than split (2 to 32 measured alike).
    static constexpr std::size_t DIVIDE_MAX = 16;

    // one limb at a time: divide by 1e9, keep the remainder
    Limbs divide(std::size_t at, std::size_t n) const {
        uint32_t h[2 * DIVIDE_MAX];                  // the words in 32-bit halves
        std::size_t m = 0;
        for (std::size_t i = 0; i < n; i++)
            for (int s = 0; s < WORD_BITS; s += 32) h[m++] = (uint32_t)(W_[at + i] >> s);
        while (m && !h[m - 1]) m--;
        Limbs out;
        while (m) {
            uint64_t rem = 0;
            for (std::size_t i = m; i-- > 0;) {
                const uint64_t cur = rem << 32 | h[i];
                h[i] = (uint32_t)(cur / LBASE);
                rem = cur - (uint64_t)h[i] * LBASE;
            }
            out.push_back((uint32_t)rem);
            while (m && !h[m - 1]) m--;
        }
        return out;
    }

    const Word* W_;
    std::vector<Limbs> pow_;
};

} // namespace

// The 1-based index of the highest set bit of |self|.
//
// The top three limbs T bracket the magnitude: it lies in [T·1e9^j, (T+1)·1e9^j)
// for j the limbs below them, so log2 of it is log2(T) + j·log2(1e9) to within
// log2(1 + 1/T) < 2e-18. The doubles add their own rounding, under 3e-16 of
// the result plus 2e-14, so `slack` below is thirty times what they can cost.
// Unless that window straddles an integer, its floor is the answer — for every
// magnitude but a sliver either side of a power of two (for a million bits,
// the ones within about one part in 10^8).
//
// Those are the ones people ask about, though — 2**N, 2**N - 1, and every
// negative power of two, since `msb` of -2**N measures 2**N - 1 — and no
// number of leading limbs can tell them apart. They convert to binary.
long long BigInt::bitLength() const {
    if (sign == 0) return 0;
    if (fitsU64()) return 64 - clzll(magU64(*this));
    const std::size_t m = mag.size();                // at least three limbs here
    static const double LOG2_1E9 = std::log2(1e9);
    const double top = ((double)mag[m - 1] * 1e9 + mag[m - 2]) * 1e9 + mag[m - 3];
    const double est = std::log2(top) + (double)(m - 3) * LOG2_1E9;
    const double slack = est * 1e-14 + 1e-11;
    const double below = std::floor(est - slack);
    if (below == std::floor(est + slack)) return (long long)below + 1;
    const Words w = ToBinary(mag.data()).of(0, m);
    return (long long)(w.size() - 1) * WORD_BITS + (64 - clzll(w.back()));
}

// The index of the lowest set bit of |self|: its trailing zero bits.
long long BigInt::lowestSetBit() const {
    if (sign == 0) return -1;
    // A zero limb is a factor of 1e9 = 2^9·5^9, nine trailing zero bits that
    // nothing above can disturb.
    std::size_t z = 0;
    while (mag[z] == 0) z++;
    const uint32_t* L = mag.data() + z;
    const std::size_t m = mag.size() - z;
    // The rest, mod 2^64. Limb i is scaled by 1e9^i = 2^9i·5^9i, so from limb
    // 8 on (2^72) nothing reaches the low 64 bits: limbs 0 to 7 decide them.
    uint64_t low = 0;
    for (std::size_t i = std::min<std::size_t>(m, 8); i-- > 0;)
        low = low * 1000000000ull + L[i];
    if (low) return 9 * (long long)z + ctzll(low);
    // Divisible by 2^64 — every power of two from there up is. The low 9t
    // bits are final once t limbs are converted, so convert 16, 32, 64, …
    // until one of them is set, extending the binary by one join each time.
    // That is exactly the divide-and-conquer split, so the worst case, a
    // power of two, costs one conversion in all.
    ToBinary bin(L);
    std::size_t t = 16;
    unsigned k = 4;                                  // 16 = 2^4
    Words lo = bin.of(0, std::min(t, m));
    for (;;) {
        const long long p = lowestBit(lo);
        if (t >= m || (p >= 0 && p < 9 * (long long)t)) return 9 * (long long)z + p;
        const Words hi = bin.of(t, std::min(t, m - t));
        lo = ToBinary::join(hi, bin.power(k), lo);
        t *= 2;
        k++;
    }
}

std::vector<uint64_t> BigInt::toBinary(std::size_t words) const {
    std::vector<uint64_t> out;
    if (sign == 0 || words == 0) return out;
    std::size_t m = mag.size();
    // Limb i is a multiple of 1e9^i, so of 2^9i: from limb ceil(64·words/9)
    // on, none reaches the low `words` words. (words >= m keeps every limb:
    // m limbs are under 30·m bits.)
    if (words < m) m = std::min(m, (64 * words + 8) / 9);
    if (m <= 2) {                                    // under 1e18: one word
        uint64_t v = 0;
        for (std::size_t i = m; i-- > 0;) v = v * BASE + mag[i];
        if (v) out.push_back(v);
        return out;
    }
    const Words w = ToBinary(mag.data()).of(0, m);
#if RAKUPP_HAS_INT128
    out.assign(w.data(), w.data() + std::min(w.size(), words));
#else
    for (std::size_t i = 0; i < w.size() && out.size() < words; i += 2)
        out.push_back(w[i] | (i + 1 < w.size() ? (uint64_t)w[i + 1] << 32 : 0));
#endif
    while (!out.empty() && out.back() == 0) out.pop_back();
    return out;
}

BigInt BigInt::fromBinary(const uint64_t* words, std::size_t n, int sign) {
    while (n > 0 && words[n - 1] == 0) n--;
    if (n == 0) return BigInt();
    const int s = sign < 0 ? -1 : 1;
    if (n == 1) return fromMagU64(words[0], s);
#if RAKUPP_HAS_INT128
    if (n == 2) return fromMagU128((unsigned __int128)words[1] << 64 | words[0], s);
    const Limbs l = FromBinary(words).of(0, n);
#else
    Words halves(2 * n);
    for (std::size_t i = 0; i < n; i++) {
        halves[2 * i] = (Word)words[i];
        halves[2 * i + 1] = (Word)(words[i] >> 32);
    }
    const Limbs l = FromBinary(halves.data()).of(0, 2 * n);
#endif
    BigInt r;
    r.mag.assignFrom(l.data(), l.size());
    r.sign = s;
    return r;
}

// ---------------------------------------------------------------------------
// gcd past 64 bits: Lehmer's algorithm (Knuth 4.5.2, Algorithm L) over the
// binary form.
//
// It was Euclid over divmod, one base-1e9 long division per quotient — and a
// gcd of n-bit numbers takes about 0.58·n of them, each building BigInts limb
// by limb. (3**30_000 + 1) gcd 2**47_500 took 0.91 s against Rakudo's 7 ms,
// and every Rat and FatRat construction reduces by a gcd, so
// FatRat.new(3**300_000 + 1, 2**475_000) ran for minutes.
//
// Lehmer runs Euclid on the top LEHMER_BITS of u and the bits of v at the
// same place, in registers, for as long as the leading bits alone decide each
// quotient, keeping the 2×2 cofactor matrix of the steps it took; then it
// applies the matrix to u and v in one pass over the words. Each pass retires
// about half of LEHMER_BITS, so the whole costs the passes of two words per
// word of the operands, not a division per quotient. A pass whose first
// quotient the leading bits cannot decide (a big one) takes one full
// division instead — Knuth's algorithm D, on the words.
// ---------------------------------------------------------------------------
namespace {

#if RAKUPP_HAS_INT128
typedef __int128 SDWord;
#else
typedef int64_t SDWord;
#endif

// The bits the register loop works on: x̂ < 2^LEHMER_BITS. Its values are
// all remainders and cofactors of Euclid on (x̂ + 1, ŷ) — the quotients agree
// with it, which is what the loop checks — so every one of them, and every
// product it forms, stays within 2^(LEHMER_BITS + 1): inside an int64. The
// cofactors times a word then stay inside an SDWord with room for the carry.
const int LEHMER_BITS = WORD_BITS - 3;

int wordBitLength(Word w) { return 64 - clzll((unsigned long long)w); }

bool lessWords(const Words& a, const Words& b) {
    if (a.size() != b.size()) return a.size() < b.size();
    for (std::size_t i = a.size(); i-- > 0;)
        if (a[i] != b[i]) return a[i] < b[i];
    return false;
}

void trimWords(Words& w) { while (!w.empty() && w.back() == 0) w.pop_back(); }

// (w >> shift) mod 2^64, for a result known to be under 2^LEHMER_BITS
int64_t bitsAt(const Words& w, std::size_t shift) {
    const std::size_t k = shift / WORD_BITS;
    const int b = (int)(shift % WORD_BITS);
    const DWord lo = k < w.size() ? w[k] : 0, hi = k + 1 < w.size() ? w[k + 1] : 0;
    return (int64_t)(uint64_t)((lo >> b) | (b ? hi << (WORD_BITS - b) : 0));
}

// u = u mod v, for v with no leading zero word: Knuth's algorithm D, keeping
// only the remainder.
void modWords(Words& u, const Words& v) {
    const std::size_t n = v.size(), m = u.size();
    if (m < n) return;
    if (n == 1) {
        DWord r = 0;
        for (std::size_t i = m; i-- > 0;) r = ((r << WORD_BITS) | u[i]) % v[0];
        u.assign(r ? 1 : 0, (Word)r);
        return;
    }
    // Shift both so v's top bit is set: that bounds each quotient word's
    // estimate from the top two words to at most two too many.
    const int s = WORD_BITS - wordBitLength(v.back());
    Words vn(n), un(m + 1);
    auto shl = [s](const Word* src, std::size_t len, Word* dst) {
        Word c = 0;
        for (std::size_t i = 0; i < len; i++) {
            dst[i] = s ? (src[i] << s) | c : src[i];
            c = s ? src[i] >> (WORD_BITS - s) : 0;
        }
        return c;
    };
    shl(v.data(), n, vn.data());
    un[m] = shl(u.data(), m, un.data());
    const Word vtop = vn[n - 1], vnext = vn[n - 2];
    for (std::size_t j = m - n + 1; j-- > 0;) {
        const DWord num = (DWord)un[j + n] << WORD_BITS | un[j + n - 1];
        DWord qhat = num / vtop, rhat = num % vtop;
        while ((qhat >> WORD_BITS) != 0 ||
               qhat * vnext > ((rhat << WORD_BITS) | un[j + n - 2])) {
            qhat--;
            rhat += vtop;
            if ((rhat >> WORD_BITS) != 0) break;
        }
        // un[j, j + n] -= qhat·vn
        Word carry = 0, borrow = 0;
        for (std::size_t i = 0; i < n; i++) {
            const DWord p = qhat * vn[i] + carry;
            carry = (Word)(p >> WORD_BITS);
            const Word x = un[i + j], pl = (Word)p, d = x - pl;
            un[i + j] = d - borrow;
            borrow = (x < pl) | (d < borrow);
        }
        const Word x = un[j + n], d = x - carry;
        un[j + n] = d - borrow;
        if ((x < carry) | (d < borrow))              // one too many: add v back
            un[j + n] += addWords(un.data() + j, vn.data(), n);
    }
    u.resize(n);
    for (std::size_t i = 0; i < n; i++)
        u[i] = s ? (un[i] >> s) | (un[i + 1] << (WORD_BITS - s)) : un[i];
    trimWords(u);
}

// gcd of two non-zero binary magnitudes
Words lehmer(Words u, Words v) {
    if (lessWords(u, v)) std::swap(u, v);
    while (!v.empty() && u.size() * WORD_BITS > 64) {
        const std::size_t nu = u.size();
        const std::size_t shift = (nu - 1) * WORD_BITS + wordBitLength(u.back()) - LEHMER_BITS;
        int64_t x = bitsAt(u, shift), y = bitsAt(v, shift);
        int64_t A = 1, B = 0, C = 0, D = 1;
        for (;;) {
            // (x + A)/(y + C) and (x + B)/(y + D) bracket u'/v' for the u', v'
            // the matrix makes; while they agree, that is its quotient
            if (y + C == 0 || y + D == 0) break;
            const int64_t q = (x + A) / (y + C);
            if (q != (x + B) / (y + D)) break;
            int64_t t = A - q * C; A = C; C = t;
            t = B - q * D; B = D; D = t;
            t = x - q * y; x = y; y = t;
        }
        if (B == 0) {                                // not one step: divide
            modWords(u, v);
            std::swap(u, v);
            continue;
        }
        // u, v = A·u + B·v, C·u + D·v: both the true remainders, so both
        // come out non-negative and no longer than u
        v.resize(nu, 0);
        SDWord cu = 0, cv = 0;
        for (std::size_t i = 0; i < nu; i++) {
            const SDWord ui = u[i], vi = v[i];
            cu += (SDWord)A * ui + (SDWord)B * vi;
            cv += (SDWord)C * ui + (SDWord)D * vi;
            u[i] = (Word)cu;
            v[i] = (Word)cv;
            cu >>= WORD_BITS;
            cv >>= WORD_BITS;
        }
        trimWords(u);
        trimWords(v);
    }
    if (v.empty()) return u;
    // both fit 64 bits: finish in registers
    uint64_t x = 0, y = 0;
    for (std::size_t i = u.size(); i-- > 0;) x = (uint64_t)((DWord)x << WORD_BITS | u[i]);
    for (std::size_t i = v.size(); i-- > 0;) y = (uint64_t)((DWord)y << WORD_BITS | v[i]);
    while (y) { const uint64_t t = x % y; x = y; y = t; }
    Words g;
    for (; x; x = (uint64_t)((DWord)x >> WORD_BITS)) g.push_back((Word)x);
    return g;
}

// w shifted right past its trailing zero bits (w non-zero); returns how many
std::size_t stripTwos(Words& w) {
    std::size_t z = 0;
    while (w[z] == 0) z++;
    const int b = ctzll((unsigned long long)w[z]);
    const std::size_t n = w.size() - z;
    for (std::size_t i = 0; i < n; i++)
        w[i] = b ? (w[i + z] >> b) | (i + 1 < n ? w[i + z + 1] << (WORD_BITS - b) : 0) : w[i + z];
    w.resize(n);
    trimWords(w);
    return z * WORD_BITS + b;
}

// w·2^k
Words shiftUp(const Words& w, std::size_t k) {
    const std::size_t z = k / WORD_BITS;
    const int b = (int)(k % WORD_BITS);
    Words r(w.size() + z + 1, 0);
    for (std::size_t i = 0; i < w.size(); i++) {
        r[i + z] |= w[i] << b;
        if (b) r[i + z + 1] = w[i] >> (WORD_BITS - b);
    }
    trimWords(r);
    return r;
}

// gcd of two non-zero binary magnitudes. The factors of two come out first,
// as in a binary gcd: the common ones are the answer's, and the rest are no
// one's. That costs a pass over each operand, and it is what makes a power of
// two times anything small — the denominator of a FatRat built from a binary
// fraction, say — an answer at once instead of a Lehmer run over all of it.
Words gcdWords(Words u, Words v) {
    const std::size_t k = std::min(stripTwos(u), stripTwos(v));
    return shiftUp(lehmer(std::move(u), std::move(v)), k);
}

} // namespace

BigInt BigInt::gcd(BigInt a, BigInt b) {
    a.makeAbs(); b.makeAbs();   // by value already: no reason to copy them again
    // Euclid entirely in registers when both fit — Value::rat() calls this on
    // EVERY Rat it constructs.
    if (a.fitsU64() && b.fitsU64()) {
        unsigned long long x = magU64(a), y = magU64(b);
        while (y) { unsigned long long t = x % y; x = y; y = t; }
        return fromMagU64(x, 1);
    }
    if (a.isZero()) return b;
    if (b.isZero()) return a;
    const Words g = gcdWords(ToBinary(a.mag.data()).of(0, a.mag.size()),
                             ToBinary(b.mag.data()).of(0, b.mag.size()));
    const Limbs l = FromBinary(g.data()).of(0, g.size());
    BigInt r;
    r.mag.assignFrom(l.data(), l.size());
    r.sign = 1;
    return r;
}

bool BigInt::fitsLL() const {
    if (mag.size() > 3) return false;
    static const BigInt maxLL(9223372036854775807ll); // 2^63 - 1
    if (sign >= 0) return cmpMag(*this, maxLL) <= 0;
    // negatives fit down to LLONG_MIN, whose magnitude is 2^63 = maxLL + 1
    static const BigInt minAbs = maxLL + BigInt(1);
    return cmpMag(*this, minAbs) <= 0;
}

long long BigInt::toLL() const {
    // saturate on overflow instead of wrapping (UB) — callers use this for native-int
    // coercion (indexing, chr, ranges); a silent wrap produced garbage indices.
    if (!fitsLL()) return sign < 0 ? INT64_MIN : INT64_MAX;
    unsigned long long r = 0;
    for (int i = (int)mag.size() - 1; i >= 0; i--) r = r * (unsigned long long)BASE + mag[i];
    return sign < 0 ? (long long)(0 - r) : (long long)r; // negate UNSIGNED, then convert: well-defined at LLONG_MIN (the signed negation was UB there)
}

unsigned long long BigInt::toU64Wrap() const {
    unsigned long long r = 0;   // unsigned overflow is defined: this is value mod 2^64
    for (int i = (int)mag.size() - 1; i >= 0; i--) r = r * (unsigned long long)BASE + mag[i];
    return sign < 0 ? (unsigned long long)0 - r : r;
}

double BigInt::toDouble() const {
    // up to two limbs (< 1e18) accumulate exactly in a double; beyond that a
    // per-limb accumulation rounds at every step and lands an ulp off from
    // 1e27 up ((2**200).Num), so let strtod round the decimal string ONCE —
    // toString is the cheap direction in base 1e9
    if (mag.size() <= 2) {
        double r = 0;
        for (int i = (int)mag.size() - 1; i >= 0; i--) r = r * (double)BASE + mag[i];
        return sign < 0 ? -r : r;
    }
    // 36 limbs is at least 1e315, past the largest double: ±Inf without the
    // string, which cost a Fibonacci sequence 15 µs a term (rakudo#2844)
    if (mag.size() >= 36) return sign < 0 ? -HUGE_VAL : HUGE_VAL;
    return cnum::strtod(toString().c_str(), nullptr);
}

// The exact conversion: q = floor(num·2^s / den) with 55 or 56 bits (fewer only
// in the subnormal range, where the grid is 2^-1074 and s stops at 1076), then
// round q to the grid ourselves — half to even, the division's remainder as the
// sticky bit — and scale. At least two bits are always dropped, so the guard and
// the sticky decide every tie, and the one rounding is the only one.
static double ratioToDoubleExact(const BigInt& num, const BigInt& den) {
    if (num.isZero()) return 0.0;
    const long long k = num.bitLength() - den.bitLength();   // num/den in [2^(k-1), 2^(k+1))
    if (k > 1026) return HUGE_VAL;
    if (k < -1076) return 0.0;
    long long s = 55 - k;
    if (s > 1076) s = 1076;
    BigInt n2 = num.abs(), d2 = den.abs(), q, r;
    if (s > 0) n2 = n2 * BigInt(2).pow(s);
    else if (s < 0) d2 = d2 * BigInt(2).pow(-s);
    BigInt::divmod(n2, d2, q, r);
    const unsigned long long qq = q.toU64Wrap();               // < 2^56
    const int bits = qq ? 64 - clzll(qq) : 0;
    const long long drop = std::max<long long>(bits - 53, s - 1074);   // 2 or 3
    const unsigned long long half = 1ULL << (drop - 1);
    const unsigned long long low = qq & ((half << 1) - 1);
    unsigned long long mant = qq >> drop;
    if (low > half || (low == half && (!r.isZero() || (mant & 1)))) mant++;
    return std::ldexp((double)mant, (int)(drop - s));
}

double BigInt::ratioToDouble(const BigInt& num, const BigInt& den) {
    // Parts of up to twelve limbs (108 digits) go straight to the exact
    // conversion. Past that its long division is quadratic in the length — a
    // Rat power's million-digit parts would spend seconds — so first bound the
    // value by the leading twelve limbs of each part, rounded down and up: when
    // both bounds give the same double, every value between them does too. Only
    // a value within ~2^-340 of a rounding boundary misses and pays for the
    // exact path.
    const size_t K = 12;
    if (num.mag.size() <= K && den.mag.size() <= K) return ratioToDoubleExact(num, den);
    auto top = [&](const BigInt& b, BigInt& lo, BigInt& hi) -> long long {
        lo = b.abs();
        const size_t n = lo.mag.size();
        if (n <= K) { hi = lo; return 0; }
        bool exact = true;
        for (size_t i = 0; i < n - K; i++) if (lo.mag[i]) { exact = false; break; }
        lo.mag.erase(lo.mag.begin(), lo.mag.begin() + (long)(n - K));
        hi = exact ? lo : lo + BigInt(1);
        return (long long)(n - K);                   // limbs dropped: a factor of 1e9 each
    };
    BigInt nlo, nhi, dlo, dhi;
    const long long dropped = top(num, nlo, nhi) - top(den, dlo, dhi);
    // Twelve limbs are under 1e108, so a value whose dropped limbs put it past
    // 1e(108+309) or under 1e-(108+324) is out of a double's range outright.
    if (dropped * 9 > 108 + 309 + 9) return HUGE_VAL;
    if (dropped * 9 < -(108 + 324 + 9)) return 0.0;
    if (dropped > 0) { BigInt f = BigInt(10).pow(9 * dropped); nlo = nlo * f; nhi = nhi * f; }
    else if (dropped < 0) { BigInt f = BigInt(10).pow(-9 * dropped); dlo = dlo * f; dhi = dhi * f; }
    const double lo = ratioToDoubleExact(nlo, dhi), hi = ratioToDoubleExact(nhi, dlo);
    if (lo == hi) return lo;
    return ratioToDoubleExact(num, den);
}

std::string BigInt::toString() const {
    if (sign == 0) return "0";
    std::string s = sign < 0 ? "-" : "";
    s += std::to_string(mag.back());
    char buf[16];
    for (int i = (int)mag.size() - 2; i >= 0; i--) { snprintf(buf, sizeof(buf), "%09u", mag[i]); s += buf; }
    return s;
}

} // namespace rakupp
