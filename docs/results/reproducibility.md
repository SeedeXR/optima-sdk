# Reproducibility Report: byte-identical outputs across compilers, standard libraries and operating systems

Same input, same options, same bytes: every file `optima` writes is now identical under four
toolchains on two operating systems. This report records what differed before, why, which change
removed which difference, what the changes cost, and how to re-run everything. All evidence files
are in [`reproducibility/`](reproducibility/) next to this report.

## 1. Result

| Build | macOS 27.2.1 | Debian 12 (container) | Debian 12 | Debian 12 |
|---|---|---|---|---|
| Compiler | Apple clang 21.0.0 | GCC 12.2.0 | Clang 14.0.6 | Clang 14.0.6 |
| C++ library | libc++ | libstdc++ | libstdc++ | libc++ |
| C library | Apple libm | glibc 2.36 | glibc 2.36 | glibc 2.36 |

28 outputs (14 stages on each of two generated 16,128-triangle meshes): simplify to OBJ, glTF,
with symmetry, with a deviation limit; atlas regenerated, preserved, and on a simplified mesh; a
3-level LOD chain; voxel remesh; normal and ambient-occlusion bakes; repair.

| Tree | Outputs identical under all four builds | Pairs that differ: macOS/GCC | macOS/Clang | Clang libstdc++/libc++ | GCC/Clang |
|---|---:|---:|---:|---:|---:|
| Before ([matrix 1](reproducibility/matrix_1_before.txt)) | **2 of 28** | 26 | 26 | 24 | 8 |
| Order fixes ([matrix 2](reproducibility/matrix_2_order_fixes.txt)) | 3 of 28 | 25 | 20 | **0** | 9 |
| + no FP contraction ([matrix 3](reproducibility/matrix_3_contraction_off.txt)) | 8 of 28 | 20 | 20 | 0 | **0** |
| + libm-free math, atlas projection fix ([matrix 4](reproducibility/matrix_4_final.txt)) | **28 of 28** | **0** | **0** | **0** | **0** |

The same 28 outputs are also identical between the Lean-linked and the native-only build and
between the two queue backends, and the simplification of a 1,046,528-triangle mesh gives the
same sha256 under every allocator tried on two operating systems: the system allocators of
macOS and Linux, the measurement arena with and without releases, tcmalloc and jemalloc
([`ab/README.md`](ab/README.md)).

**Update, 2026-12-17.** x86_64 was tested for the first time and showed a fourth cause: the remesher
created vertices inside function arguments, whose evaluation order C++ leaves open and GCC reverses on
x86_64. With that fixed, all 28 outputs are identical under six builds: the four above and GCC 12 and
Clang 14 on x86_64 ([matrix 5](reproducibility/matrix_5_release.txt)). The bytes themselves differ from
matrix 4 wherever OBJ texture coordinates or normal maps are involved (`../verification.md`, section 0.1). Version 0.2.0
gives 28 of 28 again ([matrix 6](reproducibility/matrix_6_0.2.0.txt)).

## 2. Method

`docs/results/scripts/reproducibility.sh` builds the native library on the host (macOS here),
then in a `debian:bookworm-slim` container with GCC, Clang and Clang + libc++, runs
`repro_stages.sh` on every mesh under each build and compares the sha256 of every output file.
The meshes come from `make_test_mesh.py` (a smooth and a bumpy sphere, with UVs). Each arm below
is one run of the script; `EXTRA_CXXFLAGS` adds one compiler flag to every toolchain at a time.

## 3. Three independent causes

### 3.1 Iteration order and sort ties (depends on the C++ standard library)

| Site | Before | After |
|---|---|---|
| `atlas.cpp`, chart adjacency | edge table built, then iterated as an `std::unordered_map` | each triangle looks up its three edges in triangle and corner order |
| `atlas.cpp`, chart order | `std::sort` comparator with equal keys unresolved | strict total order: max side, then area, then chart index |
| `simplify.cpp`, boundary planes and edge registration | `for (const auto& [ek, inc] : edgeToTris)`: quadric accumulation order, edge numbering and heap insertion order followed the hash order | edge keys recorded in first-insertion order (`edgeOrder`) and visited in that order |
| `mesh.cpp`, orientation repair | adjacency built by iterating a hash map | same `edgeOrder` scheme |
| `spatial.cpp`, BVH median split | `std::nth_element` on the centroid alone | total order (centroid, then triangle index); `closestPoint` and `raycast` resolve exact ties by the lowest triangle index |

