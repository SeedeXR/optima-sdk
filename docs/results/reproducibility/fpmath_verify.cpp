// Exhaustive / swept verification of optima::fp against the C library's double functions.
// Usage: verify <mode>   mode = acos | sincos | misc
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

#include "optima/fpmath.h"
namespace F = optima::fp;


static uint64_t fnv = 1469598103934665603ULL;
static void feed(float v) {
    uint32_t bits;
    std::memcpy(&bits, &v, 4);
    for (int i = 0; i < 4; ++i) {
        fnv ^= (bits >> (8 * i)) & 0xFFu;
        fnv *= 1099511628211ULL;
    }
}
static float bitsToFloat(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

int main(int argc, char** argv) {
    const char* mode = argc > 1 ? argv[1] : "acos";
    if (std::strcmp(mode, "acos") == 0) {
        // every float bit pattern
        double maxErr = 0, maxRel = 0;
        uint64_t n = 0, differ = 0;
        for (uint64_t b = 0; b <= 0xFFFFFFFFULL; ++b) {
            const float x = bitsToFloat(uint32_t(b));
            const float mine = F::acos(x);
            feed(mine);
            if (!(x >= -1.0f && x <= 1.0f)) continue;
            const double ref = std::acos(double(x));
            const double err = std::fabs(double(mine) - ref);
            ++n;
            if (err > maxErr) maxErr = err;
            const double rel = err / (ref == 0 ? 1 : ref);
            if (rel > maxRel) maxRel = rel;
            if (float(ref) != mine) ++differ;
        }
        std::printf("acos: n=%llu maxAbsErr=%.3e maxRelErr=%.3e floatResultsDifferingFromLibm=%llu hash=%016llx\n",
                    (unsigned long long)n, maxErr, maxRel, (unsigned long long)differ, (unsigned long long)fnv);
    } else if (std::strcmp(mode, "sincos") == 0) {
        double maxErrS = 0, maxErrC = 0;
        uint64_t n = 0, dS = 0, dC = 0;
        uint64_t hs = 1469598103934665603ULL, hc = 1469598103934665603ULL;
        for (uint64_t b = 0; b <= 0xFFFFFFFFULL; ++b) {
            const float x = bitsToFloat(uint32_t(b));
            if (!(std::fabs(x) < 1000000.0f)) continue;
            const float ms = F::sin(x), mc = F::cos(x);
            fnv = hs; feed(ms); hs = fnv;
            fnv = hc; feed(mc); hc = fnv;
            const double rs = std::sin(double(x)), rc = std::cos(double(x));
            const double es = std::fabs(double(ms) - rs), ec = std::fabs(double(mc) - rc);
            if (es > maxErrS) maxErrS = es;
            if (ec > maxErrC) maxErrC = ec;
            if (float(rs) != ms) ++dS;
            if (float(rc) != mc) ++dC;
            ++n;
        }
        std::printf("sincos: n=%llu sin maxAbsErr=%.3e differ=%llu hash=%016llx | cos maxAbsErr=%.3e differ=%llu hash=%016llx\n",
                    (unsigned long long)n, maxErrS, (unsigned long long)dS, (unsigned long long)hs, maxErrC,
                    (unsigned long long)dC, (unsigned long long)hc);
    } else if (std::strcmp(mode, "cbrt") == 0) {
        // 120,001 doubles assembled from bit patterns: every binade from 2^-1074 to 2^1023,
        // subnormals included, no libm in the input path.
        double c = 0;
        uint64_t hc = 1469598103934665603ULL;
        int64_t worst = -1;
        for (int i = 0; i <= 120000; ++i) {
            uint64_t bits;
            if (i <= 60000) {
                bits = uint64_t(i) * 3830977515826891653ULL;  // subnormals and low binades
                bits = (bits >> 12) | (uint64_t(i % 3 == 0) << 63);
            } else {
                const int exponent = int((i - 60001) % 2046);  // 0..2045 -> 2^-1022 .. below 2^1024
                bits = (uint64_t(exponent) << 52) | ((uint64_t(i) * 0x9E3779B97F4A7C15ULL) >> 12) |
                       (uint64_t(i % 2) << 63);
            }
            double x;
            std::memcpy(&x, &bits, 8);
            const double m = optima::fp::cbrt(x);
            fnv = hc; {
                uint64_t b; std::memcpy(&b, &m, 8);
                for (int k = 0; k < 8; ++k) { fnv ^= (b >> (8 * k)) & 0xFFu; fnv *= 1099511628211ULL; }
            }
            hc = fnv;
            const double r = std::cbrt(x);
            const double rel = std::fabs(m - r) / r;
            if (rel > c) { c = rel; worst = i; }
        }
        std::printf("cbrt: n=120001 maxRel=%.3e (i=%lld) hash=%016llx\n", c, (long long)worst, (unsigned long long)hc);
    } else {
        double e = 0, l = 0, p1 = 0, p2 = 0, c = 0;
        uint64_t he = 1469598103934665603ULL, hl = 1469598103934665603ULL, hp = 1469598103934665603ULL;
        for (uint64_t b = 0; b <= 0xFFFFFFFFULL; ++b) {
            const float x = bitsToFloat(uint32_t(b));
            const double dx = double(x);
            // exp over [-90, 90]
            if (x >= -90.0f && x <= 90.0f) {
                const float m = F::exp(x); fnv = he; feed(m); he = fnv;
                const double r = std::exp(dx);
                if (r <= 3.4028234663852886e38) e = std::fmax(e, std::fabs(double(m) - r) / r);  // else float overflow
            }
            // log over every finite positive float
            if (x > 0.0f && std::isfinite(x)) {
                const float m = F::log(x); fnv = hl; feed(m); hl = fnv;
                const double r = std::log(dx);
                l = std::fmax(l, std::fabs(double(m) - r) / std::fabs(r));
            }
            // sRGB transfer exponents over (0, 1]
            if (x > 0.0f && x <= 1.0f) {
                const float yA = 2.4f, yB = 1.0f / 2.4f;
                float m = F::pow(x, yA); fnv = hp; feed(m); hp = fnv;
                double r = std::pow(dx, double(yA));
                if (double(m) != 0.0 && r != 0.0) p1 = std::fmax(p1, std::fabs(double(m) - r) / r);
                m = F::pow(x, yB); fnv = hp; feed(m); hp = fnv;
                r = std::pow(dx, double(yB));
                if (double(m) != 0.0 && r != 0.0) p2 = std::fmax(p2, std::fabs(double(m) - r) / r);
            }
        }
        std::printf("misc: exp maxRel=%.3e hash=%016llx | log maxRel=%.3e hash=%016llx | pow2.4 maxRel=%.3e pow1/2.4 maxRel=%.3e hash=%016llx\n",
                    e, (unsigned long long)he, l, (unsigned long long)hl, p1, p2, (unsigned long long)hp);
    }
    return 0;
}
