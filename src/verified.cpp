// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/verified.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <mutex>
#include <new>
#include <thread>
#include <utility>
#include <vector>

#ifdef OPTIMA_HAVE_LEAN
#include <lean/lean.h>
#endif

namespace {

/// The same order as in the proved heap, also among equal keys, so that both give the same output: every entry ends where
/// its swaps would put it. Here the entry is carried, and the others move by one. The keys are by themselves, as the search
/// for a place needs nothing else.
struct NativeHeap {
    struct Payload {
        uint64_t ver;
        uint32_t id;
    };
    std::vector<uint64_t> keys;
    std::vector<Payload> payloads;  ///< at least as many as keys

    void push(uint64_t key, Payload payload) {
        size_t i = keys.size();
        payloads.resize(i + 1);  // first, so that a failed allocation leaves the heap as it was
        keys.push_back(key);
        uint64_t* const k = keys.data();
        Payload* const p = payloads.data();
        auto move = [&](size_t from) { k[i] = k[from]; p[i] = p[from]; i = from; };
        while (i > 0 && k[(i - 1) / 2] > key) move((i - 1) / 2);
        k[i] = key;
        p[i] = payload;
    }

    void pop() {
        const uint64_t key = keys.back();
        keys.pop_back();
        const size_t n = keys.size();
        const Payload payload = payloads[n];
        if (n == 0) return;
        // Which child is smaller cannot be predicted, so that is computed without a branch.
        uint64_t* const k = keys.data();
        Payload* const p = payloads.data();
        size_t i = 0;
        auto move = [&](size_t from) { k[i] = k[from]; p[i] = p[from]; i = from; };
        for (size_t left = 1; left + 1 < n; left = 2 * i + 1) {
            prefetch(k + std::min(4 * left + 3, n - 1));  // two steps ahead
            prefetch(p + std::min(2 * left + 1, n - 1));
            const size_t child = left + size_t(k[left + 1] < k[left]);
            if (k[child] >= key) break;
            move(child);
        }
        if (2 * i + 2 == n && k[n - 1] < key) move(n - 1);  // a last child without a sibling
        k[i] = key;
        p[i] = payload;
    }

    static void prefetch([[maybe_unused]] const void* p) {
#if defined(__GNUC__)
        __builtin_prefetch(p);
#endif
    }
};

#ifdef OPTIMA_HAVE_LEAN
extern "C" {
void lean_initialize_runtime_module();
void lean_initialize_thread();
void lean_finalize_thread();
void lean_finalize_task_manager();
lean_object* initialize_optima__core_Optima_Core_Heap(uint8_t builtin);
lean_object* initialize_optima__core_Optima_Core_Api(uint8_t builtin);
lean_object* optima_heap_create(uint32_t capacity);
lean_object* optima_heap_push(lean_object* q, uint32_t id, uint64_t key, uint64_t ver);
lean_object* optima_heap_pop(lean_object* q);
uint32_t optima_heap_size(lean_object* q);
uint64_t optima_heap_top_key(lean_object* q);
uint32_t optima_heap_top_id(lean_object* q);
uint64_t optima_heap_top_ver(lean_object* q);
}

std::once_flag g_leanInitOnce;
std::thread::id g_leanMainThread;
std::atomic<bool> g_leanShuttingDown{false};

void finalizeLeanAtExit() {
    g_leanShuttingDown.store(true, std::memory_order_release);
    lean_finalize_task_manager();
}

void ensureLeanRuntime() {
    std::call_once(g_leanInitOnce, []() {
        g_leanMainThread = std::this_thread::get_id();
        // Initialize only the Lean runtime + Init + OptimaCore modules rather
        // than lean_initialize() (which pulls in the full Lean compiler).
        lean_initialize_runtime_module();
        lean_object* r1 = initialize_optima__core_Optima_Core_Heap(0);
        if (lean_io_result_is_error(r1)) {
            lean_io_result_show_error(r1);
            std::abort();
        }
        lean_dec_ref(r1);
        lean_object* r2 = initialize_optima__core_Optima_Core_Api(0);
        if (lean_io_result_is_error(r2)) {
            lean_io_result_show_error(r2);
            std::abort();
        }
        lean_dec_ref(r2);
        lean_io_mark_end_initialization();
        std::atexit(finalizeLeanAtExit);
    });
}

struct LeanThreadGuard {
    bool initialized = false;
    bool ownsThread = false;

    void ensure() {
        if (initialized) return;
        ensureLeanRuntime();
        initialized = true;
        if (std::this_thread::get_id() != g_leanMainThread) {
            lean_initialize_thread();
            ownsThread = true;
        }
    }

    ~LeanThreadGuard() {
        if (ownsThread && !g_leanShuttingDown.load(std::memory_order_acquire)) {
            lean_finalize_thread();
        }
    }
};

thread_local LeanThreadGuard g_leanThreadGuard;

inline lean_object* toLean(OptimaPq* q) { return reinterpret_cast<lean_object*>(q); }
inline lean_object* toLeanConst(const OptimaPq* q) {
    return const_cast<lean_object*>(reinterpret_cast<const lean_object*>(q));
}
inline OptimaPq* fromLean(lean_object* o) { return reinterpret_cast<OptimaPq*>(o); }
#endif

}  // namespace

