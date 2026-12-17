// optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace optima::test {

struct Case {
    const char* suite;
    const char* name;
    void (*fn)();
    Case* next;
};
Case*& registryHead();
/// Registers a test function at static-initialisation time.
struct Registrar {
    Registrar(const char* suite, const char* name, void (*fn)()) {
        Case* c = new Case{suite, name, fn, nullptr};
        Case*& head = registryHead();
        if (!head) {
            head = c;
            return;
        }
        Case* tail = head;
        while (tail->next) tail = tail->next;
        tail->next = c;
    }
};

inline void fail(const char* file, int line, const std::string& what) {
    throw std::runtime_error(std::string(file) + ":" + std::to_string(line) + ": " + what);
}

/// Deterministic 64-bit PRNG (splitmix64) so failures are reproducible from a printed seed.
struct Random {
    uint64_t state;
    explicit Random(uint64_t seed) : state(seed) {}
    uint64_t next() {
        uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    double uniform() { return double(next() >> 11) * (1.0 / 9007199254740992.0); }
    float range(float lo, float hi) { return lo + float(uniform()) * (hi - lo); }
    uint32_t below(uint32_t n) { return uint32_t(next() % n); }
};

}  // namespace optima::test

#define OPTIMA_TEST(suite, name)                                                              \
    static void OPTIMA_TEST_FN_##suite##_##name();                                            \
    static ::optima::test::Registrar OPTIMA_TEST_REG_##suite##_##name(#suite, #name,          \
                                                                     &OPTIMA_TEST_FN_##suite##_##name); \
    static void OPTIMA_TEST_FN_##suite##_##name()

#define CHECK(cond)                                                                           \
    do {                                                                                      \
        if (!(cond)) ::optima::test::fail(__FILE__, __LINE__, "CHECK(" #cond ")");            \
    } while (0)

#define CHECK_MSG(cond, msg)                                                                  \
    do {                                                                                      \
        if (!(cond)) ::optima::test::fail(__FILE__, __LINE__, std::string("CHECK(" #cond "): ") + (msg)); \
    } while (0)

#define CHECK_EQ(a, b)                                                                        \
    do {                                                                                      \
        auto va_ = (a);                                                                       \
        auto vb_ = (b);                                                                       \
        if (!(va_ == vb_))                                                                    \
            ::optima::test::fail(__FILE__, __LINE__,                                           \
                                 std::string("CHECK_EQ(" #a ", " #b "): ") + std::to_string(va_) + \
                                     " != " + std::to_string(vb_));                            \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                                 \
    do {                                                                                      \
        double va_ = double(a), vb_ = double(b);                                              \
        if (!(std::fabs(va_ - vb_) <= (eps)))                                                 \
            ::optima::test::fail(__FILE__, __LINE__,                                           \
                                 std::string("CHECK_NEAR(" #a ", " #b "): ") + std::to_string(va_) + \
                                     " vs " + std::to_string(vb_));                            \
    } while (0)
