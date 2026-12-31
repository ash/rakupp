// The Complex functions, as Rakudo's src/core.c/Complex.rakumod defines them
// (ComplexOps.h says why its formulas and not std::complex's), and the lane
// that answers `+ - * /` without the walk through applyArith's general path.
#include "ComplexOps.h"
#include "Value.h"
#include <cstring>

namespace rakupp {

namespace {
constexpr double kPi = 3.14159265358979323846;
const Cx kI{0.0, 1.0};
// `(z)i`: the postfix, not a product by i
inline Cx timesI(Cx z) { return {-z.im, z.re}; }
}

namespace {
#if defined(_MSC_VER) && !defined(__clang__)
#define RAKUPP_CX_APART __declspec(noinline)
#else
#define RAKUPP_CX_APART __attribute__((noinline))
#endif
RAKUPP_CX_APART double sinOf(double x) { return std::sin(x); }
RAKUPP_CX_APART double cosOf(double x) { return std::cos(x); }
}

Cx cxUnpolar(double mag, double x) {
    const double c = cosOf(x);
    return {mag * c, mag * sinOf(x)};
}
Cx cxExp(Cx a) { return cxUnpolar(std::exp(a.re), a.im); }
Cx cxLog(Cx a) { return {std::log(cxAbs(a)), std::atan2(a.im, a.re)}; }
// from the modulus, not std::sqrt(std::complex), whose real part is a ULP off:
// (-3+4i).sqrt came out as 1.0000000000000002+2i
Cx cxSqrt(Cx a) {
    const double m = cxAbs(a);
    const double re = std::sqrt((m + a.re) / 2.0), im = std::sqrt((m - a.re) / 2.0);
    return {re, a.im < 0 ? -im : im};
}
Cx cxPow(Cx a, Cx b) {
    if (a.re == 0.0 && a.im == 0.0) return {b.re == 0.0 && b.im == 0.0 ? 1.0 : 0.0, 0.0};
    return cxExp(cxMul(b, cxLog(a)));
}
Cx cxRPow(double a, Cx b) {
    if (a == 0.0) return {b.re == 0.0 && b.im == 0.0 ? 1.0 : 0.0, 0.0};
    return cxExp(cxMulR(b, a < 0 ? std::nan("") : std::log(a)));
}
Cx cxPowR(Cx a, double b) {
    const double nan = std::nan("");
    if (std::isnan(a.re) || std::isnan(a.im) || std::isnan(b)) return {nan, nan};
    if (std::isinf(b)) {
        const double m = cxAbs(a);
        return (b > 0 ? m < 1.0 : m > 1.0) ? Cx{0.0, 0.0} : Cx{nan, nan};
    }
    if (b != std::trunc(b)) return cxExp(cxMulR(cxLog(a), b));
    Cx r{1.0, 0.0};
    if (b == 0.0) return r;
    if ((a.re == 1.0 && a.im == 0.0) || b == 1.0) return a;
    Cx t = a;
    for (double u = std::fabs(b); u > 0; u = std::floor(u / 2), t = cxMul(t, t))
        if (std::fmod(u, 2.0) == 1.0) r = cxMul(r, t);
    return b < 0 ? cxDiv({1.0, 0.0}, r) : r;
}

namespace {
Cx cxSin(Cx a) { return {sinOf(a.re) * std::cosh(a.im), cosOf(a.re) * std::sinh(a.im)}; }
Cx cxCos(Cx a) { return {cosOf(a.re) * std::cosh(a.im), -(sinOf(a.re) * std::sinh(a.im))}; }
Cx cxTan(Cx a) { return cxDiv(cxSin(a), cxCos(a)); }
Cx cxAsin(Cx a) { return cxMul({0.0, -1.0}, cxLog(cxAdd(timesI(a), cxSqrt(cxRSub(1.0, cxMul(a, a)))))); }
Cx cxAcos(Cx a) { return cxRSub(kPi / 2.0, cxAsin(a)); }
Cx cxAtan(Cx a) { return cxDivR(timesI(cxSub(cxLog(cxRSub(1.0, timesI(a))), cxLog(cxAddR(timesI(a), 1.0)))), 2.0); }
Cx cxSinh(Cx a) { return cxNeg(timesI(cxSin(cxMul(kI, a)))); }
Cx cxCosh(Cx a) { return cxCos(cxMul(kI, a)); }
Cx cxTanh(Cx a) { return cxNeg(timesI(cxTan(cxMul(kI, a)))); }
Cx cxAsinh(Cx a) { return cxLog(cxAdd(a, cxSqrt(cxAddR(cxMul(a, a), 1.0)))); }
Cx cxAcosh(Cx a) { return cxLog(cxAdd(a, cxSqrt(cxSubR(cxMul(a, a), 1.0)))); }
Cx cxAtanh(Cx a) { return cxDivR(cxLog(cxDiv(cxAddR(a, 1.0), cxRSub(1.0, a))), 2.0); }
Cx cxCis(Cx a) { return cxAdd(cxCos(a), cxMul(cxSin(a), kI)); }
Cx cxInv(Cx a) { return cxDiv({1.0, 0.0}, a); }

struct Fn { const char* name; Cx (*fn)(Cx); bool ofInverse; bool inverted; };
// (`ofInverse`: the function of 1/z; `inverted`: 1 over the function)
const Fn kFns[] = {
    {"exp", cxExp, false, false}, {"sqrt", cxSqrt, false, false}, {"cis", cxCis, false, false},
    {"sin", cxSin, false, false}, {"cos", cxCos, false, false}, {"tan", cxTan, false, false},
    {"asin", cxAsin, false, false}, {"acos", cxAcos, false, false}, {"atan", cxAtan, false, false},
    {"sinh", cxSinh, false, false}, {"cosh", cxCosh, false, false}, {"tanh", cxTanh, false, false},
    {"asinh", cxAsinh, false, false}, {"acosh", cxAcosh, false, false}, {"atanh", cxAtanh, false, false},
    {"sec", cxCos, false, true}, {"cosec", cxSin, false, true}, {"csc", cxSin, false, true},
    {"sech", cxCosh, false, true}, {"cosech", cxSinh, false, true}, {"csch", cxSinh, false, true},
    {"cotanh", cxTanh, false, true}, {"coth", cxTanh, false, true},
    {"asec", cxAcos, true, false}, {"acosec", cxAsin, true, false}, {"acsc", cxAsin, true, false},
    {"acotan", cxAtan, true, false}, {"acot", cxAtan, true, false}, {"asech", cxAcosh, true, false},
    {"acosech", cxAsinh, true, false}, {"acsch", cxAsinh, true, false},
    {"acotanh", cxAtanh, true, false}, {"acoth", cxAtanh, true, false}};
}

bool cxFunc(const char* name, Cx a, Cx& out) {
    if (!std::strcmp(name, "cotan") || !std::strcmp(name, "cot")) { out = cxDiv(cxCos(a), cxSin(a)); return true; }
    for (const Fn& f : kFns)
        if (!std::strcmp(name, f.name)) {
            out = f.fn(f.ofInverse ? cxInv(a) : a);
            if (f.inverted) out = cxInv(out);
            return true;
        }
    return false;
}

Cx (*cxFuncOf(const char* name))(Cx) {
    if (!std::strcmp(name, "log")) return cxLog;
    for (const Fn& f : kFns)
        if (!f.ofInverse && !f.inverted && !std::strcmp(name, f.name)) return f.fn;
    return nullptr;
}

bool complexLane(char op, const Value& l, const Value& r, Value& out) {
    // a Real beside the Complex, as the double it is read as
    auto real = [](const Value& v, double& d) {
        if (v.t == VT::Num) { d = v.n; return true; }
        if (v.t == VT::Int && !v.big()) { d = (double)v.i; return true; }
        if (v.t == VT::Rat && v.ratD() && !v.ratD()->isZero()) { d = v.toNum(); return true; }
        return false;
    };
    if (!l.hashKind.empty() || !r.hashKind.empty()) return false;   // (an allomorph, an Instant)
    Cx z;
    double d;
    if (l.t == VT::Complex && r.t == VT::Complex) {
        const Cx a{l.n, l.im()}, b{r.n, r.im()};
        switch (op) {
            case '+': z = cxAdd(a, b); break;
            case '-': z = cxSub(a, b); break;
            case '*': z = cxMul(a, b); break;
            case '/': z = cxDiv(a, b); break;
            default: return false;
        }
    }
    else if (l.t == VT::Complex) {
        if (!real(r, d)) return false;
        const Cx a{l.n, l.im()};
        switch (op) {
            case '+': z = cxAddR(a, d); break;
            case '-': z = cxSubR(a, d); break;
            case '*': z = cxMulR(a, d); break;
            case '/': if (d == 0.0) return false; z = cxDivR(a, d); break;
            default: return false;
        }
    }
    else {
        if (r.t != VT::Complex || !real(l, d)) return false;
        const Cx b{r.n, r.im()};
        switch (op) {
            case '+': z = cxAddR(b, d); break;
            case '-': z = cxRSub(d, b); break;
            case '*': z = cxMulR(b, d); break;
            case '/': z = cxDiv({d, 0.0}, b); break;
            default: return false;
        }
    }
    out = Value::complex(z.re, z.im);
    return true;
}

}  // namespace rakupp
