#include "NumSort.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace rakupp {
namespace {

struct Keyed { uint64_t key; uint32_t at; };

constexpr uint64_t kSign = uint64_t(1) << 63;

// The bits of a Num as an integer that orders as the Num does: a negative one's
// are all flipped (its magnitude counts down), a positive one's get the sign bit.
inline uint64_t numKey(double d) {
    if (d == 0.0) d = 0.0;   // (-0e0 is 0e0)
    uint64_t u;
    std::memcpy(&u, &d, sizeof u);
    return u & kSign ? ~u : u | kSign;
}
inline uint64_t intKey(long long i) { return (uint64_t)i ^ kSign; }

// A pass for each 11 bits of the keys, the lowest first, each keeping the order
// of the one before: the counts of all six are taken in one walk, and a digit
// every key shares needs no pass.
constexpr int kBits = 11, kPasses = 6;
constexpr size_t kBuckets = size_t(1) << kBits;

void radixSort(std::vector<Keyed>& a) {
    std::vector<std::array<uint32_t, kBuckets>> count(kPasses);
    for (auto& c : count) c.fill(0);
    for (const Keyed& k : a)
        for (int p = 0; p < kPasses; p++) count[(size_t)p][(k.key >> (p * kBits)) & (kBuckets - 1)]++;
    std::vector<Keyed> b(a.size());
    for (int p = 0; p < kPasses; p++) {
        auto& c = count[(size_t)p];
        const int shift = p * kBits;
        if (c[(a[0].key >> shift) & (kBuckets - 1)] == a.size()) continue;
        uint32_t sum = 0;
        for (uint32_t& n : c) { const uint32_t was = n; n = sum; sum += was; }
        for (const Keyed& k : a) b[c[(k.key >> shift) & (kBuckets - 1)]++] = k;
        a.swap(b);
    }
}

} // namespace

bool sortByNumber(const ValueList& xs, std::vector<size_t>& order, bool desc, bool nanLast) {
    const size_t n = xs.size();
    if (n > 0xFFFFFFFFull) return false;
    bool ints = false, nums = false;
    for (const Value& v : xs) {
        if (v.t == VT::Num) {
            if (!v.hashKind.empty() || v.isAllomorph() || (!nanLast && std::isnan(v.n))) return false;
            nums = true;
        }
        else if ((v.t == VT::Int && !v.big() && !v.isAllomorph()) || v.t == VT::Bool) ints = true;
        else return false;
    }
    std::vector<Keyed> keys(n);
    constexpr long long kExact = 1LL << 53;   // every Int up to here is a Num
    bool sorted = true;
    for (size_t i = 0; i < n; i++) {
        const Value& v = xs[i];
        uint64_t k;
        if (v.t == VT::Num) k = std::isnan(v.n) ? ~uint64_t(0) : numKey(v.n);
        else {
            const long long x = v.t == VT::Bool ? (v.b ? 1 : 0) : v.i;
            if (nums && ints && (v.t == VT::Bool || x > kExact || x < -kExact)) return false;
            k = nums ? numKey((double)x) : intKey(x);
        }
        if (desc) k = ~k;
        keys[i] = {k, (uint32_t)i};
        sorted = sorted && (!i || keys[i - 1].key <= k);
    }
    if (!sorted) {
        // (below this many, taking the counts costs more than comparing)
        if (n < 1500)
            std::sort(keys.begin(), keys.end(), [](const Keyed& a, const Keyed& b) { return a.key != b.key ? a.key < b.key : a.at < b.at; });
        else radixSort(keys);
    }
    for (size_t i = 0; i < n; i++) order[i] = keys[i].at;
    return true;
}

} // namespace rakupp
