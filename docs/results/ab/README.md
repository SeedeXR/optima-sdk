# Controlled A/B Logs (Linux aarch64) and Allocator Measurements

## 1. Single-variable experiments (Linux)

Each experiment changes exactly one variable on the same host (Apple M4; Debian 12 container,
kernel 7.0.14-linuxkit, 10 vCPUs, 4 KB pages) and alternates the variants over two rounds.
Every file is the raw output of `optima_bench` (7 repetitions per workload, min / median), and
every build passed the 30-test suite with 0 warnings before it was benchmarked (the
`*_summary.txt` files hold the build and test lines). All three experiments were run on the final
tree (2026-12-16). To repeat one on a host with Docker:
`../scripts/linux_ab.sh <compiler|stdlib|allocator>`.

| Experiment | Variable | Logs | Result (minimum over both rounds) |
|---|---|---|---|
| Compiler | GCC 12.2.0 vs Clang 14.0.6, native build on libstdc++ | `linux_compiler_{gcc,clang}_run{1,2}.txt` | Simplification 50,880 -> 12,720 triangles: **0.0748 s vs 0.0749 s** (equal). Closest-point queries: 0.1717 s vs 0.1801 s (GCC 5% less time). BVH build: 0.0069 s vs 0.0050 s (Clang 28% less time). Ambient occlusion: 0.0442 s vs 0.0374 s (Clang 15% less time). |
| C++ standard library | libstdc++ 12 vs libc++ 14, same Clang 14 build | `linux_stdlib_{stdcxx,libcxx}_run{1,2}.txt` | Within 3% on every workload (simplification 0.0757 s vs 0.0779 s, closest-point queries 0.1807 s vs 0.1802 s, queue 0.0244 s vs 0.0239 s) except the BVH build: 0.0051 s vs **0.0034 s** (libc++ 33% less time). Peak RSS 43.8 MiB vs 46.3 MiB. |
| Allocator | glibc malloc vs jemalloc vs tcmalloc through `LD_PRELOAD`, same GCC binary | `linux_allocator_{glibc,jemalloc,tcmalloc}_run{1,2}.txt` | Simplification 50,880 -> 12,720 triangles: **0.0761 s vs 0.0625 s vs 0.0593 s**. Simplification 10,224 -> 2,556: 0.0126 s vs 0.0115 s vs 0.0108 s. Queue 200k ids: **0.0239 s** vs 0.0291 s vs 0.0279 s. Closest-point queries: within 3%. Peak RSS: 43.8 MiB vs 83.5-89.0 MiB vs 48.8-51.4 MiB. |

The macOS reference numbers (AppleClang 21.0.0, system libc++ and allocator, bare metal) are in
`../bench_macos_m4_arm64_native.txt`: simplification 0.0593 s, queue 0.0187 s.

Notes on reading the logs:

- The allocator preloads were verified separately: `/proc/self/maps` of a preloaded process
  contains 4 mappings from the preloaded library and 0 without it.
- **The outputs are identical in every build.** Each log reports the same simplification counts
  (`output 2556 vs 2556`, `output 12720 vs 12720`), the same BVH query checksum (135469.8), the
  same remesh result (894 triangles) and the same atlas (16 charts, fill 0.51, max stretch 0.26).
  Before the reproducibility work the atlas followed the C++ standard library (11 charts with
  libc++, 12 with libstdc++) and the remesh result differed per toolchain (896 / 912 / 922
  triangles). The byte-level comparison across toolchains is
  [`../reproducibility.md`](../reproducibility.md) (28 of 28 outputs identical).
- The standard-library experiment was run twice on the final tree. The first run overlapped with
  another process on the host (medians far above the minima) and its logs were discarded; the
  stored logs are from the second run.

## 2. Allocator headroom on a one-million-triangle mesh (macOS and Linux)

`../scripts/allocator_headroom.sh` builds one CLI executable and runs it unchanged under
different allocators on a 1,046,528-triangle mesh: six rounds with every variant once per round
and ratio, the variants rotating from round to round. The number is the simplification time the
CLI measures itself (file reading and writing excluded). Logs: `allocator_headroom_{macos,linux}.txt`
(console output) and `allocator_headroom_raw_{macos,linux}.txt` (every sample). The stored run is
the definitive one on the final tree (2026-12-16).

The allocators: the system allocator (libmalloc on macOS, glibc `malloc` on Linux); the
measurement arena of `../scripts/allocator/arena_shim.cpp`, a shared library inserted into the
process (16-byte size classes up to 1 KiB carved from 128 KiB chunks, a free list per thread,
private mappings for larger blocks); the same arena told to release nothing (no free-list work,
but no reuse of warm blocks either); and on Linux tcmalloc and jemalloc through `LD_PRELOAD`.
One simplification makes 32.0 million requests for 2.03 GB on macOS (31.6 million for 1.91 GB on
Linux); with reuse the arena needs 1,997 chunks of 128 KiB for them.

