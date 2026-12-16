# To do

- `[ ]` open, `[x]` done. A requirement that changed is ~~struck through~~, followed by the new one and
  the reason.
- IDs are permanent: use them in commits and in `handover_session.md`.
- Evidence paths are relative to the repository.

## 1. Decisions for the owner

- [ ] **D1 Arena allocator in the engine.** On a 1,046,528-triangle mesh it would save 22.3% and 18.5% of
  the simplification time on Linux, 9.0% and 5.5% on macOS (`docs/results/ab/README.md`). Takes
  size-class free lists per run, the context passed explicitly (never thread-local), allocator-aware
  hash containers, and a repeat of verification and benchmarks.
- [x] **D2 Refuse an atlas that cannot hold its charts.** ~~`generateAtlas` returns normally with a fill of
  0.~~ `AtlasResult::fits` reports it, and the CLI and pipelines fail with a message (2026-12-17). Output
  bytes are unchanged. Merging small charts instead of failing would be new work
  (`docs/results/atlas_weld_ab.txt`).
- [x] **D3 Version control and publication.** ~~`git init` in the research directory.~~ Repository
  `SeedeXR/optima-sdk`, private. Making it public is a separate decision; see P1.
- [x] **D4 Form of the Windows binary.** ~~MinGW static, MinGW with DLLs, or MSVC.~~ MSVC with the static
  runtime (`scripts/build.ps1`): it needs no extra DLLs, and MSVC is what CI tests.
- [ ] **D5 Huge pages and memory-mapped input.** `platform::adviseHugePages()` and `platform::FileView`
  exist and nothing calls them. Measure inputs of several million triangles first, or delete them.
- [ ] **D6 `/site-usage`.** Needs a sign-in only the owner can do. Unrelated to this repository.
- [ ] **P1 Owner review before making the repository public**: provenance, copyright holder (`LICENSE` and
  the file headers name different ones), product names.

## 2. Verification gaps

- [ ] **V1 Windows.** A MinGW build passes every test under Wine, output hashes included (2026-12-17).
  Open: real Windows and the Visual Studio build (`scripts/build.ps1`, the `windows` job in CI).
- [x] **V2 x86_64.** GCC and Clang, emulated: all tests pass, 28 of 28 outputs identical. It exposed an
  evaluation-order bug in the remesher, now fixed.
- [ ] **V3 Continuous integration.** Blocked: GitHub starts no job because of the account's billing or
  spending limit. Fix it under Settings > Billing, then `gh run rerun`. The Linux steps pass by hand in
  Ubuntu 24.04 containers.
- [ ] **V4 Proofs on Linux.** `proofs.yml` runs the build and the axiom audit on Ubuntu; waits for V3.
- [ ] **V5 Sanitizers.** Not run: MemorySanitizer (needs an instrumented C++ library), and any sanitizer
  with the Lean core linked (its runtime is not instrumented). ~~TSan on macOS only~~: passes on
  Linux arm64 too.
- [ ] **V6 Other toolchains.** Built with Apple clang 21, GCC 12 and Clang 14 locally. Outputs with
  `OPTIMA_FP_CONTRACT=ON` differ by design.
- [x] **V7 Library consumers.** `tests/consumer` builds against the installed package and writes the
  CLI's bytes; part of `scripts/verify.sh`.
- [ ] **V8 Float text formatting and parsing.** The `cli` test compares an ASCII OBJ output by hash on
  every platform; no targeted audit.
- [ ] **V9 Other tool versions and systems.** Blender 5.3, Maya 2027, Unity 6000.4.8f1 and Unreal 5.9 on
  macOS arm64 only. The guides for Windows and Linux are derived, not executed.
- [ ] **V10 Measurement conditions.** Battery, interactive use, a VM for Linux. Wanted: an idle machine and
  bare-metal Linux with a profile.

## 3. Known limits (documented, not defects)

| ID | Limit |
|---|---|
| L1 | The verified core links into executables only; not on Windows |
| L2 | Proofs cover the heap, the queue's invalidation policy, quadric algebra over the reals and the collapse condition. Not the Lean compiler and runtime, the C++ shim, rounding, or any other module |
| L3 | `acos`, `sin`, `cos` are correctly rounded on every input tested; `log`, `exp`, `pow`, `cbrt` are within half a unit. `sin` and `cos` above 1e6 use the C library; the engine never passes such values |
| L4 | Reproducible floating point costs 3-5% in simplification and 6-9% in the AO bake |
| L5 | The verified heap costs 1.49-1.58x end to end, 3.06-3.64x on the queue alone |
| L6 | No Draco or meshopt, skins, animation or textures in glTF |

## 4. Feature gaps

None was requested; listed so that the distance to large commercial tools is known.

- [ ] Mesh-chunk, clustered and 2-D reducers
- [ ] Remeshing with surface displacement
- [ ] Aggregation of several meshes and materials into one
- [ ] Occlusion meshes, billboards, impostors, visibility culling
- [ ] As-rigid-as-possible parameterization (see R6), curvature-based charts
- [ ] More material channels in one bake; distance mapping
- [ ] T-junction removal, sliver retriangulation
- [ ] FBX, OpenEXR
- [ ] C, .NET and Python bindings; distributed runs. ~~Plug-ins for content tools.~~ Small helpers for
  Blender, Unity and Unreal exist (`examples/`); full plug-ins do not

## 5. Research

| ID | Item | Basis |
|---|---|---|
| R1 | Arena allocation for the simplifier, on Linux | Measured (D1) |
| ~~R2~~ | ~~Refuse an atlas that cannot hold its charts~~ | Done (D2) |
| R3 | 4-ary cache-line heap | Estimate: 1.3-1.6x fewer cache misses while sifting |
| R4 | SIMD 4-wide BVH | Estimate: 2.0-3.2x on ray casts and AO |
| R5 | Parallel independent-set edge collapses | Estimate: 3-5x on meshes of several million triangles |
| R6 | As-rigid-as-possible UV relaxation | Estimate: 3-5x fewer charts |
| R7 | Floating-point interval proofs in Lean 4 | Research item |
| R8 | Reach very low ratios on detailed meshes | Measured 2026-12-17: 1,007,616 triangles with a target of 1% stop at 44,579. Rejected collapses: 26,117 fold a face, 20,410 break the link condition, 11,360 mirror a triangle. Queuing rejected edges again only reaches 43,702, so the next idea is to try other vertex placements when the optimal one folds |

## 6. Small items

- [x] ~~C1, C2, C3: corrections in the research notes.~~ Those files are not part of this repository.
- [ ] **C4** glTF buffer names with percent-encoded characters (`my%20mesh.bin`) are not decoded.
- [ ] **C5** PNG files are written in RGBA even when the content is grey (AO maps).

## 7. Closed, so that nobody does it twice

- Byte-identical output across six toolchains on two operating systems and two architectures.
- Atlas projection defect; maximum stretch is 0.28-0.31 on every mesh measured.
- The allocator question: measured on both platforms. D1 is the implementation.
- 2026-12-17: V direction of OBJ and PLY, inverted normal maps, damaged input files, silent command-line
  mistakes. See `CHANGELOG.md`.
