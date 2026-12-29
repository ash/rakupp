#pragma once
// Number theory on binary words: modular powers, primality, and an integer's
// digits in a base. BigInt keeps its magnitude in base 1e9, which is right for
// printing and wrong for all three, so these convert once (BigInt::toBinary),
// work on machine words, and convert the answer back.
#include "BigInt.h"
#include <cstdint>
#include <string>

namespace rakupp {

// a**e mod m, m > 0. With e == 0 the answer is 1 whatever m is, 1 included.
uint64_t powModU64(uint64_t a, uint64_t e, uint64_t m);
// base**e mod m for e >= 0 and m > 0: a residue in 0 .. m-1, a negative base's
// too. With e == 0 it is 1 whatever m is.
BigInt powMod(const BigInt& base, const BigInt& e, const BigInt& m);

// Proven for every n below 3.3e24 (all of 64 bits included). Above that it is
// the Baillie-PSW test, which has no known counterexample.
bool isPrimeU64(uint64_t n);
bool isPrime(const BigInt& n);   // false for a negative

bool isSquare(const BigInt& n);

// |n| in base 2..36, no sign, "0" for zero
std::string magnitudeDigits(const BigInt& n, unsigned base, bool upper = true);
std::string magnitudeDigits(uint64_t n, unsigned base, bool upper = true);
// The inverse: the number whose digits these are, most significant first. Each
// char is a digit's VALUE, 0 to base - 1, not its letter. 0 for none.
BigInt fromDigits(const std::string& values, unsigned base);
// The digits after the point of rem/den, for 0 <= rem < den: `most` of them, or
// fewer when they end sooner and `pad` is false. rem becomes what they leave
// over, times base**(how many there are).
std::string fractionDigits(BigInt& rem, const BigInt& den, unsigned base, long long most, bool pad);

} // namespace rakupp
