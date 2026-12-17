// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "optima/mesh.h"
#include "optima/verified.h"

namespace optima {

/// Which heap serves a `PriorityQueue`.
enum class PriorityQueueBackend {
    Default,  ///< the Lean 4 machine-checked heap when optima was built with it, otherwise native
    Native,   ///< the native C++ heap: same contract, no formal guarantee, lower per-operation cost
};

/// Backend that `PriorityQueue` objects constructed from now on will use (process-wide).
PriorityQueueBackend defaultPriorityQueueBackend();
/// Selects the backend for subsequently constructed `PriorityQueue` objects and returns the previous one.
PriorityQueueBackend setDefaultPriorityQueueBackend(PriorityQueueBackend backend);
/// "lean-verified" or "native".
const char* priorityQueueBackendName(PriorityQueueBackend backend);

namespace detail {

/// Routes to the always-available native heap.
struct NativeHeapOps {
    NativeHeapOps(PriorityQueueBackend) {}
    OptimaPq* create(uint32_t capacity) { return optima_native_pq_create(capacity); }
    void destroy(OptimaPq* q) { optima_native_pq_destroy(q); }
    OptimaPq* push(OptimaPq* q, uint32_t id, uint64_t key, uint64_t ver) {
        return optima_native_pq_push(q, id, key, ver);
    }
    OptimaPq* pop(OptimaPq* q) { return optima_native_pq_pop(q); }
    uint32_t size(const OptimaPq* q) { return optima_native_pq_size(q); }
    uint64_t topKey(const OptimaPq* q) { return optima_native_pq_top_key(q); }
    uint32_t topId(const OptimaPq* q) { return optima_native_pq_top_id(q); }
    uint64_t topVer(const OptimaPq* q) { return optima_native_pq_top_ver(q); }
    const char* name() const { return "native"; }
};

/// Routes to the heap chosen when the queue was constructed. A queue keeps its backend for its
/// whole lifetime, so switching the process default never mixes ABIs on one handle.
struct SelectableHeapOps {
    bool native = false;
    explicit SelectableHeapOps(PriorityQueueBackend backend) : native(backend == PriorityQueueBackend::Native) {}
    OptimaPq* create(uint32_t capacity) { return native ? optima_native_pq_create(capacity) : optima_pq_create(capacity); }
    void destroy(OptimaPq* q) {
        if (native) optima_native_pq_destroy(q);
        else optima_pq_destroy(q);
    }
    OptimaPq* push(OptimaPq* q, uint32_t id, uint64_t key, uint64_t ver) {
        return native ? optima_native_pq_push(q, id, key, ver) : optima_pq_push(q, id, key, ver);
    }
    OptimaPq* pop(OptimaPq* q) { return native ? optima_native_pq_pop(q) : optima_pq_pop(q); }
    uint32_t size(const OptimaPq* q) { return native ? optima_native_pq_size(q) : optima_pq_size(q); }
    uint64_t topKey(const OptimaPq* q) {
        return native ? optima_native_pq_top_key(q) : optima_pq_top_key(q);
    }
    uint32_t topId(const OptimaPq* q) { return native ? optima_native_pq_top_id(q) : optima_pq_top_id(q); }
    uint64_t topVer(const OptimaPq* q) { return native ? optima_native_pq_top_ver(q) : optima_pq_top_ver(q); }
    const char* name() const { return native ? "native" : optima_pq_implementation(); }
};

}  // namespace detail

/// Indexed priority queue with lazy invalidation, implementing the client state `Q`
/// proved in Optima/Heap/Proofs.lean (`Q.push_ok_live`, `Q.remove_live`, `Q.pop_some`, `Q.pop_none`).
///
/// Every `push(id, key)` assigns a strictly increasing 64-bit generation (`nextVer_`),
/// records it in `version_[id]`, and marks `present_[id] = 1`. Earlier heap entries for `id`
/// carry older generations and are discarded lazily when they reach the root during `pop`.
template <class HeapOps>
class BasicPriorityQueue {
public:
    /// Uses the process default backend at the moment of construction.
    explicit BasicPriorityQueue(uint32_t capacity) : BasicPriorityQueue(capacity, defaultPriorityQueueBackend()) {}
    BasicPriorityQueue(uint32_t capacity, PriorityQueueBackend backend)
        : ops_(backend), capacity_(capacity), present_(capacity, 0), version_(capacity, 0), heap_(ops_.create(capacity)) {}