`std::nth_element` only guarantees a partition with respect to the comparator; with equal keys,
which tied triangle lands on which side is decided by the library's algorithm. A sphere mesh ties
by the hundred (every triangle of a ring has the same centroid along the split axis), so the tree,
and with it the traversal order of every query, followed the library.

Effect: the 24 outputs that differed between Clang + libstdc++ and Clang + libc++ became
identical; macOS and Linux Clang went from 26 to 20 differing outputs (matrix 2).

### 3.2 Floating-point contraction (depends on the compiler)

A fused multiply-add rounds once where separate operations round twice, and which pairs a compiler
fuses is its own decision. Adding `-ffp-contract=off` to every toolchain made GCC, Clang and
Clang + libc++ agree on all 28 outputs, and macOS agree with them on the atlas and the two bakes
(matrix 3). The library is therefore compiled without contraction by default; `OPTIMA_FP_CONTRACT=ON`
restores it for users who prefer the speed (section 5).

### 3.3 The C library's float functions (depends on the operating system)

The remaining 20 outputs were all downstream of a simplification. A probe over 2^22 float inputs
per function ([`libm_probe.txt`](reproducibility/libm_probe.txt)) showed Apple's libm and glibc
returning different results for every single-precision function tested (`acosf`, `asinf`,
`atanf`, `sinf`, `cosf`, `tanf`, `powf`, `expf`, `logf`) while agreeing in double precision.
The engine used `std::acos` for angle-weighted normals, `std::cos` for the hard-angle threshold,
`std::cos`/`std::sin` for ambient-occlusion rays and `std::pow` for sRGB conversion.

`optima/fpmath` (`include/optima/fpmath.h`, `src/fpmath.cpp`) replaces these calls with
evaluations that use IEEE-754 double arithmetic only: Taylor series with exact rational
coefficients, range reductions whose products are exact, and `sqrt`. Every compiler and platform
performs the same operations in the same order and returns the same bits. It is used only on the
output path; `std::sqrt`, `std::floor` and the other exactly specified functions are unchanged.

Accuracy, against the C library's double-precision functions
([`fpmath_exhaustive.txt`](reproducibility/fpmath_exhaustive.txt), program
[`fpmath_verify.cpp`](reproducibility/fpmath_verify.cpp)), on all four builds:

| Function | Inputs | Largest deviation from the C library | Identical bits on all four builds |
|---|---|---:|---|
| `acos` | all 2,130,706,434 floats in [-1, 1] | 0 results differ | yes |
| `sin`, `cos` | all 2,464,696,320 floats with abs(x) < 1e6 | 0 results differ | yes |
| `log` | every positive float | half a float ulp | yes |
| `exp` | floats in [-90, 90] whose result fits a float | half a subnormal ulp at exp(-90) | yes |
| `pow` | x in (0, 1], y = 2.4f and 1/2.4f | half a float ulp (subnormal quantisation near 0 for y = 2.4f) | yes |
| `cbrt` | 120,001 doubles assembled from bit patterns | 6.4e-14 relative | yes |

## 4. A defect found on the way: the atlas projection

With iteration deterministic, one chart of the simplified bumpy mesh measured a stretch of 11.7
and the Blender test asset's atlas 3.9. Cause: chart growth accepts a face when it lies inside a
49-degree cone around a running mean of face normals, then ejected only faces more than 75 degrees
from that mean, although each chart is projected along a different normal (the area-weighted mean
of the faces it keeps). A face could therefore be projected from almost perpendicular to its
chart.

Now the kept faces are tested against exactly the normal they are projected along, at the cone
angle, repeating the test while the normal moves. Every projected face is foreshortened by at
most the cone angle, which bounds its stretch; `maxStretch` now means what it says. The loop
over seeds could also leave a face without UVs (one ejected from a chart whose seed has a lower
index than its own was never revisited); a final pass now gives every triangle a chart, and
`AtlasResult::mappedTriangles` reports it.

| Atlas (regenerated) | Before this work | Deterministic order, old ejection | Final |
|---|---|---|---|
| Generated sphere, input | 141-145 charts, fill 0.52-0.54, max stretch 1.09-1.17 | 141 charts, fill 0.500, max stretch 1.06 | **158 charts, fill 0.538, max stretch 0.28** |
| Generated bumpy sphere, input | 149-151 charts, fill 0.48, max stretch 0.85 | 147 charts, fill 0.481, max stretch 0.85 | **158 charts, fill 0.510, max stretch 0.30** |
| Generated sphere, simplified 4:1 | 26-28 charts, fill 0.52, max stretch 0.82-0.90 | 25 charts, fill 0.555, max stretch 0.61 | **40 charts, fill 0.566, max stretch 0.28** |
| Generated bumpy sphere, simplified 4:1 | 35-45 charts, fill 0.49, max stretch 0.62-0.69 | 39 charts, fill 0.491, max stretch **11.67** | **36 charts, fill 0.445, max stretch 0.31** |
| Blender test asset, LOD 1 | 78 charts, fill 0.434, max stretch 1.97 | 85 charts, fill 0.407, max stretch 3.92 | **104 charts, fill 0.382, max stretch 0.28** |

