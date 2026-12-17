// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/platform.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#endif
#else
#include <sys/resource.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach/mach.h>
#include <sys/sysctl.h>
#elif defined(__linux__)
#include <sched.h>
#endif
#endif

#if !defined(_MSC_VER) && (defined(__x86_64__) || defined(__i386__))
#include <cpuid.h>
#endif

namespace optima::platform {

const char* osName() {
#if defined(__APPLE__)
    return "macOS";
#elif defined(__linux__)
    return "Linux";
#elif defined(_WIN32)
    return "Windows";
#else
    return "Unknown";
#endif
}

const char* cpuArchName() {
#if defined(__aarch64__) || defined(_M_ARM64)
    return "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    return "x86_64";
#elif defined(__i386__) || defined(_M_IX86)
    return "x86";
#else
    return "unknown";
#endif
}

uint32_t hardwareThreads() {
#if defined(_WIN32)
    DWORD count = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (count > 0) return static_cast<uint32_t>(count);
#elif defined(__linux__)
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof(set), &set) == 0) {
        int c = CPU_COUNT(&set);
        if (c > 0) return static_cast<uint32_t>(c);
    }
#elif defined(__APPLE__)
    uint32_t count = 0;
    size_t len = sizeof(count);
    if (sysctlbyname("hw.logicalcpu", &count, &len, nullptr, 0) == 0 && count > 0) {
        return count;
    }
#endif
    unsigned c = std::thread::hardware_concurrency();
    return c > 0 ? static_cast<uint32_t>(c) : 1u;
}

size_t pageSize() {
#if defined(_WIN32)
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    return si.dwPageSize > 0 ? static_cast<size_t>(si.dwPageSize) : 4096u;
#else
    long p = sysconf(_SC_PAGESIZE);
    return p > 0 ? static_cast<size_t>(p) : 4096u;
#endif
}

CpuFeatures cpuFeatures() {
    CpuFeatures f{};
#if defined(__aarch64__) || defined(_M_ARM64) || defined(__ARM_NEON)
    f.neon = true;
#elif defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
    unsigned ebx = 0, ecx = 0, edx = 0;
#if defined(_MSC_VER)
    int info[4]{};
    __cpuid(info, 0);
    int maxLeaf = info[0];
    if (maxLeaf >= 1) {
        __cpuid(info, 1);
        ecx = static_cast<unsigned>(info[2]);
        edx = static_cast<unsigned>(info[3]);
        f.sse2 = (edx & (1u << 26)) != 0;
        f.ssse3 = (ecx & (1u << 9)) != 0;
        f.sse41 = (ecx & (1u << 19)) != 0;
    }
    if (maxLeaf >= 7) {
        __cpuidex(info, 7, 0);
        ebx = static_cast<unsigned>(info[1]);
        f.avx2 = (ebx & (1u << 5)) != 0;
        f.avx512f = (ebx & (1u << 16)) != 0;
    }
#else
    unsigned eax = 0;
    unsigned maxLeaf = __get_cpuid_max(0, nullptr);
    if (maxLeaf >= 1 && __get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
        f.sse2 = (edx & (1u << 26)) != 0;
        f.ssse3 = (ecx & (1u << 9)) != 0;
        f.sse41 = (ecx & (1u << 19)) != 0;
    }
    if (maxLeaf >= 7 && __get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) {
        f.avx2 = (ebx & (1u << 5)) != 0;
        f.avx512f = (ebx & (1u << 16)) != 0;
    }
#endif
#endif
    return f;
}

double nowSeconds() {
    using clock = std::chrono::steady_clock;
    static const auto t0 = clock::now();
    return std::chrono::duration<double>(clock::now() - t0).count();
}

MemoryInfo processMemory() {
    MemoryInfo info{};
#if defined(__APPLE__)
    mach_task_basic_info_data_t taskInfo{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO,
                  reinterpret_cast<task_info_t>(&taskInfo), &count) == KERN_SUCCESS) {
        info.currentBytes = static_cast<size_t>(taskInfo.resident_size);
        info.peakBytes = static_cast<size_t>(taskInfo.resident_size_max);
    }
    rusage ru{};
    if (getrusage(RUSAGE_SELF, &ru) == 0) {
        size_t ruPeak = static_cast<size_t>(ru.ru_maxrss);  // bytes on macOS
        if (ruPeak > info.peakBytes) info.peakBytes = ruPeak;
    }
#elif defined(__linux__)
    std::ifstream f("/proc/self/status");
    std::string line;
    while (std::getline(f, line)) {
        if (line.rfind("VmRSS:", 0) == 0) {
            info.currentBytes = std::strtoull(line.c_str() + 6, nullptr, 10) * 1024u;
        } else if (line.rfind("VmHWM:", 0) == 0) {
            info.peakBytes = std::strtoull(line.c_str() + 6, nullptr, 10) * 1024u;
        }
    }
    if (info.peakBytes == 0) {
        rusage ru{};
        if (getrusage(RUSAGE_SELF, &ru) == 0) {
            info.peakBytes = static_cast<size_t>(ru.ru_maxrss) * 1024u;  // KiB on Linux
        }
    }