extern "C" {

// ---------------------------------------------------------------- native backend

OptimaPq* optima_native_pq_create(uint32_t capacity) {
    auto* h = new (std::nothrow) NativeHeap();
    if (!h) return nullptr;
    try {
        h->keys.reserve(capacity);
        h->payloads.reserve(capacity);
    } catch (...) {
        delete h;
        return nullptr;
    }
    return reinterpret_cast<OptimaPq*>(h);
}

void optima_native_pq_destroy(OptimaPq* q) {
    delete reinterpret_cast<NativeHeap*>(q);
}

OptimaPq* optima_native_pq_push(OptimaPq* q, uint32_t id, uint64_t key, uint64_t ver) {
    if (!q) return nullptr;
    reinterpret_cast<NativeHeap*>(q)->push(key, {ver, id});
    return q;
}

OptimaPq* optima_native_pq_pop(OptimaPq* q) {
    if (!q) return nullptr;
    auto* h = reinterpret_cast<NativeHeap*>(q);
    if (!h->keys.empty()) h->pop();
    return q;
}

uint32_t optima_native_pq_size(const OptimaPq* q) {
    if (!q) return 0;
    return static_cast<uint32_t>(reinterpret_cast<const NativeHeap*>(q)->keys.size());
}

uint64_t optima_native_pq_top_key(const OptimaPq* q) {
    if (!q) return 0;
    const auto* h = reinterpret_cast<const NativeHeap*>(q);
    return h->keys.empty() ? 0 : h->keys[0];
}

uint32_t optima_native_pq_top_id(const OptimaPq* q) {
    if (!q) return 0;
    const auto* h = reinterpret_cast<const NativeHeap*>(q);
    return h->keys.empty() ? 0 : h->payloads[0].id;
}

uint64_t optima_native_pq_top_ver(const OptimaPq* q) {
    if (!q) return 0;
    const auto* h = reinterpret_cast<const NativeHeap*>(q);
    return h->keys.empty() ? 0 : h->payloads[0].ver;
}

// ---------------------------------------------------------------- active backend

#ifdef OPTIMA_HAVE_LEAN

OptimaPq* optima_pq_create(uint32_t capacity) {
    g_leanThreadGuard.ensure();
    return fromLean(optima_heap_create(capacity));
}

void optima_pq_destroy(OptimaPq* q) {
    if (!q) return;
    g_leanThreadGuard.ensure();
    lean_dec(toLean(q));
}

OptimaPq* optima_pq_push(OptimaPq* q, uint32_t id, uint64_t key, uint64_t ver) {
    if (!q) return nullptr;
    g_leanThreadGuard.ensure();
    return fromLean(optima_heap_push(toLean(q), id, key, ver));
}

OptimaPq* optima_pq_pop(OptimaPq* q) {
    if (!q) return nullptr;
    g_leanThreadGuard.ensure();
    return fromLean(optima_heap_pop(toLean(q)));
}

uint32_t optima_pq_size(const OptimaPq* q) {
    if (!q) return 0;
    g_leanThreadGuard.ensure();
    lean_object* obj = toLeanConst(q);
    lean_inc(obj);
    return optima_heap_size(obj);
}

uint64_t optima_pq_top_key(const OptimaPq* q) {
    if (!q) return 0;
    g_leanThreadGuard.ensure();
    lean_object* obj = toLeanConst(q);
    lean_inc(obj);
    return optima_heap_top_key(obj);
}

uint32_t optima_pq_top_id(const OptimaPq* q) {
    if (!q) return 0;
    g_leanThreadGuard.ensure();
    lean_object* obj = toLeanConst(q);
    lean_inc(obj);
    return optima_heap_top_id(obj);
}

uint64_t optima_pq_top_ver(const OptimaPq* q) {
    if (!q) return 0;
    g_leanThreadGuard.ensure();
    lean_object* obj = toLeanConst(q);
    lean_inc(obj);
    return optima_heap_top_ver(obj);
}

const char* optima_pq_implementation(void) { return "lean-verified"; }

const char* optima_pq_proof_id(void) {
#ifdef OPTIMA_PROOF_ID
    return OPTIMA_PROOF_ID;
#else
    return "lean-4.36.0";
#endif
}

#else  // !OPTIMA_HAVE_LEAN

OptimaPq* optima_pq_create(uint32_t capacity) { return optima_native_pq_create(capacity); }
void optima_pq_destroy(OptimaPq* q) { optima_native_pq_destroy(q); }
OptimaPq* optima_pq_push(OptimaPq* q, uint32_t id, uint64_t key, uint64_t ver) {
    return optima_native_pq_push(q, id, key, ver);
}
OptimaPq* optima_pq_pop(OptimaPq* q) { return optima_native_pq_pop(q); }
uint32_t optima_pq_size(const OptimaPq* q) { return optima_native_pq_size(q); }
uint64_t optima_pq_top_key(const OptimaPq* q) { return optima_native_pq_top_key(q); }
uint32_t optima_pq_top_id(const OptimaPq* q) { return optima_native_pq_top_id(q); }
uint64_t optima_pq_top_ver(const OptimaPq* q) { return optima_native_pq_top_ver(q); }
const char* optima_pq_implementation(void) { return "native"; }
const char* optima_pq_proof_id(void) { return ""; }

#endif

}  // extern "C"
