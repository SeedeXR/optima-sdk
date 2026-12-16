// Hashes libm float results over a deterministic sweep of inputs. Prints one line per function:
// "<name> <fnv1a64 of all result bit patterns>". Compile and run on each platform, then diff.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

static uint64_t fnv = 1469598103934665603ULL;
static void feed(float v) {
    uint32_t bits;
    std::memcpy(&bits, &v, 4);
    for (int i = 0; i < 4; ++i) {
        fnv ^= (bits >> (8 * i)) & 0xFFu;
        fnv *= 1099511628211ULL;
    }
}
template <class F>
static void sweep(const char* name, F f) {
    fnv = 1469598103934665603ULL;
    for (uint64_t i = 0; i < (1u << 22); ++i) {
        float x = float(double(i) / double(1u << 22)) * 2.0f - 1.0f;  // [-1, 1]
        feed(f(x));
    }
    std::printf("%-10s %016llx\n", name, (unsigned long long)fnv);
}
int main() {
    sweep("acosf", [](float x) { return std::acos(x); });
    sweep("asinf", [](float x) { return std::asin(x); });
    sweep("atanf", [](float x) { return std::atan(x); });
    sweep("cosf", [](float x) { return std::cos(x * 100.0f); });
    sweep("sinf", [](float x) { return std::sin(x * 100.0f); });
    sweep("tanf", [](float x) { return std::tan(x * 1.5f); });
    sweep("powf", [](float x) { return std::pow(std::fabs(x), 2.4f); });
    sweep("cbrt", [](float x) { return (float)std::cbrt(double(x)); });
    sweep("expf", [](float x) { return std::exp(x * 20.0f); });
    sweep("logf", [](float x) { return std::log(std::fabs(x) + 1e-9f); });
    sweep("acos", [](float x) { return (float)std::acos(double(x)); });
    return 0;
}