    ~BasicPriorityQueue() {
        if (heap_) ops_.destroy(heap_);
    }

    BasicPriorityQueue(const BasicPriorityQueue&) = delete;
    BasicPriorityQueue& operator=(const BasicPriorityQueue&) = delete;

    bool valid() const { return heap_ != nullptr; }
    uint32_t capacity() const { return capacity_; }

    /// Inserts or updates `id` with `key`. Returns false if `id >= capacity()` or invalid.
    bool push(uint32_t id, uint64_t key) {
        if (!heap_ || id >= capacity_) return false;
        uint64_t ver = ++nextVer_;
        if (!present_[id]) {
            present_[id] = 1;
            ++liveCount_;
        }
        version_[id] = ver;
        heap_ = ops_.push(heap_, id, key, ver);
        return heap_ != nullptr;
    }

    /// Marks `id` as absent (its heap entry, if any, becomes stale).
    void remove(uint32_t id) {
        if (id >= capacity_ || !present_[id]) return;
        present_[id] = 0;
        --liveCount_;
    }

    /// Removes and returns the live entry with the smallest key; discards stale entries lazily.
    bool pop(uint32_t& id, uint64_t& key) {
        if (!heap_) return false;
        while (ops_.size(heap_) > 0) {
            uint32_t topId = ops_.topId(heap_);
            uint64_t topKey = ops_.topKey(heap_);
            uint64_t topVer = ops_.topVer(heap_);
            heap_ = ops_.pop(heap_);
            if (topId < capacity_ && present_[topId] && version_[topId] == topVer) {
                present_[topId] = 0;
                --liveCount_;
                id = topId;
                key = topKey;
                return true;
            }
        }
        return false;
    }

    bool contains(uint32_t id) const { return id < capacity_ && present_[id] != 0; }
    uint32_t size() const { return liveCount_; }
    uint32_t heapSize() const { return heap_ ? ops_.size(heap_) : 0; }
    bool empty() const { return liveCount_ == 0; }
    /// Heap serving this queue: "lean-verified" or "native".
    const char* implementation() const { return ops_.name(); }

private:
    HeapOps ops_;
    uint32_t capacity_ = 0;
    std::vector<uint8_t> present_;
    std::vector<uint64_t> version_;
    OptimaPq* heap_ = nullptr;
    uint32_t liveCount_ = 0;
    uint64_t nextVer_ = 0;
};

/// Default priority queue. Served by the Lean-verified heap when optima is built with it
/// (unless `PriorityQueueBackend::Native` is selected), by the native heap otherwise.
using PriorityQueue = BasicPriorityQueue<detail::SelectableHeapOps>;
/// Explicit native priority queue (always available for differential testing and benchmarking).
using NativePriorityQueue = BasicPriorityQueue<detail::NativeHeapOps>;

struct Stats {
    Index vertices = 0, triangles = 0;
    long long eulerCharacteristic = 0;
    size_t boundaryEdges = 0, nonManifoldEdges = 0;
    Real surfaceArea = Real(0), enclosedVolume = Real(0);
    AABB bounds;
    bool hasNormals = false, hasUvs = false;
};

Stats computeStats(const Mesh& mesh);
/// One JSON object describing the mesh and, optionally, a processing result.
std::string statsJson(const Mesh& mesh, const char* name);

/// What a reduction did to the look of a model. Distance alone misses most of it: a flat wall can lose its whole
/// texture, and a tree nine of ten leaves, at a distance of zero.
struct SurfaceChange {
    /// The larger of original to result (something is missing) and result to original (something sticks out), as a
    /// fraction of the diagonal. The maximum is the largest found at the points, and can be larger between them.
    Real meanDistance = Real(0), maxDistance = Real(0);
    Real normalAngle = Real(0);                          ///< mean, in degrees, between shading normals (or faces)
    Real textureSlip = Real(-1);                         ///< median way along the surface, fraction of the diagonal; -1 without UVs
    Real area = Real(1);                                 ///< surface area of the result divided by that of the original
};
/// Measured at about `samples` points spread evenly over each surface, and as many of its vertices.
SurfaceChange measureChange(const Mesh& original, const Mesh& result, Index samples = 20000);
std::string describe(const SurfaceChange& change);

/// One JSON object with platform facts (OS, CPU count, page size, SIMD features, queue in use).
std::string platformJson();

}  // namespace optima
