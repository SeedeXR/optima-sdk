// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/fpmath.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

namespace optima::fp {

// Nothing in this file may be contracted into a fused multiply-add: one rounding instead of two
// changes the result, and which pairs a compiler fuses is its own decision (CMake enforces this
// through OPTIMA_FP_CONTRACT=OFF). Every constant below is the correctly rounded double.

namespace {

constexpr double kPi      = 3.141592653589793;
constexpr double kPi2     = 1.5707963267948966;
constexpr double kPi4     = 0.7853981633974483;
constexpr double kTanPi8  = 0.41421356237309503;  // tan(pi/8) = sqrt(2) - 1
constexpr double k2OverPi = 0.6366197723675814;
constexpr double kSqrt2   = 1.4142135623730951;

// Split constants for exact products. The high part keeps 33 significant bits, so k * high is
// exact whenever |k| < 2^20, and high + low represents the constant to about 2^-85.
constexpr double kPi2Hi = 1.5707963267341256, kPi2Lo = 6.077100506506192e-11;  // pi/2
constexpr double kLn2   = 0.6931471805599453;
constexpr double kLn2Hi = 0.6931471804855391, kLn2Lo = 7.440617110012397e-11;  // ln 2

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

/// Nearest integer, halves away from zero. Exact while |x| < 2^52; larger inputs already are
/// integers and are returned unchanged.
inline double nearestInt(double x) {
    if (x >= 9007199254740992.0 || x <= -9007199254740992.0) return x;
    return x >= 0 ? double(int64_t(x + 0.5)) : double(int64_t(x - 0.5));
}

/// 1/n! for n <= 18: n! is exactly representable up to 18!, so this is the correctly rounded
/// value of the exact rational coefficient.
constexpr double invFactorial(int n) {
    double f = 1.0;
    for (int i = 2; i <= n; ++i) f *= double(i);
    return 1.0 / f;
}

// -------------------------------------------------------------------- atan, acos

/// atan(z) for |z| <= tan(pi/8): the alternating Taylor series through z^41, terms
/// (-1)^k z^(2k+1) / (2k+1). The first omitted term is below tan(pi/8)^43 / 43 < 2e-18.
inline double atanSeries(double z) {
    const double z2 = z * z;
    double p = 1.0 / 41.0;  // k = 20
    for (int k = 19; k >= 0; --k) p = z2 * p + (k % 2 == 1 ? -1.0 : 1.0) / double(2 * k + 1);
    return z * p;
}

/// atan(z) = sign * atanSeries(a) + offset after reducing a into [-tan(pi/8), tan(pi/8)].
inline double atan(double z) {
    if (z == 0.0 || std::isnan(z)) return z;
    const bool neg = z < 0.0;
    double a = neg ? -z : z;
    double sign = 1.0;
    double offset = 0.0;
    if (a > 1.0) {  // atan(z) = pi/2 - atan(1/z)
        a = 1.0 / a;
        sign = -1.0;
        offset = kPi2;
    }
    if (a > kTanPi8) {  // atan(a) = pi/4 + atan((a - 1) / (a + 1)); the new a lies in [-tan(pi/8), 0]
        a = (a - 1.0) / (a + 1.0);
        offset += sign * kPi4;
    }
    const double r = sign * atanSeries(a) + offset;
    return neg ? -r : r;
}

// -------------------------------------------------------------------- sin, cos

struct Reduced {
    double r;
    int quadrant;  // k mod 4 for x = k * pi/2 + r
};

/// x = k * pi/2 + r with |r| <= pi/4 + 2^-52. The product k * kPi2Hi and the first subtraction are
/// exact while |k| < 2^20, which covers every float argument below 1e6, so the reduced argument is
/// exact to one rounding.
inline Reduced reduceHalfPi(double x) {
    const double k = nearestInt(x * k2OverPi);
    const double r = (x - k * kPi2Hi) - k * kPi2Lo;
    return {r, int(int64_t(k) & 3)};
}

/// sin(r) for |r| <= pi/4: the Taylor series through r^17; the first omitted term is below 8e-20.
inline double sinSeries(double r) {
    const double z = r * r;
    double p = invFactorial(17);  // k = 8
    for (int k = 7; k >= 1; --k) p = z * p + (k % 2 == 1 ? -invFactorial(2 * k + 1) : invFactorial(2 * k + 1));
    return r * (z * p + 1.0);
}

/// cos(r) for |r| <= pi/4: the Taylor series through r^16; the first omitted term is below 3e-18.
inline double cosSeries(double r) {
    const double z = r * r;
    double p = invFactorial(16);  // k = 8
    for (int k = 7; k >= 1; --k) p = z * p + (k % 2 == 1 ? -invFactorial(2 * k) : invFactorial(2 * k));
    return z * p + 1.0;
}

// -------------------------------------------------------------------- exp, log

/// exp(r) for |r| <= ln(2)/2: the Taylor series through r^17; the first omitted term is below
/// 8e-25.
inline double expSeries(double r) {
    double p = invFactorial(17);
    for (int n = 16; n >= 1; --n) p = r * p + invFactorial(n);
    return r * p + 1.0;
}

/// 2^k for -1022 <= k <= 1023, exact.
inline double powerOfTwo(int k) {
    const uint64_t bits = uint64_t(int64_t(k) + 1023) << 52;
    double r;
    std::memcpy(&r, &bits, sizeof(r));
    return r;
}

double expD(double x) {
    if (std::isnan(x)) return x;
    if (x > 710.0) return kInf;
    if (x < -746.0) return 0.0;
    // x = k * ln2 + r with |r| <= ln(2)/2; the first subtraction is exact by Sterbenz' lemma.
    const double k = nearestInt(x / kLn2);
    const double r = (x - k * kLn2Hi) - k * kLn2Lo;
    const double p = expSeries(r);
    const int ki = int(k);
    if (ki >= -1022 && ki <= 1023) return p * powerOfTwo(ki);
    if (ki < 0) {  // subnormal range: scale in two exact steps
        return ki < -1075 ? 0.0 : (p * powerOfTwo(ki + 1000)) * powerOfTwo(-1000);
    }
    return (p * powerOfTwo(ki - 1000)) * powerOfTwo(1000);  // overflows to inf
}

/// ln(x) for every finite positive double.
double logD(double x) {
    uint64_t bits;
    std::memcpy(&bits, &x, sizeof(bits));
    int e = int((bits >> 52) & 0x7FF) - 1023;
    double m = x;
    if (e == -1023) {  // subnormal: scale by the exact power 2^54, then read the exponent again
        m = x * 18014398509481984.0;
        std::memcpy(&bits, &m, sizeof(bits));
        e = int((bits >> 52) & 0x7FF) - 1023 - 54;
    }
    bits &= ~(uint64_t(0x7FF) << 52);
    bits |= uint64_t(1023) << 52;
    std::memcpy(&m, &bits, sizeof(m));  // x = m * 2^e with m in [1, 2)
    if (m > kSqrt2) {
        m *= 0.5;
        ++e;  // m in (1/sqrt(2), sqrt(2)]
    }
    // ln(m) = 2 atanh(z), z = (m - 1) / (m + 1), |z| <= 0.172: the series through z^21 omits
    // less than 1.2e-19.
    const double z = (m - 1.0) / (m + 1.0);
    const double z2 = z * z;
    double p = 1.0 / 21.0;  // k = 10
    for (int k = 9; k >= 0; --k) p = z2 * p + 1.0 / double(2 * k + 1);
    const double lnM = 2.0 * z * p;
    return e * kLn2 + lnM;
}

}  // namespace

// -------------------------------------------------------------------- public API

Real acos(Real x) {
    if (std::isnan(x)) return x;
    if (x >= Real(1)) return x == Real(1) ? Real(0) : Real(kNaN);
    if (x <= Real(-1)) return x == Real(-1) ? Real(kPi) : Real(kNaN);
    // acos(x) = 2 atan(sqrt((1 - x) / (1 + x))): both factors are positive and their quotient is
    // computed from exactly rounded values, so there is no cancellation anywhere in [-1, 1].
    const double d = double(x);
    return Real(2.0 * atan(std::sqrt((1.0 - d) / (1.0 + d))));
}

Real sin(Real x) {
    if (std::isnan(x)) return x;
    if (!(std::fabs(x) < 1000000.0f)) return std::sin(x);  // inf, or beyond the exact reduction
    const Reduced red = reduceHalfPi(x);
    switch (red.quadrant) {
        case 0: return Real(sinSeries(red.r));
        case 1: return Real(cosSeries(red.r));
        case 2: return Real(-sinSeries(red.r));
        default: return Real(-cosSeries(red.r));
    }
}

Real cos(Real x) {
    if (std::isnan(x)) return x;
    if (!(std::fabs(x) < 1000000.0f)) return std::cos(x);
    const Reduced red = reduceHalfPi(x);
    switch (red.quadrant) {
        case 0: return Real(cosSeries(red.r));
        case 1: return Real(-sinSeries(red.r));
        case 2: return Real(-cosSeries(red.r));
        default: return Real(sinSeries(red.r));
    }
}

Real exp(Real x) {
    return Real(expD(x));
}

Real log(Real x) {
    if (std::isnan(x)) return x;
    if (x < Real(0)) return Real(kNaN);
    if (x == Real(0)) return Real(-kInf);
    if (std::isinf(x)) return Real(kInf);
    return Real(logD(x));
}

Real pow(Real x, Real y) {
    if (y == Real(0)) return Real(1);
    if (x == Real(1)) return Real(1);
    if (std::isnan(y)) return y;
    if (std::isnan(x)) return x;
    const bool oddY = std::fmod(std::fabs(y), Real(2)) == Real(1);  // y is an odd integer
    if (x == Real(0)) {
        // 0^y is 0 for y > 0 and +inf for y < 0; a negative base with odd integral y negates.
        const bool negative = std::signbit(x) && oddY;
        if (y > Real(0)) return negative ? Real(-0.0) : Real(0);
        return negative ? Real(-kInf) : Real(kInf);
    }
    if (x < Real(0)) {
        if (double(y) != nearestInt(double(y))) return Real(kNaN);
        const Real magnitude = pow(-x, y);
        return oddY ? -magnitude : magnitude;
    }
    if (std::isinf(x)) return y > Real(0) ? Real(kInf) : Real(0);
    return Real(expD(double(y) * logD(double(x))));
}

double cbrt(double x) {
    if (x == 0.0 || std::isnan(x) || std::isinf(x)) return x;
    const double r = expD(logD(std::fabs(x)) * (1.0 / 3.0));
    return x < 0.0 ? -r : r;
}

}  // namespace optima::fp
