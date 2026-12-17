// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

//  Raw binary min-heap of (id, key, ver) tuples — C ABI.
//
//  Ownership convention (dictated by Lean 4's @[export] ABI, where every exported
//  function consumes its Array argument so the runtime can mutate unique arrays in place):
//    * `optima_pq_create` returns a freshly owned handle (or NULL on failure).
//    * `optima_pq_push` and `optima_pq_pop` CONSUME `q` and return the updated handle.
//      Callers must replace their pointer with the returned handle and never reuse the old one.
//    * `optima_pq_destroy` consumes and frees `q` (NULL-safe).
//    * `optima_pq_size` and `optima_pq_top_*` BORROW `q` without consuming it.
//      (In the Lean-verified backend the C++ shim increments the reference count before
//      invoking the consuming Lean export so `q` remains valid after the call.)
//
//  Functional contract (machine-checked in Optima/Heap/Proofs.lean):
//    * `create` produces a valid min-heap of size 0.
//    * `push(q, id, key, ver)` adds exactly `(key, id, ver)` and preserves heap order.
//    * `pop(q)` on a non-empty heap removes the root (a minimum key) and preserves heap order;
//      on an empty heap it leaves the heap empty.
//    * `top_key`, `top_id`, `top_ver` return the root entry's fields (0 when empty).
//
//  Lazy invalidation (updating/removing ids by generation numbers) is layered on top in
//  `optima::PriorityQueue` (report.h) and proved correct in Optima/Heap/Proofs.lean (`Q.*`).

typedef struct OptimaPq OptimaPq;

OptimaPq* optima_pq_create(uint32_t capacity);
void optima_pq_destroy(OptimaPq* q);
OptimaPq* optima_pq_push(OptimaPq* q, uint32_t id, uint64_t key, uint64_t ver);
OptimaPq* optima_pq_pop(OptimaPq* q);
uint32_t optima_pq_size(const OptimaPq* q);
uint64_t optima_pq_top_key(const OptimaPq* q);
uint32_t optima_pq_top_id(const OptimaPq* q);
uint64_t optima_pq_top_ver(const OptimaPq* q);

const char* optima_pq_implementation(void);  ///< "lean-verified" or "native"
const char* optima_pq_proof_id(void);        ///< e.g. "lean-4.36.0" or ""

//  Always-compiled native C++ reference backend with the exact same ABI. It backs
//  `optima_pq_*` in builds without Lean, and remains selectable at runtime in builds with Lean
//  (see PriorityQueueBackend in report.h), so both heaps can be compared inside one process.
//  A handle from one family must only ever be passed to functions of that same family.
OptimaPq* optima_native_pq_create(uint32_t capacity);
void optima_native_pq_destroy(OptimaPq* q);
OptimaPq* optima_native_pq_push(OptimaPq* q, uint32_t id, uint64_t key, uint64_t ver);
OptimaPq* optima_native_pq_pop(OptimaPq* q);
uint32_t optima_native_pq_size(const OptimaPq* q);
uint64_t optima_native_pq_top_key(const OptimaPq* q);
uint32_t optima_native_pq_top_id(const OptimaPq* q);
uint64_t optima_native_pq_top_ver(const OptimaPq* q);

#ifdef __cplusplus
}  // extern "C"
#endif
