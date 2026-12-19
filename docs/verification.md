# Verification Report (`optima` 0.2.0)

This report records every formal proof check, test run, sanitizer pass, cross-platform build,
reproducibility comparison and DCC/game-engine import performed on `optima`. The logs are stored
verbatim in [`results/`](results/), together with the scripts that produce them
([`results/scripts/`](results/scripts/README.md)). Section 6 lists what was **not** verified.

Section 0 is about 0.2.0. The measurements in sections 2 to 5 were made with 0.1.0 on 2026-12-16 and 17, unless they
say otherwise; the logs of 0.2.0 carry its number in their names.

---

## 0. Version 0.2.0

Most outputs differ from 0.1.0: the changes marked **bytes** in the [changelog](../CHANGELOG.md).

| Checked with 0.2.0 | Result |
|---|---|
| `scripts/verify.sh` on macOS arm64: native, package consumer, Lean-linked, ASan + UBSan, TSan | All passed, 0 warnings |
| Reproducibility: 4 toolchains on arm64, GCC and Clang on x86_64 (emulated) | 28 of 28 outputs identical on all six ([matrix 6](results/reproducibility/matrix_6_0.2.0.txt)) |
| Continuous integration: Linux x86_64 and arm64, macOS, Windows | All passed, recorded output hashes included |
| Imports in Blender 5.3, Maya 2027, Unity 6000.4 and Unreal 5.9 | All passed, FBX included |
| FBX, only in builds with the Autodesk SDK | Own tests, also under ASan and UBSan; files written by Blender and Maya agree with the glTF of the same scene. 9,700 damaged files: no crash of ours, one abort inside the SDK that did not come back. Not in CI, which has no SDK; not tested on Windows and Linux |
| Damaged glTF files with materials and images: 1,500 under ASan and UBSan | No crash |
| Output of the glTF writer in the validator of Khronos | No errors |

| Time and memory, 1,046,528 triangles ([log](results/large_mesh_macos_m4.txt)) | 0.1.0 | 0.2.0 |
|---|---:|---:|
| `simplify` to 10% | 5.75 s, 861 MiB | 6.09 s, 633 MiB |
| `lod`, three levels | 11.43 s, 931 MiB | 12.91 s, 710 MiB |
| `atlas` of the 10% mesh | 0.06 s | 0.79 s |
| `bake --ao` | 1.80 s | 2.06 s |
| Engine only: 50,880 to 12,720 triangles, native and verified heap | 59 and 93 ms | 49 and 80 ms |

The simplifier is faster on meshes without textures (the last row) and about 6% slower on this one, which has them: colours,
normals and textures now follow the surface when a vertex moves. `atlas` makes large charts that never overlap. The AO
bake pays about 7% for rays that cannot slip between two triangles.
Both versions ran on battery, with other programs open: differences of a few percent mean nothing.

---

## 0.1 Changes of 2026-12-17 in version 0.1.0 and what was repeated

| Change | Why | Effect on output |
|---|---|---|
| OBJ and PLY texture coordinates are converted between V-up (file) and V-down (engine, glTF) | Textures baked for OBJ were upside down, and converting OBJ to glTF mirrored textures | OBJ and PLY files with UVs, and everything made from them |
| Normal maps have green pointing up by default | They were written for the opposite convention. Measured in Blender against the original mesh, the old map was worse than no map (error 0.046 against 0.043 for GLB, 0.080 against 0.045 for OBJ); the new one is better (0.028 and 0.031) | All normal maps |
| The remesher numbers vertices in a fixed order | It relied on the evaluation order of function arguments, which GCC reverses on x86_64: 84 triangles there, 94 elsewhere | Remeshing with GCC on x86_64 |
| The simplifier checks that a recycled edge id still belongs to the vertex that lists it | It merged vertices that were not neighbours: a closed sphere of 49,728 triangles came back with Euler number -2 at 5%, and a mesh of 1,007,616 stopped at 44,579 instead of 10,076. Now 2, and the target is met. On three assets the largest distance to the original falls by 23 to 45% at 5%; the mean changes by -9 to +10% depending on the ratio | Every simplification, and remesh, LODs and bakes made from one |
| The remesher keeps flat sides on voxel planes, and checks the measured as well as the estimated deviation | 70 of 200 plain boxes came back hollow, and 46 of 200 with a corner cut off. Now none | Remeshing |
| The exact deviation limit is measured both ways | An original vertex could end up 7.5 times further away than `--max-deviation` allowed. Now never above the limit in the test | Simplification with an exact deviation limit |
| Collapses that change nothing go first, by edge length | Flat areas became fans of slivers: 36% of triangles under 5 degrees, and 12 s for 80,000 triangles. Now 0% and 0.1 s; three detailed assets keep their exact output | Meshes with flat areas |
| Decoders check counts, offsets, indices and positions | Mutation fuzzing under ASan and UBSan crashed the PLY reader and made the PNG reader allocate 64 GB | None for valid files |

