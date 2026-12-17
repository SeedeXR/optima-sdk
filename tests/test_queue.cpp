// optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
#include <algorithm>
#include <map>
#include <thread>
#include <utility>
#include <vector>

#include "optima/optima.h"
#include "test_util.h"

using namespace optima;
using namespace optima::test;

OPTIMA_TEST(queue, basic_push_pop_remove) {
    PriorityQueue q(64);
    CHECK(q.valid());
    CHECK_EQ(q.size(), 0u);

    CHECK(q.push(5, 500));
    CHECK(q.push(2, 200));
    CHECK(q.push(9, 900));
    CHECK(q.push(2, 100));  // update id 2 to smaller key
    CHECK(q.push(5, 800));  // update id 5 to larger key
    CHECK_EQ(q.size(), 3u);

    q.remove(9);
    CHECK_EQ(q.size(), 2u);
    CHECK(!q.contains(9));
    CHECK(q.contains(2));

    uint32_t id = 0;
    uint64_t key = 0;
    CHECK(q.pop(id, key));
    CHECK_EQ(id, 2u);
    CHECK_EQ(key, 100u);

    CHECK(q.pop(id, key));
    CHECK_EQ(id, 5u);
    CHECK_EQ(key, 800u);

    CHECK(!q.pop(id, key));
    CHECK_EQ(q.size(), 0u);
}

OPTIMA_TEST(queue, differential_lean_vs_native_and_oracle) {
    // Runs the active backend (Lean-verified when OPTIMA_HAVE_LEAN=1), the always-compiled native
    // backend, and a std::map oracle in lockstep over 40,000 random operations.
    constexpr uint32_t kCap = 512;
    PriorityQueue active(kCap);
    NativePriorityQueue native(kCap);
    std::map<uint32_t, uint64_t> oracle;

    Random rng(0xC0FFEE123456789ULL);
    for (int step = 0; step < 40000; ++step) {
        uint32_t op = rng.below(10);
        if (op < 5) {
            uint32_t id = rng.below(kCap);
            uint64_t key = rng.next() % 100000;
            CHECK(active.push(id, key));
            CHECK(native.push(id, key));
            oracle[id] = key;
        } else if (op < 7) {
            uint32_t id = rng.below(kCap);
            active.remove(id);
            native.remove(id);
            oracle.erase(id);
        } else {
            uint32_t aId = 0, nId = 0;
            uint64_t aKey = 0, nKey = 0;
            bool aOk = active.pop(aId, aKey);
            bool nOk = native.pop(nId, nKey);
            CHECK_EQ(aOk, nOk);
            CHECK_EQ(aOk, !oracle.empty());
            if (aOk) {
                uint64_t minKey = ~uint64_t{0};
                for (const auto& kv : oracle) minKey = std::min(minKey, kv.second);
                CHECK_EQ(aKey, minKey);
                CHECK_EQ(nKey, minKey);
                // Reconcile tie-breaking if multiple ids share minKey.
                CHECK(oracle.count(aId) && oracle[aId] == minKey);
                if (aId != nId) {
                    // Sync native to match active's popped tie so subsequent steps stay identical.
                    CHECK(oracle.count(nId) && oracle[nId] == minKey);
                    native.push(nId, minKey);
                    native.remove(aId);
                }
                oracle.erase(aId);
            }
        }
        CHECK_EQ(active.size(), uint32_t(oracle.size()));
        CHECK_EQ(native.size(), uint32_t(oracle.size()));
    }

    // Drain remaining entries and verify monotone non-decreasing order + exact multiset.
    uint64_t prevKey = 0;
    uint32_t id = 0;
    uint64_t key = 0;
    while (active.pop(id, key)) {
        CHECK(key >= prevKey);
        prevKey = key;
        CHECK(oracle.count(id) && oracle[id] == key);
        oracle.erase(id);
    }
    CHECK(oracle.empty());
    CHECK_EQ(active.size(), 0u);
}

