// optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
#include <chrono>
#include <cstring>
#include <exception>
#include <iostream>

#include "test_util.h"

namespace optima::test {
Case*& registryHead() {
    static Case* head = nullptr;
    return head;
}
}  // namespace optima::test

int main(int argc, char** argv) {
    using namespace optima::test;
    const char* filter = argc > 1 ? argv[1] : "";
    int passed = 0, failed = 0;
    auto start = std::chrono::steady_clock::now();
    for (Case* c = registryHead(); c; c = c->next) {
        std::string full = std::string(c->suite) + "." + c->name;
        if (full.compare(0, std::strlen(filter), filter) != 0) continue;  // prefix: "mesh." or "mesh.weld"
        try {
            c->fn();
            ++passed;
        } catch (const std::exception& e) {
            ++failed;
            std::cout << "FAIL " << full << "\n     " << e.what() << "\n";
        }
    }
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::cout << (failed ? "FAILED " : "PASSED ") << passed << " passed, " << failed << " failed"
              << " (" << seconds << " s)\n";
    if (passed + failed == 0) std::cout << "no test name starts with '" << filter << "'\n";
    return failed || passed == 0 ? 1 : 0;
}