| Repeated | Result |
|---|---|
| `scripts/verify.sh` on macOS arm64: native, package consumer, Lean-linked, ASan + UBSan, TSan | All passed, 0 warnings |
| Proof build and axiom audit | 35 theorems, standard axioms only |
| Reproducibility: 4 toolchains on arm64, and for the first time GCC and Clang on x86_64 (emulated) | 28 of 28 outputs identical on all six ([matrix 5](results/reproducibility/matrix_5_release.txt)) |
| Fuzzing: 36,000 damaged OBJ, PLY, STL, GLB, glTF, PNG, TGA, BMP and JSON files under ASan and UBSan | No crash, no undefined behaviour, no exception |
| Continuous integration (first runs on 2026-12-17): Linux x86_64 and arm64 with GCC 13, macOS 15 with Apple clang 17, Windows with MSVC 19.44 | All tests passed on all four, recorded output hashes included |
| Proof build and axiom audit on Ubuntu 24.04 | 35 theorems, standard axioms only |
| Blender 5.3, Unity 6000.4 and Unreal 5.9 imports, and the helpers in `examples/` | All passed |

The sha256 values in section 3.1 and in `results/identity.txt` belong to the tree of 2026-12-16. The
current ones are in matrix 5, and the test `cli` compares recorded hashes on every platform it runs on.

---

## 1. Formal verification (Lean 4.36.0)

- **Command**: `cd proofs && lake build Optima audit && lake exe audit`
- **Result**: `optima axiom audit passed: 35 theorems verified (only standard axioms).`
- **Axioms used**: Exclusively a subset of `{propext, Classical.choice, Quot.sound}`: zero
  `sorryAx`, zero custom axioms. The audit (`proofs/Audit.lean`) calls `Lean.collectAxioms`
  for every theorem listed below at compile time and fails the build if any theorem depends on
  anything else.
- **Checked on**: macOS arm64. The proof library depends on Mathlib, whose build artifacts
  were available on that machine.

The Lean code is split into two Lake packages: `core/` holds the executable kernel
that is compiled to C and linked into the library and has **no Lean dependencies**;
`proofs/` holds the proofs about it and requires it locally.