// Equal costs are common (flat areas, symmetric models), and their order decides which triangles stay. So the heaps have to
// agree entry by entry, and with the plain textbook heap whose swaps the proofs are about.
OPTIMA_TEST(queue, equal_keys_leave_every_heap_in_the_same_order) {
    struct Entry { uint64_t key; uint32_t id; uint64_t ver; };
    Random rng(77);
    for (uint32_t keys : {1u, 2u, 5u, 100u}) {
        std::vector<Entry> plain;
        OptimaPq* active = optima_pq_create(4);
        OptimaPq* native = optima_native_pq_create(4);
        for (uint32_t step = 0; step < 6000; ++step) {
            if (step < 4000 && rng.below(5) < 3) {
                plain.push_back({rng.below(keys), step, uint64_t(step) << 33});
                active = optima_pq_push(active, step, plain.back().key, plain.back().ver);
                native = optima_native_pq_push(native, step, plain.back().key, plain.back().ver);
                for (size_t i = plain.size() - 1; i > 0 && plain[(i - 1) / 2].key > plain[i].key; i = (i - 1) / 2) std::swap(plain[(i - 1) / 2], plain[i]);
            } else {
                active = optima_pq_pop(active);
                native = optima_native_pq_pop(native);
                if (!plain.empty()) {
                    std::swap(plain.front(), plain.back());
                    plain.pop_back();
                }
                for (size_t i = 0;;) {
                    size_t child = 2 * i + 1;
                    if (child >= plain.size()) break;
                    if (child + 1 < plain.size() && plain[child + 1].key < plain[child].key) ++child;
                    if (!(plain[child].key < plain[i].key)) break;
                    std::swap(plain[i], plain[child]);
                    i = child;
                }
            }
            const Entry top = plain.empty() ? Entry{0, 0, 0} : plain[0];
            CHECK(optima_pq_size(active) == plain.size() && optima_native_pq_size(native) == plain.size());
            CHECK(optima_pq_top_key(active) == top.key && optima_pq_top_id(active) == top.id && optima_pq_top_ver(active) == top.ver);
            CHECK(optima_native_pq_top_key(native) == top.key && optima_native_pq_top_id(native) == top.id && optima_native_pq_top_ver(native) == top.ver);
        }
        optima_pq_destroy(active);
        optima_native_pq_destroy(native);
    }
}

OPTIMA_TEST(queue, multithreaded_isolated_heaps) {
    constexpr int kThreads = 4;
    std::vector<std::thread> threads;
    std::vector<int> ok(kThreads, 0);
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t]() {
            PriorityQueue q(4096);
            Random rng(uint64_t(t + 1) * 0x9E3779B97F4A7C15ULL);
            for (int i = 0; i < 20000; ++i) {
                q.push(rng.below(4096), rng.next());
            }
            uint64_t prev = 0;
            uint32_t id = 0;
            uint64_t key = 0;
            while (q.pop(id, key)) {
                if (key < prev) return;
                prev = key;
            }
            if (q.size() == 0) ok[t] = 1;
        });
    }
    for (auto& th : threads) th.join();
    for (int t = 0; t < kThreads; ++t) CHECK_EQ(ok[t], 1);
}

OPTIMA_TEST(queue, priority_key_total_order) {
    const double vals[] = {
        -std::numeric_limits<double>::infinity(),
        -1e300,
        -1.0,
        -1e-300,
        -0.0,
        0.0,
        1e-300,
        1.0,
        1e300,
        std::numeric_limits<double>::infinity(),
        std::numeric_limits<double>::quiet_NaN(),
    };
    const size_t n = sizeof(vals) / sizeof(vals[0]);
    CHECK_EQ(priorityKeyOf(-0.0), priorityKeyOf(0.0));
    for (size_t i = 0; i + 1 < n; ++i) {
        uint64_t ka = priorityKeyOf(vals[i]);
        uint64_t kb = priorityKeyOf(vals[i + 1]);
        if (vals[i] == 0.0 && vals[i + 1] == 0.0) {
            CHECK_EQ(ka, kb);
        } else {
            CHECK(ka < kb);
        }
    }
}
