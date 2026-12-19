# optima

Reduce, remesh, unwrap and bake 3D meshes. A C++20 library and command-line tool with no dependencies,
the same output bytes on every platform, and a simplifier that can run on a priority queue proved
correct in Lean 4.

[![CI](https://github.com/SeedeXR/optima-sdk/actions/workflows/ci.yml/badge.svg)](https://github.com/SeedeXR/optima-sdk/actions/workflows/ci.yml)
[![Proofs](https://github.com/SeedeXR/optima-sdk/actions/workflows/proofs.yml/badge.svg)](https://github.com/SeedeXR/optima-sdk/actions/workflows/proofs.yml)

<a href="docs/media/optimized_assets.mp4"><img src="docs/media/optimized_assets.webp" width="800" alt="Three turning models, each shown as the original next to its optimised version with 5 percent of the triangles, first shaded and then as a wireframe"></a>

*Left: the original. Right: 5% of the triangles with a baked normal map, then its wireframe. All made
with `simplify`, `atlas` and `bake`. [Full-quality video](docs/media/optimized_assets.mp4)*

## Quick start

```bash
git clone https://github.com/SeedeXR/optima-sdk.git && cd optima-sdk
scripts/build.sh                 # Windows: powershell -ExecutionPolicy Bypass -File scripts\build.ps1
```

The tested package is in `dist/`. Then:

```bash
optima simplify high.glb -o low.glb --ratio 0.1                       # a tenth of the triangles
optima atlas low.glb -o low_uv.glb --size 2048                        # new UVs
optima bake high.glb low_uv.glb --size 2048 --normal n.png --ao ao.png  # the lost detail as textures
optima bake high.glb low_uv.glb --size 2048 -o low_textured.glb       # all its materials as one
optima lod high.glb --ratios 0.5,0.25,0.1 --prefix high               # a chain of LODs
optima remesh scan.glb -o proxy.glb --on-screen-size 128              # one closed proxy surface
optima merge chair.glb table.glb lamp.fbx -o room.glb                 # several files into one
optima occluder building.glb -o building_occluder.obj                 # for occlusion culling, always inside
optima billboard tree.glb -o tree_far.glb --planes 3                  # crossed quads for far away
optima billboard tree.glb -o tree_cloud.glb --cloud 48                # planes that the leaves fit
optima impostor tree.glb -o tree_imp.glb --frames 12                  # octahedral impostor, for a shader
optima pipeline examples/pipeline_suzanne.json                        # several steps from a file
```

| Guide | |
|---|---|
| [Installation](docs/installation.md) | macOS, Linux, Windows, the C++ library, the verified heap |
| [Blender](docs/blender.md) · [Unity](docs/unity.md) · [Unreal Engine](docs/unreal.md) | Plugins for each tool (`plugins/`), tested inside it |
| [Manual](man/optima.1) | Every command, option, pipeline key and message: `man optima` |
| [Changelog](CHANGELOG.md) | |

## Performance

Apple M4, macOS, native build. Input: 1,046,528 triangles as OBJ. Times are wall-clock and include
reading and writing the files; best of five runs.

| Command | Time | Peak memory |
|---|---:|---:|
| `simplify` to 25% (251,904 triangles)\* | 3.39 s | 842 MiB |
| `simplify` to 10% (100,761 triangles)\* | 2.44 s | 850 MiB |
| `lod`, three levels: 50%, 25%, 10%\* | 9.39 s | 1,465 MiB |
| `remesh` at 200 pixels | 1.53 s | 411 MiB |
| `simplify` a flat mesh of 980,000 triangles to 1% | 2.32 s | 685 MiB |
| `atlas` of the 10% mesh | 0.79 s | 107 MiB |
| `bake --normal`, 2048 x 2048 | 1.23 s | 501 MiB |
| `bake --ao`, 1024 x 1024, 32 rays per texel | 2.06 s | 399 MiB |

\* Measured 2026-12-18 on a subdivided Suzanne of 1,007,616 triangles, after large models were reduced in parts:
before, 5.32 s, 5.88 s and 14.73 s with 654, 656 and 1,357 MiB.

Inside the engine, without files:

| Workload | Result |
|---|---:|
| Simplify 50,880 to 12,720 triangles | 49 ms, 390,000 collapses per second |
| The same with the verified heap | 80 ms (1.64 times the native heap in the same run) |
| BVH over 50,880 triangles | 2.8 ms to build, 289,000 closest-point queries per second on one thread |
| BVH queries on 1, 2, 4, 10 threads | 1.0, 1.9, 3.9, 6.8 times as fast |
| Executable size | 0.9 MB native, 3.2 MB with the verified heap |

Simplification uses one thread; BVH construction and baking use all of them. Linux numbers on the same
machine, the cost of reproducible floating point, and the effect of the allocator are in the
[verification report](docs/verification.md#5-benchmarks). Repeat the first table with
`docs/results/scripts/large_mesh.sh build/optima`
([log](docs/results/large_mesh_macos_m4.txt)) and the second with `build/optima_bench`
([log](docs/results/bench_macos_m4_arm64_native_0.2.0.txt)).

## What it does

| Area | Capabilities |
|---|---|
| Simplification | Quadric error metrics in double precision, optimal or original vertex placement, textures, colours and normals that stay in place, protected boundaries, UV seams and materials, locks and weights, symmetry, exact deviation limits, LOD chains |
| Remeshing | Voxel-based closed surfaces with hole filling and feature projection |
| UV atlases | New charts that are large, barely stretched and never cover themselves, or existing islands packed again |
| Materials | Kept as they are, or combined into one set of textures for new UVs |
| Baking | Normal, ambient-occlusion, colour and vertex-colour maps; closest-point or ray-cast projection |
| Repair | Welding, T-junction, interior and hidden-triangle removal, orientation, hard-angle normals, validation |
| Formats | OBJ, PLY, STL, glTF 2.0, GLB; PNG, TGA, BMP, OpenEXR, and JPEG for reading |
| Languages | C++, and C, Python and C# through [`liboptima_c`](docs/installation.md#use-it-from-python-c-and-c) |

Materials, textures and images of glTF files are kept as they are. FBX works in builds with the
[FBX SDK of Autodesk](docs/installation.md#fbx), not in the releases. Not supported: animation and skins, Draco and
meshopt compression.

### Same input, same bytes

28 test outputs are identical under six builds: Apple clang on macOS, GCC, Clang with libstdc++ and
with libc++ on arm64 Linux, and GCC and Clang on x86_64 Linux. The test suite compares recorded hashes
wherever it runs. How this is achieved: [reproducibility report](docs/results/reproducibility.md).

## What is proved, and what is not

The Lean proofs cover the compiled heap (order, root minimality, exact multiset preservation,
at most $\lfloor \log_2(n+1) \rfloor$ swaps per push and $\lfloor \log_2(n-1) \rfloor$ per pop),
the lazy-invalidation policy used by the simplifier's queue, the quadric error algebra over the
reals, the rounding of the quadric error in `double` (within $2^{-50}$ times the formula on
absolute values), and the mirror-triangle condition for edge collapses. They do **not** cover the Lean
compiler and runtime, the thin C++ FFI shim, other IEEE-754 rounding, or the geometric, packing,
baking, and codec modules; those rest on tests, sanitizers, differential fuzzing, and
brute-force oracles. The full list of theorems, the trusted computing base, the build and test
matrix, and the recorded benchmark logs are in [`docs/verification.md`](docs/verification.md).
What is and is not reproducible across platforms, with the evidence, is in
[`docs/results/reproducibility.md`](docs/results/reproducibility.md).

## Working on optima

```bash
scripts/verify.sh --quick    # native build, all tests, package and manual check
scripts/verify.sh            # plus the Lean-linked build, ASan + UBSan and TSan
scripts/verify.sh --proofs   # plus the proofs and the axiom audit (downloads Mathlib once)
```

```text
include/optima/   public headers                 core/      Lean 4 heap, compiled to C
src/              engine                         proofs/    proofs and axiom audit
cli/              command-line tool              man/       manual page
tests/            unit, CLI and package tests    docs/      guides, evidence, recorded logs
benches/          benchmarks                     scripts/   build, package, verify
plugins/          Blender, Unity, Unreal         memory/    notes for contributors and agents
examples/         round trips, pipeline files
```

Contributors start at [`memory/session_start.md`](memory/session_start.md). Tests are described in
[`tests/README.md`](tests/README.md), and the slower measurements in
[`docs/results/scripts/`](docs/results/scripts/README.md).

## Platform notes

- **macOS.** The verified core and its runtime archives are linked statically against the
  system C++ library.
- **Linux.** Lean's prebuilt runtime archives are compiled against LLVM libc++ and reach their
  thread-local state with local-exec TLS offsets. CMake therefore merges them with the compiled
  core into a single relocatable object and makes every symbol local except the 19-entry C ABI
  the engine uses, so the result links into an executable built with any C++ toolchain
  (`cmake/lean_bundle.cmake`, needs `ld` and `objcopy`). Link the verified core into
  executables only; re-embedding it in a shared library would resolve those TLS offsets
  incorrectly.
- **Windows.** Native heap only; `OPTIMA_WITH_LEAN=ON` is rejected at configure time.
- **Floating point.** The library is compiled with `-ffp-contract=off` so that no compiler fuses
  multiply-adds; this is what makes outputs independent of the compiler, at a measured cost of
  2-5% in simplification and 6-9% in the ambient-occlusion bake. `OPTIMA_FP_CONTRACT=ON` trades
  the reproducibility for that speed. Code that uses `optima` as a library and wants the same
  bytes as the CLI must be compiled without contraction too (the option is exported to targets
  that link `optima`).

## Licence

MIT, see [`LICENSE`](LICENSE).