| Variant | macOS, ratio 0.25 | macOS, ratio 0.10 | Linux, ratio 0.25 | Linux, ratio 0.10 |
|---|---:|---:|---:|---:|
| system allocator | 3.488 s | 5.209 s | 4.203 s | 5.636 s |
| arena | **3.173 s (-9.0%)** | **4.925 s (-5.5%)** | **3.266 s (-22.3%)** | **4.591 s (-18.5%)** |
| arena, nothing released | 3.409 s (-2.3%) | 4.813 s (-7.6%) | 3.372 s (-19.8%) | 4.553 s (-19.2%) |
| tcmalloc | | | 3.102 s (-26.2%) | 4.392 s (-22.1%) |
| jemalloc | | | 2.955 s (-29.7%) | 4.162 s (-26.1%) |

| Variant | Peak RSS (MiB), one run at ratio 0.10, macOS / Linux | Minor page faults, Linux |
|---|---:|---:|
| system allocator | 858 / 727 | 85,035 |
| arena | 671 / 702 | 89,602 |
| arena, nothing released | 1,220 / 1,827 | 253,072 |
| tcmalloc | / 735 | 39,335 |
| jemalloc | / 727 | 6,594 |

Every variant wrote the same bytes (sha256 `de0f14cd911c2066...`).

How to read it:

- **Linux: the allocator is worth a fifth to a quarter of the simplification time.** Three runs
  with the recycling arena gave -19% to -25% at ratio 0.25 and -13% to -22% at ratio 0.10;
  jemalloc and tcmalloc did as well or better in every run. Part of glibc's cost is visible in
  the page-fault column: the system allocator takes 85,000 minor faults where jemalloc takes
  6,600.
- **macOS: a real but much smaller effect.** The arena gains 5.5-9.0%. The profiles explain
  both platforms (`allocator_profile_macos.txt`: the same simplification sampled every
  millisecond): allocator code is 15.0% of the samples under the system allocator and 8.2% under
  the arena. On macOS the system allocator's *free* paths are the larger half (9.1% of samples
  against 5.9% for allocation), and the arena's cheaper release (1.7%) is partly paid back by its
  dearer allocation path (5.8%).
- **A thread-local cache is the wrong shape on macOS.** A first version of the arena kept its
  per-thread cache in a `thread_local` variable. On macOS every access to a `thread_local` is a
  call into the dynamic loader (`_tlv_get_addr`), which took 5.0% of the samples of that run
  (`allocator_profile_macos_thread_local.txt`) and held the gain to -1% to -5% in two runs
  (3.527 -> 3.359 s and 3.447 -> 3.413 s at ratio 0.25). The shipped arena lets the first thread
  work on a plain global cache and identify itself with `pthread_self()` (0.6% of the samples).
- **Never releasing is not a shortcut.** It is no better than recycling freed blocks on either
  platform, and it costs 1.4-1.8 times the memory of the other two variants on macOS and
  2.5-2.6 times on Linux, plus about three times the page faults: fresh pages and cold blocks
  cost more than a free-list push saves.
- **Run-to-run variation.** The host was on battery and in interactive use during these runs;
  the medians in the logs are up to 22% above the minima on macOS and 8% on Linux. The system
  allocator's minima were stable within 4% between the runs of this session; the recycling
  arena's minimum on Linux moved between 3.07 s and 3.34 s (ratio 0.25) in three runs, which is
  the spread quoted above.

## Outcome (2026-12-17): flat tables instead of an arena

The allocations came from three hash containers and from small sets made anew at every collapse. With one
open-addressing table type (`src/flat_map.h`) and marks per vertex instead of sets, most of them are gone, and with them
more time than the arena saved. Same mesh (1,046,528 triangles), same output bytes, minimum of 4 runs on macOS and 5 on
Linux (Debian 12, arm64, GCC 12); both machines were in use.

| | Requests for memory | macOS time | macOS peak | Linux time | Linux peak |
|---|---:|---:|---:|---:|---:|
| ratio 0.25, before | 21.0 M | 4.21 s | 732 MiB | 4.49 s | 726 MiB |
| ratio 0.25, flat tables | 5.2 M | 2.73 s (-35%) | 756 MiB | 2.32 s (-48%) | 622 MiB |
| ratio 0.10, before | 22.5 M | 5.75 s | 746 MiB | 5.70 s | 725 MiB |
| ratio 0.10, flat tables | 4.9 M | 4.14 s (-28%) | 683 MiB | 3.15 s (-45%) | 621 MiB |

Huge pages: with them switched off for the process (`PR_SET_THP_DISABLE`), the same run takes 4% longer by minimum and 10% by
median. Where a distribution does not use them by default, `GLIBC_TUNABLES=glibc.malloc.hugetlb=1` does it without
any code here. Mapping input files: reading 90 MB takes 0.026 s of the 0.93 s that loading takes.