#elif defined(_WIN32)
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        info.currentBytes = static_cast<size_t>(pmc.WorkingSetSize);
        info.peakBytes = static_cast<size_t>(pmc.PeakWorkingSetSize);
    }
#endif
    return info;
}

// ---------------------------------------------------------------- ThreadPool

namespace {
thread_local const void* g_currentPool = nullptr;
thread_local uint32_t g_currentWorker = 0;
}  // namespace

struct ThreadPool::Impl {
    std::mutex mu;
    std::condition_variable cvWork;
    std::condition_variable cvDone;
    std::vector<std::thread> workers;

    // Active job state (serialized across callers with jobMu so nested calls run inline).
    std::mutex jobMu;
    bool stop = false;
    uint64_t generation = 0;
    uint32_t activeWorkers = 0;
    uint64_t totalCount = 0;
    uint64_t grain = 1;
    std::atomic<uint64_t> nextIndex{0};
    const std::function<void(uint64_t, uint64_t)>* rangeFn = nullptr;
    std::mutex errMu;
    std::exception_ptr firstErr = nullptr;

    void runChunks() {
        for (;;) {
            uint64_t begin = nextIndex.fetch_add(grain, std::memory_order_relaxed);
            if (begin >= totalCount) break;
            uint64_t end = std::min(begin + grain, totalCount);
            try {
                (*rangeFn)(begin, end);
            } catch (...) {
                std::lock_guard<std::mutex> lk(errMu);
                if (!firstErr) firstErr = std::current_exception();
            }
        }
    }
};

ThreadPool::ThreadPool(uint32_t threads) : impl_(std::make_unique<Impl>()) {
    threads_ = threads > 0 ? threads : hardwareThreads();
    if (threads_ == 0) threads_ = 1;

    // Spawn threads_ - 1 background workers; the calling thread acts as worker 0.
    impl_->workers.reserve(threads_ > 1 ? threads_ - 1 : 0);
    for (uint32_t i = 1; i < threads_; ++i) {
        impl_->workers.emplace_back([this, i]() {
            g_currentPool = this;
            g_currentWorker = i;
            uint64_t seenGen = 0;
            for (;;) {
                {
                    std::unique_lock<std::mutex> lk(impl_->mu);
                    impl_->cvWork.wait(lk, [&]() {
                        return impl_->stop || impl_->generation != seenGen;
                    });
                    if (impl_->stop) return;
                    seenGen = impl_->generation;
                }
                impl_->runChunks();
                {
                    std::lock_guard<std::mutex> lk(impl_->mu);
                    if (--impl_->activeWorkers == 0) {
                        impl_->cvDone.notify_one();
                    }
                }
            }
        });
    }
}

ThreadPool::~ThreadPool() {
    if (!impl_) return;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        impl_->stop = true;
    }
    impl_->cvWork.notify_all();
    for (auto& t : impl_->workers) {
        if (t.joinable()) t.join();
    }
}

uint32_t ThreadPool::workerIndex() const {
    if (g_currentPool == this) return g_currentWorker;
    return threads_;
}

void ThreadPool::parallelFor(uint64_t count, uint64_t grain,
                             const std::function<void(uint64_t, uint64_t)>& fn) {
    if (count == 0) return;
    if (grain == 0) grain = 1;
    // Inline when single-threaded, small, or nested inside an existing pool job.
    if (threads_ <= 1 || count <= grain || g_currentPool == this) {
        fn(0, count);
        return;
    }

    std::lock_guard<std::mutex> jobLk(impl_->jobMu);
    impl_->totalCount = count;
    impl_->grain = grain;
    impl_->nextIndex.store(0, std::memory_order_relaxed);
    impl_->rangeFn = &fn;
    impl_->firstErr = nullptr;

    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        impl_->activeWorkers = static_cast<uint32_t>(impl_->workers.size());
        ++impl_->generation;
    }
    impl_->cvWork.notify_all();

    // Caller participates as worker 0.
    const void* prevPool = g_currentPool;
    uint32_t prevWorker = g_currentWorker;
    g_currentPool = this;
    g_currentWorker = 0;
    impl_->runChunks();
    g_currentPool = prevPool;
    g_currentWorker = prevWorker;

    {
        std::unique_lock<std::mutex> lk(impl_->mu);
        impl_->cvDone.wait(lk, [&]() { return impl_->activeWorkers == 0; });
    }
    impl_->rangeFn = nullptr;
    if (impl_->firstErr) {
        std::exception_ptr e = impl_->firstErr;
        impl_->firstErr = nullptr;
        std::rethrow_exception(e);
    }
}

void ThreadPool::parallelRegions(uint32_t regions, const std::function<void(uint32_t)>& fn) {
    parallelFor(regions, 1, [&](uint64_t b, uint64_t e) {
        for (uint64_t i = b; i < e; ++i) fn(static_cast<uint32_t>(i));
    });
}

}  // namespace optima::platform
