// optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <limits>

#include "optima/optima.h"
#include "test_util.h"

using namespace optima;
using namespace optima::test;

namespace {

float floatFromBits(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

uint32_t bitsOfFloat(float f) {
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    return bits;
}

/// FNV-1a over the result bit patterns: any change to an operation, its order or its rounding
/// anywhere on a platform changes these.
struct Hash {
    uint64_t h = 1469598103934665603ULL;
    void feed(float v) {
        const uint32_t bits = bitsOfFloat(v);
        for (int i = 0; i < 4; ++i) {
            h ^= (bits >> (8 * i)) & 0xFFu;
            h *= 1099511628211ULL;
        }
    }
};

// Every 4099th float bit pattern, 2^20 samples: positive, negative, subnormal, large and small
// magnitudes alike.
constexpr uint32_t kSweepCount = 1u << 20;
float sweepValue(uint32_t i) { return floatFromBits(i * 4099u + 7u); }

constexpr float kPiF = 3.14159274f;  // float(pi)

/// Allowed difference between a float result and a double reference: half a float ulp at most (the
/// final rounding; exactly 2^-24 relative at the bottom of a binade) plus a 2^-42 relative error
/// for the evaluation itself.
double floatTolerance(double reference) {
    return std::fabs(reference) * (std::ldexp(1.0, -24) + std::ldexp(1.0, -42)) + 1e-30;
}

}  // namespace

OPTIMA_TEST(fpmath, acos_matches_the_c_library_and_is_monotonic) {
    CHECK_EQ(bitsOfFloat(fp::acos(Real(1))), bitsOfFloat(Real(0)));
    CHECK_EQ(fp::acos(Real(-1)), kPiF);
    CHECK_EQ(fp::acos(Real(0)), 1.57079637f);
    CHECK(std::signbit(fp::acos(Real(-0.0))) == false);
    CHECK(std::isnan(fp::acos(std::numeric_limits<Real>::quiet_NaN())));
    CHECK(std::isnan(fp::acos(Real(1.0000001))));
    CHECK(std::isnan(fp::acos(Real(-1.0000001))));

    // All results lie in [0, pi], never increase with x, and stay within half a float ulp of the C
    // library's double-precision acos.
    float previous = kPiF;
    for (uint32_t i = 0; i <= (1u << 21); ++i) {
        const float x = float(double(i) / double(1u << 21)) * 2.0f - 1.0f;
        const float mine = fp::acos(x);
        CHECK(mine >= Real(0) && mine <= kPiF);
        CHECK(mine <= previous);
        previous = mine;
        const double reference = std::acos(double(x));
        CHECK_NEAR(mine, reference, floatTolerance(reference));
    }

    // acos(-x) + acos(x) = pi to within a float rounding.
    for (uint32_t i = 0; i < kSweepCount; i += 97) {
        const float x = sweepValue(i);
        if (!(x > Real(-1) && x < Real(1))) continue;
        CHECK_NEAR(double(fp::acos(-x)) + double(fp::acos(x)), 3.141592653589793, 4e-7);
    }
}

OPTIMA_TEST(fpmath, sin_and_cos_match_the_c_library) {
    CHECK_EQ(bitsOfFloat(fp::sin(Real(0))), bitsOfFloat(Real(0)));
    CHECK(std::signbit(fp::sin(Real(-0.0))));
    CHECK_EQ(fp::cos(Real(0)), Real(1));
    CHECK_EQ(fp::cos(Real(-0.0)), Real(1));
    CHECK(std::isnan(fp::sin(std::numeric_limits<Real>::infinity())));
    CHECK(std::isnan(fp::cos(std::numeric_limits<Real>::quiet_NaN())));

    // Exact reduction: the error stays within half a float ulp right up to the documented limit.
    double worstRatio = 0;  // error / (half ulp of the reference)
    for (uint32_t i = 0; i < kSweepCount; ++i) {
        const float x = sweepValue(i);
        if (!(std::fabs(x) < 1000000.0f)) continue;
        const float s = fp::sin(x), c = fp::cos(x);
        const double rs = std::sin(double(x)), rc = std::cos(double(x));
        worstRatio = std::fmax(worstRatio, std::fabs(double(s) - rs) / floatTolerance(rs));
        worstRatio = std::fmax(worstRatio, std::fabs(double(c) - rc) / floatTolerance(rc));
        CHECK_NEAR(s, rs, floatTolerance(rs));
        CHECK_NEAR(c, rc, floatTolerance(rc));
        CHECK_NEAR(double(s) * s + double(c) * c, 1.0, 4e-7);
    }
    CHECK(worstRatio <= 1.0);

    // Deliberately awkward arguments: near multiples of pi/2 (where sin is near 0 and the relative
    // error of a sloppy reduction shows), and the largest arguments still reduced exactly.
    const float awkward[] = {1.5707964f,    3.1415927f,   6.2831855f,   100.53096f,  1013.2118f,
                             10053.096f,    100530.97f,   999999.94f,   999999.0f,   -999983.62f,
                             5.4210109e-20f, 0.78539819f, 2.0943952f,   4.712389f};
    for (float x : awkward) {
        const double rs = std::sin(double(x)), rc = std::cos(double(x));
        CHECK_NEAR(fp::sin(x), rs, floatTolerance(rs));
        CHECK_NEAR(fp::cos(x), rc, floatTolerance(rc));
    }
}

OPTIMA_TEST(fpmath, exp_log_pow_and_cbrt_match_the_c_library) {
    CHECK_EQ(fp::exp(Real(0)), Real(1));
    CHECK_EQ(fp::exp(-std::numeric_limits<Real>::infinity()), Real(0));
    CHECK(fp::exp(std::numeric_limits<Real>::infinity()) == std::numeric_limits<Real>::infinity());
    CHECK(fp::exp(Real(88)) < std::numeric_limits<Real>::infinity());
    CHECK(fp::exp(Real(89)) == std::numeric_limits<Real>::infinity());
    CHECK_EQ(fp::log(Real(1)), Real(0));
    CHECK(fp::log(Real(0)) == -std::numeric_limits<Real>::infinity());
    CHECK(std::isnan(fp::log(Real(-1))));
    CHECK(fp::log(std::numeric_limits<Real>::infinity()) == std::numeric_limits<Real>::infinity());

    for (uint32_t i = 0; i < kSweepCount; ++i) {
        const float x = sweepValue(i);
        if (x >= Real(-86) && x <= Real(88)) {
            const double ref = std::exp(double(x));
            CHECK_NEAR(fp::exp(x), ref, floatTolerance(ref));
        }
        if (x > Real(0) && std::isfinite(x)) {
            const double ref = std::log(double(x));
            CHECK_NEAR(fp::log(x), ref, floatTolerance(ref));
        }
    }
    // Down to the smallest positive floats, where the result is a subnormal or zero.
    // exp(-150 ln 2) sits within 1e-6 of the tie between 0 and the smallest subnormal; the
    // reference is evaluated at the same float argument.
    const float tiny = -103.97208f;
    CHECK_EQ(fp::exp(tiny), float(std::exp(double(tiny))));
    CHECK_EQ(fp::exp(Real(-104)), Real(0));

    CHECK_EQ(fp::pow(Real(0.3f), Real(0)), Real(1));
    CHECK_EQ(fp::pow(Real(0.3f), Real(1)), Real(0.3f));
    CHECK_EQ(fp::pow(Real(-2), Real(3)), Real(-8));
    CHECK_EQ(fp::pow(Real(-2), Real(2)), Real(4));
    CHECK(std::isnan(fp::pow(Real(-2), Real(0.5))));
    CHECK(fp::pow(Real(1e-40), Real(-1)) == std::numeric_limits<Real>::infinity());  // 1e40 overflows
    CHECK_EQ(fp::pow(Real(0), Real(3)), Real(0));
    CHECK(fp::pow(Real(0), Real(-3)) == std::numeric_limits<Real>::infinity());
    CHECK(std::signbit(fp::pow(Real(-0.0), Real(3))));
    CHECK_EQ(fp::pow(std::numeric_limits<Real>::infinity(), Real(-1)), Real(0));
    CHECK(fp::pow(std::numeric_limits<Real>::infinity(), Real(2)) == std::numeric_limits<Real>::infinity());
    for (uint32_t i = 0; i < kSweepCount; ++i) {
        const float x = sweepValue(i);
        if (!(x > Real(0) && x <= Real(1))) continue;
        for (float y : {2.4f, 1.0f / 2.4f, 0.5f, 3.0f, -1.0f}) {
            const double ref = std::pow(double(x), double(y));
            if (!(ref <= double(std::numeric_limits<Real>::max()))) continue;  // overflows a float
            CHECK_NEAR(fp::pow(x, y), ref, floatTolerance(ref) + 1e-12 * std::fabs(ref));
        }
    }

    CHECK_EQ(fp::cbrt(0.0), 0.0);
    CHECK(fp::cbrt(std::numeric_limits<double>::infinity()) == std::numeric_limits<double>::infinity());
    CHECK(fp::cbrt(-std::numeric_limits<double>::infinity()) == -std::numeric_limits<double>::infinity());
    CHECK(std::signbit(fp::cbrt(-0.0)));
    for (int i = -3000; i <= 3000; ++i) {
        const double x = std::pow(10.0, i / 64.0);
        CHECK_NEAR(fp::cbrt(x), std::cbrt(x), 1e-12 * std::cbrt(x));
        CHECK_NEAR(fp::cbrt(-x), -std::cbrt(x), 1e-12 * std::cbrt(x));
    }
    CHECK_NEAR(fp::cbrt(5e-324), std::cbrt(5e-324), 1e-12 * std::cbrt(5e-324));  // smallest subnormal
}

// The C library is only a reference for accuracy; this is the property the pipeline relies on.
// These hashes were produced on macOS (Apple clang) and must be reproduced by every other
// compiler and operating system. A different value means floating-point evaluation changed:
// a fused multiply-add slipped in (OPTIMA_FP_CONTRACT=ON), a different operation order, or a
// platform that is not IEEE-754 for double.
OPTIMA_TEST(fpmath, results_are_fixed_bit_patterns) {
#if OPTIMA_FP_CONTRACT_ON
    std::printf("   [info] fixed bit patterns: skipped, OPTIMA_FP_CONTRACT=ON fuses multiply-adds\n");
#else
    Hash hAcos, hSin, hCos, hExp, hLog, hPow;
    for (uint32_t i = 0; i < kSweepCount; ++i) {
        const float x = sweepValue(i);
        hAcos.feed(fp::acos(x));
        if (std::fabs(x) < 1000000.0f) {
            hSin.feed(fp::sin(x));
            hCos.feed(fp::cos(x));
        }
        if (x >= Real(-86) && x <= Real(88)) hExp.feed(fp::exp(x));
        if (x > Real(0) && std::isfinite(x)) hLog.feed(fp::log(x));
        if (x > Real(0) && x <= Real(1)) {
            hPow.feed(fp::pow(x, 2.4f));
            hPow.feed(fp::pow(x, 1.0f / 2.4f));
        }
    }
    CHECK_EQ(hAcos.h, 2399773332465805794ULL);
    CHECK_EQ(hSin.h, 9955680436858436891ULL);
    CHECK_EQ(hCos.h, 11369445600831724707ULL);
    CHECK_EQ(hExp.h, 11832901763343257751ULL);
    CHECK_EQ(hLog.h, 10691821053903694965ULL);
    CHECK_EQ(hPow.h, 5184938576055049264ULL);
#endif
}
