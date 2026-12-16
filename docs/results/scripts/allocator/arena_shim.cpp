// arena_shim.cpp — measurement-only allocator for allocator_headroom.sh.
//
// The usual shape of an arena allocator: 16-byte size classes up to 1 KiB carved from 128 KiB
// chunks, a lock-free free list per thread, and one mutex-protected shared list for blocks freed
// by a thread other than the one that carved the chunk. Blocks above 1 KiB get a private mapping
// that is unmapped on free. Memory from the size classes is reused but never returned to the OS.
// It is not a production allocator: it exists to measure how much of a workload's time the
// system allocator is responsible for on a platform. With ARENA_SHIM_NOFREE=1 in the environment
// it releases nothing at all: that is a second design point (no release, no reuse of blocks), not
// a lower bound on what an arena can cost.
//
// Built as a shared library and loaded into an otherwise unchanged executable (LD_PRELOAD on
// Linux, DYLD_INSERT_LIBRARIES on macOS), so that every image in the process allocates and frees
// through the same functions. Redefining operator new only in the executable is not enough on
// macOS: the system C++ library is a dylib whose own code frees through its own operator delete.
// Output must be byte-identical to the run without the library; the script checks that.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <pthread.h>
#include <sys/mman.h>


namespace {

constexpr size_t kAlign = 16;
constexpr size_t kClasses = 64;                 // size classes: 16, 32, ... 1024 bytes
constexpr size_t kChunk = size_t(1) << 17;      // 128 KiB, the alignment unit
constexpr size_t kBatch = 32;                   // blocks moved to/from the shared lists
constexpr size_t kHeader = 64;                  // bytes reserved in front of every block

struct Chunk {
    uint32_t cls;      // 1..64: size class; 0: one large block in a private mapping
    uint32_t pad;
    uint64_t owner;    // token of the thread that carved the chunk
    void* raw;         // mapping base
    size_t span;       // mapping size
};
static_assert(sizeof(Chunk) <= kHeader, "the chunk header must fit in front of the first block");

struct Cache {
    void* list[kClasses + 1];
    char* carve[kClasses + 1];
    char* end[kClasses + 1];
    uint64_t token;          // this thread's token (Chunk::owner), assigned on first use
    uint64_t allocs, bytes;  // this thread's requests, reported at exit
};

std::atomic<uint64_t> nextToken{1};

/// The calling thread's cache. On Linux a thread_local is reached through the thread register.
/// On macOS every access to a thread_local is a call into the dynamic loader (`_tlv_get_addr`),
/// which took 5% of the samples of a first version of this arena; there, the first thread to
/// allocate works on a plain global cache and recognises itself with pthread_self(), and every
/// other thread (the workers of the parallel BVH build) keeps a thread_local.
#if defined(__APPLE__)
Cache mainCache;
std::atomic<pthread_t> mainOwner{nullptr};

Cache& cacheOf() {
    const pthread_t self = pthread_self();
    if (mainOwner.load(std::memory_order_acquire) == self) return mainCache;
    pthread_t expected = nullptr;
    if (mainOwner.compare_exchange_strong(expected, self)) return mainCache;
    thread_local Cache cache{};
    return cache;
}
#else
Cache& cacheOf() {
    thread_local Cache cache{};
    return cache;
}
#endif

uint64_t tokenOf(Cache& c) {
    if (c.token == 0) c.token = nextToken.fetch_add(1);
    return c.token;
}

std::mutex mu;
void* shared[kClasses + 1];

std::atomic<uint64_t> statChunks{0};
std::atomic<uint64_t> statLarge{0};

/// ARENA_SHIM_NOFREE=1: nothing is ever released, so allocation is bump-pointer only and memory
/// grows with the total allocation volume. The variant measures what giving up the reuse of
/// blocks costs or saves on a platform, and the memory it needs.
bool noFree() {
    static const bool v = getenv("ARENA_SHIM_NOFREE") != nullptr;
    return v;
}

Chunk* chunkOf(void* p) { return reinterpret_cast<Chunk*>(reinterpret_cast<uintptr_t>(p) & ~(kChunk - 1)); }

/// Maps `span` bytes and returns the first 128 KiB-aligned address inside, with its header.
/// `span` must be at least 2 * kChunk, so that a full chunk fits after the aligned address
/// whatever the alignment of the mapping itself.
void* mapAligned(size_t span, Chunk*& header) {
    char* raw = static_cast<char*>(mmap(nullptr, span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (raw == MAP_FAILED) return nullptr;
    auto* base = reinterpret_cast<char*>((reinterpret_cast<uintptr_t>(raw) + kChunk - 1) & ~(kChunk - 1));
    header = reinterpret_cast<Chunk*>(base);
    header->raw = raw;
    header->span = span;
    return base;
}

void newChunk(uint32_t cls, Cache& c) {
    Chunk* ch = nullptr;
    if (!mapAligned(2 * kChunk, ch)) throw std::bad_alloc();
    ch->cls = cls;
    ch->owner = tokenOf(c);
    c.carve[cls] = reinterpret_cast<char*>(ch) + kHeader;
    c.end[cls] = reinterpret_cast<char*>(ch) + kChunk;
    statChunks.fetch_add(1, std::memory_order_relaxed);
}

void* allocate(size_t n) {
    if (n == 0) n = 1;
    Cache& c = cacheOf();
    ++c.allocs;
    c.bytes += n;
    if (n > kClasses * kAlign) {  // large: own mapping, header in front of the user block
        Chunk* ch = nullptr;
        if (!mapAligned(2 * kChunk + ((n + kHeader + kChunk - 1) & ~(kChunk - 1)), ch)) throw std::bad_alloc();
        ch->cls = 0;
        ch->owner = tokenOf(c);
        statLarge.fetch_add(1, std::memory_order_relaxed);
        return reinterpret_cast<char*>(ch) + kHeader;
    }
    const uint32_t cls = uint32_t((n + kAlign - 1) / kAlign);
    if (c.list[cls]) {
        void* p = c.list[cls];
        c.list[cls] = *reinterpret_cast<void**>(p);
        return p;
    }
    if (c.carve[cls] && c.carve[cls] + n <= c.end[cls]) {
        void* p = c.carve[cls];
        c.carve[cls] += size_t(cls) * kAlign;
        return p;
    }
    {
        std::lock_guard<std::mutex> lk(mu);
        void* p = shared[cls];
        if (p) {  // move up to kBatch blocks to the local list, leave the rest shared
            void* last = p;
            size_t taken = 1;
            while (taken < kBatch && *reinterpret_cast<void**>(last)) {
                last = *reinterpret_cast<void**>(last);
                ++taken;
            }
            shared[cls] = *reinterpret_cast<void**>(last);
            *reinterpret_cast<void**>(last) = nullptr;
            c.list[cls] = *reinterpret_cast<void**>(p);
            return p;
        }
    }
    newChunk(cls, c);
    void* p = c.carve[cls];
    c.carve[cls] += size_t(cls) * kAlign;
    return p;
}

void release(void* p) noexcept {
    if (!p || noFree()) return;
    Chunk* ch = chunkOf(p);
    if (ch->cls == 0) {  // large: give the mapping back
        munmap(ch->raw, ch->span);
        return;
    }
    // Blocks carved by this thread are pushed on its own list; anything else (freed by a thread
    // other than the one that carved the chunk) goes through the shared list.
    const uint32_t cls = ch->cls;
    Cache& c = cacheOf();
    if (ch->owner == tokenOf(c)) {
        *reinterpret_cast<void**>(p) = c.list[cls];
        c.list[cls] = p;
        return;
    }
    std::lock_guard<std::mutex> lk(mu);
    *reinterpret_cast<void**>(p) = shared[cls];
    shared[cls] = p;
}

void* allocNoexcept(size_t n) noexcept {
    try {
        return allocate(n);
    } catch (...) {
        return nullptr;
    }
}

/// With ARENA_SHIM_REPORT=1, proves at exit that the library was in use and reports its traffic
/// (the request counts are those of the thread that exits last; the simplifier allocates on one
/// thread).
__attribute__((destructor)) void report() {
    if (getenv("ARENA_SHIM_REPORT") != nullptr) {
        Cache& c = cacheOf();
        std::fprintf(stderr, "arena: %llu chunks carved, %llu large blocks mapped, %llu requests for %llu bytes%s\n",
                     (unsigned long long)statChunks.load(), (unsigned long long)statLarge.load(),
                     (unsigned long long)c.allocs, (unsigned long long)c.bytes, noFree() ? ", nothing released" : "");
    }
}

}  // namespace

extern "C" {
void* arena_new(size_t n) { return allocate(n); }
void* arena_new_array(size_t n) { return allocate(n); }
void* arena_new_nothrow(size_t n) noexcept { return allocNoexcept(n); }
void* arena_new_array_nothrow(size_t n) noexcept { return allocNoexcept(n); }
void arena_delete(void* p) noexcept { release(p); }
void arena_delete_array(void* p) noexcept { release(p); }
void arena_delete_sized(void* p, size_t) noexcept { release(p); }
void arena_delete_array_sized(void* p, size_t) noexcept { release(p); }
void arena_delete_nothrow(void* p) noexcept { release(p); }
void arena_delete_array_nothrow(void* p) noexcept { release(p); }
}

#if defined(__APPLE__)
// The system C++ library is a dylib; interposing replaces every image's reference to these
// symbols, so allocations and deallocations meet in one place whichever library makes them.
// The macro is the one from dyld's private header mach-o/dyld_interposing.h.
#define DYLD_INTERPOSE(_replacement, _replacee)                                                          \
    __attribute__((used)) static struct { const void* replacement; const void* replacee; }              \
        _interpose_##_replacee __attribute__((section("__DATA,__interpose"))) = {                        \
            (const void*)(unsigned long)&_replacement, (const void*)(unsigned long)&_replacee};

extern "C" {  // libc++abi's operator new / operator delete, by their mangled names
void* _Znwm(size_t);
void* _Znam(size_t);
void* _ZnwmRKSt9nothrow_t(size_t);
void* _ZnamRKSt9nothrow_t(size_t);
void _ZdlPv(void*);
void _ZdaPv(void*);
void _ZdlPvm(size_t);
void _ZdaPvm(size_t);
void _ZdlPvRKSt9nothrow_t(void*);
void _ZdaPvRKSt9nothrow_t(void*);
}
DYLD_INTERPOSE(arena_new, _Znwm)
DYLD_INTERPOSE(arena_new_array, _Znam)
DYLD_INTERPOSE(arena_new_nothrow, _ZnwmRKSt9nothrow_t)
DYLD_INTERPOSE(arena_new_array_nothrow, _ZnamRKSt9nothrow_t)
DYLD_INTERPOSE(arena_delete, _ZdlPv)
DYLD_INTERPOSE(arena_delete_array, _ZdaPv)
DYLD_INTERPOSE(arena_delete_sized, _ZdlPvm)
DYLD_INTERPOSE(arena_delete_array_sized, _ZdaPvm)
DYLD_INTERPOSE(arena_delete_nothrow, _ZdlPvRKSt9nothrow_t)
DYLD_INTERPOSE(arena_delete_array_nothrow, _ZdaPvRKSt9nothrow_t)
#else
void* operator new(size_t n) { return allocate(n); }
void* operator new[](size_t n) { return allocate(n); }
void* operator new(size_t n, const std::nothrow_t&) noexcept { return allocNoexcept(n); }
void* operator new[](size_t n, const std::nothrow_t&) noexcept { return allocNoexcept(n); }
void operator delete(void* p) noexcept { release(p); }
void operator delete[](void* p) noexcept { release(p); }
void operator delete(void* p, size_t) noexcept { release(p); }
void operator delete[](void* p, size_t) noexcept { release(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { release(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { release(p); }
#endif
