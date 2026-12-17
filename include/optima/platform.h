// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace optima::platform {

const char* osName();            ///< "macOS", "Linux" or "Windows"
const char* cpuArchName();       ///< "arm64" or "x86_64"

/// Logical CPUs this process may run on (honours affinity masks and processor groups).
uint32_t hardwareThreads();
size_t pageSize();

struct CpuFeatures {
    bool neon = false, sse2 = false, ssse3 = false, sse41 = false, avx2 = false, avx512f = false;
};
CpuFeatures cpuFeatures();

double nowSeconds();  ///< steady monotonic clock

struct MemoryInfo {
    size_t currentBytes = 0;  ///< resident set size
    size_t peakBytes = 0;     ///< high-water mark of the resident set
};
MemoryInfo processMemory();

/// Fixed-size thread pool. Tasks are batched ranges of a `[0, count)` loop so that per-task
/// overhead is amortised; exceptions thrown inside tasks are rethrown on the caller's thread
/// after all work has completed.
class ThreadPool {
public:
    explicit ThreadPool(uint32_t threads = 0);  ///< 0 = hardwareThreads()
    ~ThreadPool();
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    /// Runs `fn(begin, end)` over contiguous chunks of `[0, count)`, each at least `grain` items
    /// (the last chunk may be shorter). Blocks until every chunk has finished.
    void parallelFor(uint64_t count, uint64_t grain, const std::function<void(uint64_t, uint64_t)>& fn);
    /// Runs `fn(i)` once per region on up to `threadCount()` threads. Blocks until all finished.
    void parallelRegions(uint32_t regions, const std::function<void(uint32_t)>& fn);

    uint32_t threadCount() const { return threads_; }
    /// 0-based index of the calling worker thread, or `threadCount()` on a foreign thread.
    uint32_t workerIndex() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    uint32_t threads_ = 1;
};

}  // namespace optima::platform