| Module | Audited theorems (35 total) |
|---|---|
| `Optima.Core.Heap` / `Optima.Heap.Proofs` (compiled kernel) | `createExport_isHeap`, `sizeExport_eq`, `pushExport_spec`, `popExport_spec`, `IsHeap.root_min`, `siftUpCount_fst`, `siftDownCount_fst`, `pushEntry_eq_count`, `popEntry_eq_count`, `pushEntry_swaps_le` (at most $\lfloor\log_2(n+1)\rfloor$ swaps per push), `popEntry_swaps_le` (at most $\lfloor\log_2(n-1)\rfloor$ swaps per pop) |
| `Optima.Heap.Proofs` (lazy-invalidation policy `Q`) | `popLive_some`, `popLive_none`, `Q.remove_ok`, `Q.remove_live`, `Q.push_ok_live`, `Q.pop_some`, `Q.pop_none` |
| `Optima.Quadric.Proofs` (quadric algebra over $\mathbb{R}$) | `Quad.plane_error`, `Quad.add_error`, `Quad.error_nonneg`, `Quad.error_eq`, `Quad.quad_pos_of_gershgorin`, `Quad.error_ge`, `Quad.eq_of_error_eq` |
| `Optima.Collapse.Proofs` (edge-collapse validity) | `collapseSet_eq`, `collapseMap_injOn_iff`, `collapseSet_card_eq_three_iff`, `collapse_duplicate`, `collapseSet_injOn_of_no_mirror` |
| `Optima.Rounding.Proofs` (rounding in the quadric error, standard model of floating point) | `Approx.add`, `Approx.mul` (forward error tracking), `flError_close` (`Quadric::error` in `double`, in the engine's order of operations, is within $((1+u)^7-1)\,M$ of the exact error, $M$ the formula on absolute values), `gamma7_le` ($\le 8u = 2^{-50}$ for `double`), `flError_lt` (two computed errors further apart than both bounds compare as the exact ones; this covers the simplifier comparing candidate positions for one quadric, up to ties where both clamp to 0, not its later arithmetic on costs) |

### Scope boundaries (trusted computing base)

The proofs stop at the following boundaries, which are covered only by tests, sanitizers,
differential fuzzing, and brute-force oracles:

1. The Lean-to-C compiler and runtime (`lean.h`, `libleanrt.a`, the C compiler) and the C++
   FFI shim (`src/verified.cpp`, about 140 lines).
2. The C++ wrapper `BasicPriorityQueue` (`include/optima/report.h`): `Optima.Core.Q` proves the
   policy on the compiled heap; the concrete `std::vector` bookkeeping is validated against the
   Lean heap and a `std::map` oracle by differential fuzzing.
3. Floating-point rounding: the quadric identities are proved over $\mathbb{R}$. The rounding of
   `Quadric::error` itself is bounded (`Optima.Rounding.Proofs`) in the standard model, where
   each operation is off by at most a relative $u$: that holds for IEEE-754 round-to-nearest
   without underflow into the subnormals or overflow, and the proof takes the order of
   operations from `include/optima/math.h` as written, with contraction off. Building the
   quadrics, the Cholesky solve and the `float` mesh coordinates are not covered.
4. Every geometric and non-heap module: BVH traversal, voxel remeshing, atlas packing, texture
   bakers, and file codecs are C++20 without formal proofs.

---

## 2. Build, test, and sanitizer matrix

The test suite had **30 tests in 8 suites** when the matrix below was recorded. It now has  in 9
suites, plus the end-to-end test of the executable ([`tests/README.md`](../tests/README.md)):

| Suite | Tests |
|---|---|
| `queue` | `basic_push_pop_remove`, `priority_key_total_order`, `differential_lean_vs_native_and_oracle`, `multithreaded_isolated_heaps` |
| `math` | `quadric_plane_error_and_cross_terms`, `quadric_sum_and_unique_minimum`, `closest_point_on_triangle`, `ray_triangle_intersection` |
| `image` | `crc32_and_adler32_vectors`, `zlib_deflate_inflate_roundtrip`, `png_tga_bmp_roundtrip` |
| `io` | `json_parse_and_dump`, `base64_roundtrip`, `obj_ply_stl_gltf_glb_roundtrip` |
| `mesh` | `topology_euler_volume_and_orientation`, `weld_and_seam_split` |
| `spatial` | `bvh_matches_bruteforce_closest_and_raycast`, `parallel_bvh_build_path_matches_bruteforce`, `for_each_candidate_matches_bruteforce`, `bvh_layout_is_independent_of_thread_count`, `exact_ties_resolve_to_the_lowest_triangle_index` |
| `pipeline` | `simplify_ratio_deviation_locks_and_symmetry`, `remesh_watertight_manifold`, `atlas_mapping_and_bakers`, `atlas_regenerate_bounds_stretch_and_covers_every_triangle`, `lod_chain_and_thread_pool` |
| `fpmath` | `acos_matches_the_c_library_and_is_monotonic`, `sin_and_cos_match_the_c_library`, `exp_log_pow_and_cbrt_match_the_c_library`, `results_are_fixed_bit_patterns` |

| Platform and toolchain | Backend | Sanitizers | Build | Tests | `optima` CLI size |
|---|---|---|---|---:|---:|
| macOS arm64, AppleClang 21.0.0, macOS 27.2.1 | Lean 4.36.0 | none (Release) | 0 warnings | **30/30** | 2,870,248 B (2.74 MiB) |
| macOS arm64, AppleClang 21.0.0 | native | none (Release) | 0 warnings | **30/30** | 517,288 B (0.49 MiB) |
| macOS arm64, AppleClang 21.0.0 | native | ASan + UBSan | 0 warnings | **30/30** | 2,714,264 B (2.59 MiB) |
| macOS arm64, AppleClang 21.0.0 | native | TSan | 0 warnings | **30/30** | 794,424 B (0.76 MiB) |
| Linux aarch64, GCC 12.2.0, Debian 12 container, kernel 7.0.14-linuxkit | native | none (Release) | 0 warnings | **30/30** | 590,920 B |
| Linux aarch64, GCC 12.2.0 | native | ASan + UBSan | 0 warnings | **30/30** | — |
| Linux aarch64, GCC 12.2.0 | Lean 4.36.0 | none (Release) | 0 warnings | **30/30** | 6,221,512 B |
| Windows x86_64, MinGW-w64 GCC 12.2 cross-compiled from Linux | native | none (Release) | 0 warnings | **not executed** (no Windows host) | 1,074,982 B (default) / 3,402,283 B (`-static`) |

Logs: [`results/verify_macos.txt`](results/verify_macos.txt) and
[`results/verify_linux.txt`](results/verify_linux.txt).

Notes on the matrix:

- Every build was a from-scratch configure in a deleted build directory (`Release` = `-O3 -DNDEBUG`;
  sanitizer builds = `RelWithDebInfo`).
- The native configuration also passed the suite on Linux under Clang 14.0.6 with libstdc++
  and with libc++ (the two other toolchains of the reproducibility matrix), each built with
  0 warnings ([`results/ab/`](results/ab/README.md)).
- The Linux Lean-linked build uses the real `core/` package: CMake runs `lake build
  OptimaCore` in `core/` (no Mathlib, no network) and links the result as a symbol-localized
  static bundle that exports exactly 19 symbols. The Lean-linked executables depend only on
  `libstdc++`, `libm`, `libgcc_s`, and `libc`.
- The Windows executable was verified with `file` (`PE32+ executable (console) x86-64`) and
  `objdump`: the default link needs the MinGW runtime DLLs (`libstdc++-6.dll`,
  `libgcc_s_seh-1.dll`, `libwinpthread-1.dll`); the `-static` link needs only `KERNEL32.dll`
  and `msvcrt.dll`.
- Differential testing: `queue.differential_lean_vs_native_and_oracle` runs **40,000 randomized
  push/update/remove/pop operations** in lockstep on the Lean-compiled heap, the native C++
  heap, and a `std::map` oracle, checking live sizes, minimum keys, and the final multiset.
  `queue.multithreaded_isolated_heaps` runs 4 concurrent threads (80,000 pushes plus monotone
  drains) that each initialise the Lean runtime for their own thread.

---

## 3. Output equivalence and reproducibility

### 3.1 Byte identity between backends and builds

Checked on the 15,744-triangle test mesh with `cmp` (byte-for-byte), `--ratio 0.25`
([`results/identity.txt`](results/identity.txt)):

- `--queue default` (Lean-verified heap) and `--queue native` produce **identical** OBJ and
  glTF output.
- The native-only build and the Lean-linked build produce **identical** OBJ and glTF output.
- OBJ: 896,495 bytes, sha256 `f974fca2…bd1b52bc`; glTF binary: 223,568 bytes, sha256
  `8fced24b…59c4b947`.
- The benchmark harness reports the same output triangle counts for both backends in every
  simplification workload (`output 2556 vs 2556` and `output 12720 vs 12720`).
- The 28 outputs of the reproducibility matrix (section 3.2) are identical between the
  Lean-linked and the native-only build.

### 3.2 Byte identity across compilers, standard libraries and operating systems

28 outputs (14 stages on each of two generated 16,128-triangle meshes) are identical under
four toolchains: Apple clang 21 + libc++ on macOS, GCC 12 + libstdc++, Clang 14 + libstdc++ and
Clang 14 + libc++ on Debian 12. Before this work 2 of 28 were identical. Three independent
causes were removed one at a time (iteration order of hash tables and sort ties, floating-point
contraction, the C library's float functions); the measurements, the defect in the atlas
projection that the work uncovered, the cost (2-5% on simplification, 6-9% on the AO bake) and
the limits are documented in [`results/reproducibility.md`](results/reproducibility.md).

### 3.3 Independence from the allocator

The simplification of a 1,046,528-triangle mesh gives the same output under the system
allocators of macOS and Linux, the measurement arena with and without releases, tcmalloc and
jemalloc ([`results/ab/README.md`](results/ab/README.md)).

---

## 4. DCC and game-engine verification

The scripts live in [`examples/dcc/`](../examples/dcc/README.md). `examples/blender_roundtrip.py`
creates the test mesh (a subdivided primitive, triangulated to 15,744 triangles) in Blender,
exports it as glTF and OBJ, runs the Lean-linked `optima` CLI through every stage, and
re-imports the results; the other scripts import the same files into Maya, Unity, and Unreal
Engine headlessly. The verdict lines of the final-tree runs are stored in
[`results/dcc_verdicts.txt`](results/dcc_verdicts.txt).

| Tool | Version | Imported | Result |
|---|---|---|---|
| **Blender** (`--background --python`) | 5.3.0 | 3 LOD meshes, voxel remesh, UV-atlas mesh, 2 PNG maps | Exit code 0. All 5 meshes imported and passed `mesh.validate()` (`lod0` 7,871 tris, `lod1` 3,935, `lod2` 1,574, remesh 1,234 tris / 1,454 verts, atlas mesh 3,935 tris / 3,123 verts). Atlas: 104 charts, fill 0.382, max stretch 0.28, 3,935 of 3,935 triangles mapped. Both PNGs loaded as 512 x 512 x 4. |
| **Maya** (`mayapy`) | 2027 | `suzanne_high.obj`, `suzanne_25.obj` | Exit code 0. High: 7,958 verts / 15,744 tris. Reduced: 2,017 verts / 3,935 tris. Both with bounding box (-1.33..1.33, -0.97..0.94, -0.78..0.82). |
| **Unity** (`-batchmode -nographics`) | 6000.4.8f1 | `suzanne_25.obj`, 2 PNGs | Exit code 0. `mesh_verts=6007 mesh_tris=3935 uvs=6007`, bounds centre (0.00, -0.02, 0.02), extents (1.33, 0.96, 0.80); both textures 512 x 512. |
| **Unreal Engine** (`UnrealEditor-Cmd -run=pythonscript -nullrhi`) | 5.9 | 4 meshes (OBJ and glTF), 2 PNGs | `OPTIMA_UE PASSED 6 assets`. Source meshes of 3,935 / 3,935 / 1,234 / 3,935 triangles; both textures 512 x 512. |

Reading the Unreal numbers: Unreal Engine 5.9 enables Nanite on imported static meshes, so
`get_num_triangles(0)` reports the triangle count of the automatically generated fallback mesh
(3,737 / 2,521 / 1,080 / 1,579) rather than of the source geometry. The editor's Python API did
not expose a source-geometry count in this version; the source counts in the table are the
counts `optima` wrote, as re-read by Blender and by `optima info`.

---

## 5. Benchmarks

Method: `optima_bench` runs every workload **7 times** and reports the minimum and median.
The Lean-linked binary contains both queue backends and alternates them **inside one process**
(same-process A/B), so background load affects both sides alike; the native-only binary serves
as the cross-process reference. Only the minimum is quoted below. Logs:
`results/bench_macos_m4_arm64_{lean,native}.txt` and
`results/bench_linux_debian12_arm64_{lean,native}.txt`.

| | macOS | Linux |
|---|---|---|
| Host | Apple M4 (10 hardware threads: 4P + 6E), 16,384-byte pages | Same host; Debian 12 container under Docker Desktop, 10 vCPUs, 4,096-byte pages |
| Toolchain | AppleClang 21.0.0, `-O3 -DNDEBUG` | GCC 12.2.0, `-O3 -DNDEBUG` |
| Conditions | macOS 27.2.1, on battery, host in interactive use (other applications running) | Same session |

### Same-process A/B: Lean-verified heap versus native heap

| Workload | macOS Lean-verified | macOS native | ratio | Linux Lean-verified | Linux native | ratio |
|---|---:|---:|---:|---:|---:|---:|
| Queue, 50k ids / 125k ops | 0.0144 s (8.66 M ops/s) | 0.0040 s (31.51 M ops/s) | 3.64x | 0.0163 s (7.69 M ops/s) | 0.0051 s (24.37 M ops/s) | 3.17x |
| Queue, 200k ids / 500k ops | 0.0678 s (7.38 M ops/s) | 0.0200 s (25.02 M ops/s) | 3.39x | 0.0789 s (6.34 M ops/s) | 0.0258 s (19.40 M ops/s) | 3.06x |
| Simplify 10,224 -> 2,556 tris (3,834 collapses) | 0.0167 s (229.1k/s) | 0.0110 s (348.5k/s) | 1.52x | 0.0219 s (175.5k/s) | 0.0147 s (261.7k/s) | 1.49x |
| Simplify 50,880 -> 12,720 tris (19,080 collapses) | 0.0942 s (202.6k/s) | 0.0595 s (320.5k/s) | 1.58x | 0.1249 s (152.7k/s) | 0.0803 s (237.5k/s) | 1.56x |
| First-use Lean runtime init | 2.27 ms | 0.00 ms | | 0.69 ms | 0.00 ms | |
| Peak RSS of the benchmark process | 53.0 MiB | 52.7 MiB | | 55.1 MiB | 43.8 MiB | |

Across repeated runs during development, with unchanged heap sources, the queue ratio stayed
between 2.9x and 3.7x, the simplification ratio between 1.49x and 1.61x, and the first-use
initialisation between 0.5 ms and 4.4 ms; only the logs of the final session are stored.

### Native build: workloads that do not use the priority queue

| Workload | macOS | Linux |
|---|---:|---:|
| BVH build, 50,880 triangles | 0.0037 s | 0.0061 s |
| 50,000 closest-point queries | 0.1662 s (301 kQ/s) | 0.1709 s (293 kQ/s) |
| Voxel remesh, 38^3 grid (7,856 -> 894 tris) | 0.0159 s | 0.0186 s |
| UV atlas (16 charts, fill 0.51, max stretch 0.26) | 0.0002 s | 0.0003 s |
| Mapping image 256^2 | 0.0014 s | 0.0018 s |
| Normal map | 0.0020 s | 0.0031 s |
| Ambient occlusion, 32 rays | 0.0356 s | 0.0468 s |
| Thread pool, 40k BVH queries, 1 thread | 0.1170 s | 0.1203 s |
| Thread pool, 40k BVH queries, 2 threads | 0.0613 s (1.91x) | 0.0633 s (1.90x) |
| Thread pool, 40k BVH queries, 4 threads | 0.0309 s (3.79x) | 0.0310 s (3.88x) |
| Thread pool, 40k BVH queries, 10 threads | 0.0183 s (6.39x) | 0.0195 s (6.16x) |

The BVH query checksum (135469.8), the simplification output counts, the remesh output (894
triangles) and the atlas (16 charts) are identical on both platforms. The controlled experiments
that separate compiler, standard library and allocator effects are in
[`results/ab/`](results/ab/README.md).

---

## 6. Not verified

- **Windows outside CI**: the Visual Studio 2022 build passes all tests on the CI runner (Windows Server
  2022), and a MinGW-w64 build passes them under Wine 8. No desktop Windows was used.
- **Sanitizers**: ASan + UBSan ran on macOS and Linux, TSan on macOS and (2026-12-17) Linux, and never with the
  Lean core linked in (the prebuilt Lean runtime is not instrumented).
- **Other toolchains**: everything is pinned to Lean 4.36.0, and no compiler other than
  AppleClang 21, GCC 12.2, Clang 14, and MinGW-w64 GCC 12.2 was tried.
- **`OPTIMA_FP_CONTRACT=ON`**: such builds were benchmarked against the default, but their
  outputs are not reproducible across toolchains by design and were not compared.
- **Elementary functions outside their verified domain**: `fp::sin` and `fp::cos` fall back to
  the C library for abs(x) >= 2^20, which the engine never passes; float text formatting and
  parsing were identical between macOS and glibc here but were not audited separately.