The "before" column spans the four toolchains. Worst-case stretch fell from as high as 11.7 to
0.28-0.31 everywhere; fill rose on the input meshes and fell by up to 0.05 on the simplified ones.

## 5. Cost

Reproducible floating point costs fused multiply-adds. Measured on the final tree with two builds
that differ only in `OPTIMA_FP_CONTRACT`, alternated six times each
([`contraction_cost_macos.txt`](reproducibility/contraction_cost_macos.txt)), minimum of 7
repetitions per run, macOS, Apple M4:

| Workload | FMA allowed | No FMA (default) | Cost |
|---|---:|---:|---:|
| Simplify 10,224 -> 2,556 triangles | 0.0108 s | 0.0113 s | +4.6% |
| Simplify 50,880 -> 12,720 triangles | 0.0609 s | 0.0627 s | +3.0% |
| Voxel remesh, 38^3 grid | 0.0164 s | 0.0166 s | +1.2% |
| AO bake, 32 rays | 0.0346 s | 0.0367 s | +6.1% |
| BVH build, 50,880 triangles | 0.0028 s | 0.0026 s | -7.1% |
| 50,000 closest-point queries | 0.1712 s | 0.1700 s | -0.7% |
| Atlas, normal map | 0.0002 s, 0.0020 s | unchanged | 0% |

An earlier measurement on an intermediate tree gave +1.8% and +2.6% for the two simplifications
and +8.6% for the AO bake; the mapping image moved by one 0.1 ms timer tick in both sessions. The
price is 2-5% on simplification and 6-9% on the AO bake; queries, building and charting are
unaffected.

## 6. Regression protection

| Test | Property |
|---|---|
| `spatial.bvh_layout_is_independent_of_thread_count` | The tree is a function of the mesh: a sequential build and parallel builds with 2, 3, 5, 9, 16 and 64 tasks have the same leaf layout on a mesh with 96 tied triangles per split key |
| `spatial.exact_ties_resolve_to_the_lowest_triangle_index` | `closestPoint` and `raycast` return the lowest-index triangle among exactly equidistant hits |
| `fpmath.acos_matches_the_c_library_and_is_monotonic` | Within half a float ulp of `acos(double)` over 2^21 points; exact at -1, 0, 1; never increasing |
| `fpmath.sin_and_cos_match_the_c_library` | Within half a float ulp on 2^20 sampled arguments up to 1e6, including near multiples of pi/2 |
| `fpmath.exp_log_pow_and_cbrt_match_the_c_library` | Identities, special values, overflow, subnormals down to the smallest |
| `fpmath.results_are_fixed_bit_patterns` | FNV-1a hashes of 2^20 results per function equal hard-coded values; skipped when `OPTIMA_FP_CONTRACT=ON` |
| `pipeline.atlas_regenerate_bounds_stretch_and_covers_every_triangle` | Every triangle is charted, stretch below 0.5 on four meshes, and a tighter `maxStretch` never gives fewer charts or more stretch. Fails with the old ejection rule (stretch 0.67) |

## 7. Not covered

- **The 28-output matrix on Windows.** MSVC 19.44 and MinGW-w64 reproduce the hashes recorded in the `cli`
  test (simplify, remesh, atlas, normal and AO bakes, LODs, pipeline), but the full matrix was not run.
- **Compilers other than the four above**, and builds with `OPTIMA_FP_CONTRACT=ON`, which are
  not reproducible by design.
- **Arguments of abs(x) >= 2^20 to `fp::sin`/`fp::cos`** fall back to the C library; the engine
  never passes such arguments (AO azimuths stay below 2.4 times the ray count).
- **Library consumers** must compile without contraction too; the option is exported to targets
  that link `optima`, and header-inline arithmetic in a consumer compiled with contraction will
  differ from the CLI.
- **Float text formatting and parsing** (`printf`/`strtof`) were identical between macOS and
  glibc here but were not audited separately.
