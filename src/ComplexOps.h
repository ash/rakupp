// Complex arithmetic, one definition for every tier: the general path
// (applyArith), the lane in front of it, the methods and the loop kernels.
// The formulas are Rakudo's (src/core.c/Complex.rakumod): the product, the
// quotient and the modulus as a textbook writes them, with no special case for
// an infinity and no scaling against overflow, which is where std::complex
// answers something else. An integer power is multiplied out, so
// `(1+2i) ** 2` is exactly -3+4i.
#pragma once
#include <cmath>

namespace rakupp {

struct Value;

struct Cx { double re, im; };

// Each operation rounds on its own (GCC is told so in CMakeLists.txt)
#if defined(__clang__)
#define RAKUPP_CX_ROUNDS _Pragma("clang fp contract(off)")
#else
#define RAKUPP_CX_ROUNDS
#endif

inline Cx cxAdd(Cx a, Cx b) { return {a.re + b.re, a.im + b.im}; }
inline Cx cxSub(Cx a, Cx b) { return {a.re - b.re, a.im - b.im}; }
inline Cx cxMul(Cx a, Cx b) { RAKUPP_CX_ROUNDS return {a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re}; }
inline Cx cxDiv(Cx a, Cx b) {
    RAKUPP_CX_ROUNDS
    const double d = b.re * b.re + b.im * b.im;
    return {(a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d};
}
// A Real operand leaves the other side's imaginary part alone, so a signed
// zero there survives. (A quotient by a Real divides both parts by it; a zero
// divisor is the caller's to refuse. A Real over a Complex is cxDiv.)
inline Cx cxAddR(Cx a, double b) { return {a.re + b, a.im}; }
inline Cx cxSubR(Cx a, double b) { return {a.re - b, a.im}; }
inline Cx cxRSub(double a, Cx b) { return {a - b.re, -b.im}; }
inline Cx cxMulR(Cx a, double b) { return {a.re * b, a.im * b}; }
inline Cx cxDivR(Cx a, double b) { return {a.re / b, a.im / b}; }
inline double cxAbs(Cx a) { RAKUPP_CX_ROUNDS return std::sqrt(a.re * a.re + a.im * a.im); }
// (`-0i` keeps its real part 0, as Rakudo's prefix leaves it)
inline Cx cxNeg(Cx a) { return {a.re != 0.0 ? -a.re : 0.0, -a.im}; }

// e ** (i * x), scaled. (sin and cos side by side become one sincos call, whose
// last digit is not always theirs: ComplexOps.cpp keeps the two apart)
Cx cxUnpolar(double mag, double x);
Cx cxExp(Cx a);
Cx cxLog(Cx a);
Cx cxSqrt(Cx a);
Cx cxPow(Cx a, Cx b);
Cx cxPowR(Cx a, double b);     // …a Real power, multiplied out when it is whole
Cx cxRPow(double a, Cx b);
// the methods of one argument by name: sin … acotanh, exp, sqrt, cis; false for another
bool cxFunc(const char* name, Cx a, Cx& out);
// …and the plain ones of them, with `log`, as a function to call; null for another
Cx (*cxFuncOf(const char* name))(Cx);

// `+ - * /` of two plain operands, at least one of them a Complex, the other an
// Int, a Num or a Rat; false for any other pair, and for a zero Real divisor
bool complexLane(char op, const Value& l, const Value& r, Value& out);

}  // namespace rakupp
