# To do

- `[ ]` open, `[x]` done. A requirement that changed is ~~struck through~~, followed by the new one and
  the reason.
- IDs are permanent: use them in commits and in `handover_session.md`.
- Evidence paths are relative to the repository.

## 1. Decisions for the owner

- [x] **D1** Arena allocator. ~~Size-class free lists per run.~~ Flat tables instead (`src/flat_map.h`): 45 to 48% faster on Linux, 28 to 35% on macOS, same bytes (2026-12-17, `docs/results/ab/README.md`).
- [x] **D2 Refuse an atlas that cannot hold its charts.** ~~`generateAtlas` returns normally with a fill of
  0.~~ `AtlasResult::fits` reports it, and the CLI and pipelines fail with a message (2026-12-17). Output
  bytes are unchanged. Merging small charts instead of failing would be new work
  (`docs/results/atlas_weld_ab.txt`).
- [x] **D3 Version control and publication.** ~~`git init` in the research directory.~~ Repository
  `SeedeXR/optima-sdk`, made public by the owner on 2026-12-17.
- [x] **D4 Form of the Windows binary.** ~~MinGW static, MinGW with DLLs, or MSVC.~~ MSVC with the static
  runtime (`scripts/build.ps1`): it needs no extra DLLs, and MSVC is what CI tests.
- [x] **D5** Huge pages and memory-mapped input. Measured and deleted: 4 to 10% and 3% at most (2026-12-17, `docs/results/ab/README.md`).
- [x] ~~**D6 `/site-usage`.**~~ Dropped (owner, 2026-12-19): the sign-in needs an Apple account, which there is not.
- [x] **P1 One copyright holder.** Seede XR & Contributors, in `LICENSE` and every source file (owner, 2026-12-17).

## 2. Verification gaps

- [x] **V1 Windows.** Visual Studio 2022 in CI and MinGW under Wine pass every test with the same output
  bytes (2026-12-17). MSVC's floating-point model needs no special option.
- [x] **V2 x86_64.** GCC and Clang, emulated: all tests pass, 28 of 28 outputs identical. It exposed an
  evaluation-order bug in the remesher, now fixed.
- [x] **V3 Continuous integration.** All jobs pass on Linux x86_64 and arm64, macOS and Windows
  (2026-12-17, commit e753601). `release.yml` has not run: that needs a tag.
- [x] **V4 Proofs on Linux.** Build and axiom audit pass on Ubuntu 24.04 (`proofs.yml`). Windows has no
  verified core (L1).
- [x] **V5** Sanitizers. Address, undefined behaviour and threads on macOS and Linux; Valgrind instead of MemorySanitizer
  finds no uninitialised or invalid access in the whole suite (Linux arm64, 2026-12-17). Not possible: a sanitizer with the
  Lean core linked, because its runtime is not instrumented.
- [x] **V6** Other toolchains. GCC 12, 14 and 16, Clang 14, 19 and 23 (libstdc++ and libc++), Apple Clang 21 and MSVC pass
  every test with the same output hashes (2026-12-17). Outputs with `OPTIMA_FP_CONTRACT=ON` differ by design.
- [x] **V7 Library consumers.** `tests/consumer` builds against the installed package and writes the
  CLI's bytes; part of `scripts/verify.sh`.
- [x] **V8** Float text formatting and parsing. Audited 2026-12-17 with random floats in two locales: seven digits were
  two too few, and a decimal comma broke OBJ and JSON. Both fixed and tested.
- [x] ~~**V9 Other tool versions and systems.**~~ Dropped (owner, 2026-12-19): only the installed versions count from
  now on, Blender 5.3, Maya 2027, Unity 6000.4.8f1 and Unreal 5.9 on macOS arm64. The guides for Windows and Linux
  are derived, not executed.
- [ ] **V10 Measurement conditions.** Battery, interactive use, a VM for Linux. Wanted: an idle machine and
  bare-metal Linux with a profile. Waits for an idle machine (owner, 2026-12-19).

## 3. Known limits (documented, not defects)

| ID | Limit |
|---|---|
| L1 | The verified core links into executables only; not on Windows |
| L2 | Proofs cover the heap, the queue's invalidation policy, quadric algebra over the reals, the rounding of `Quadric::error` (standard model) and the collapse condition. Not the Lean compiler and runtime, the C++ shim, other rounding, or any other module |
| L3 | `acos`, `sin`, `cos` are correctly rounded on every input tested; `log`, `exp`, `pow`, `cbrt` are within half a unit. `sin` and `cos` above 1e6 use the C library; the engine never passes such values |
| L4 | Reproducible floating point costs 3-5% in simplification and 6-9% in the AO bake |
| L5 | The verified heap costs about 1.7x end to end, 3.3-4.2x on the queue alone |
| L6 | No Draco or meshopt, skins or animation in glTF. ~~Or textures~~: materials, textures and images travel through unchanged since 2026-12-17 |

## 4. Feature gaps

None was requested; listed so that the distance to large commercial tools is known.

- [x] Cluster hierarchy for continuous LOD (`buildClusterLod`, 2026-12-19). Groups of 8 clusters by halving their own
  middles, outer border locked, reduced to half in parallel with `noFolds`. Cuts checked for cracks and double drawing.
  Open: no file format or engine reads it; groups by position, not by shared edges as METIS would give, so some levels
  shrink slowly on large models (1.6 million triangles: 28 levels, 11 roots); parts never vanish, so many small parts
  keep many roots (400 boxes end as about 400 tetrahedra). ~~Mesh-chunk and 2-D reducers~~: only useful inside
  remeshing and billboards
- [x] ~~`noFolds` for reduction in parts~~ (measured 2026-12-19): the pass over the whole, free across the borders, clears
  what the parts leave there. At 10%, triangles with an angle under 1 degree: 2 million triangles 32 in parts, 33 with
  `noFolds`, 40 at once; a terrain of 2 million 51, 50, 47; distances the same. Nothing to gain
- [x] ~~Remeshing with surface displacement.~~ The signed distance was +0.24 voxels everywhere, 90 to 97% of the whole
  error. The cause was a clamp; without it nothing is left to displace (2026-12-17)
- [x] Aggregation of materials (`bake ... -o`, `src/materials.cpp`, 2026-12-17). Readers join all meshes of a file already.
  Open: images in WebP, KTX2 and AVIF cannot be combined
- [x] Several files into one (`merge`, `appendModel`, 2026-12-18)
- [x] glTF primitives that share vertices take only those they use (2026-12-18)
- [x] Removal of enclosed triangles (`repair --remove-interior`, 2026-12-17)
- [x] Hidden-triangle removal from every view (`repair --remove-hidden`, 2026-12-18). Views from a limited range of
  directions, as for buildings seen only from above, would remove more
  - Small separate parts behind a slit lost triangles: 920 of 378,000 rays through a 1 cm slit into a room of 600 small
    cubes saw something else. Unseen triangles now try the views of nearby parts seen from their side: none (2026-12-18)
  - Small parts close to walls lost some: of 679,000 rays through a slit into a box of 300 x 300 quads per face with
    3,000 cubes of 8 mm near its walls, 1,149 met something else. A line through a point beside a 7 mm slit misses it;
    after the nearby part's viewer, unseen triangles now aim through where its line of sight leaves the bounding box:
    none (2026-12-19)
  - The slit box lost 6 seen triangles of one cube far from any part seen through the slit (renders from 2,000
    directions). Unseen triangles now also aim through the openings, where the lines of sight of parts seen from
    inside pass closest to the model, each part voting once: the slit box keeps all of it, as every point in an open
    box sees out somewhere (2026-12-19). Only 16 openings are tried: many separate holes, or many outside parts whose
    lines graze the model's edges, could crowd a hole out (not seen in tests with up to ten balls around a slit box)
  - Mostly hidden models: on a closed box of 150 x 150 quads per face with 20,000 hidden cubes, the search for nearby
    visible parts spends 4 to 7 s on 240,000 triangles and finds none. A quicker way to tell that a part has no donor
    seen from its side would save that
- [x] Occlusion meshes (`occluder`, `makeOccluder`, 2026-12-18)
- [x] Billboards (`billboard`, `bakeBillboards`, 2026-12-18), the colour darkened by the sky each point sees
- [x] Hidden removal keeps leaves of which only the tip shows (2026-12-18): their corners are tried last.
- [x] Reduction in parts on foliage (measured 2026-12-19): a forest of 40 trees, 656,640 triangles, reduces to 10% in
  0.29 s by the leaf-card path; with cards off, in parts, 0.61 s. Nothing to gain
- [x] Impostors (`impostor`, `bakeImpostor`, 2026-12-18): octahedral and hemi-octahedral, colour, object-space normals,
  depth, JSON layout; `examples/impostor/view.py` is the reference runtime, blending the three frames nearest by angle
  (2026-12-18; an independent check: worst view of a solid model 0.55 to 0.83). Open: a shader for an engine (three.js
  or glTF viewers first)
- [x] The quad across billboards has a side down too (2026-12-19; the owner left it to the sessions): the finned body
  seen from all round, one-sided, 61% to 73% on average and 12% to 55% at worst
- [x] Clouds choose their tolerance (2026-12-19): of 0.5, 1, 2 and 4% the loosest that flattens the triangles, by area,
  at most 15% more than the best; each plane goes through the middle of what it took. The finned body 84% to 95%, a
  cylinder 89% to 99%, a ball 91% to 94%, a cube 100%, the trees 80.5% to 81% and 95%. A smaller slab alone made
  everything worse. The search runs four times: a terrain of 2 million triangles 8 to 19 s. Mixed models (a solid
  trunk with foliage) get one tolerance for both, about a point below the best single choice
- [x] Billboards get the quad across by default (2026-12-18, owner's approval): worst view from above 14% to 57%
- [x] Billboard clouds (`billboard --cloud`, 2026-12-18): 80% on the test tree with 48 planes, above the 67% of crossed
  planes, near the 82% of impostors and without a shader
- [x] Billboard clouds covered too much (2026-12-19). Each plane drew all of a closed part it had any of, flattened; now
  only a plane with a tenth of the part, or half its largest share if that is less, and sides that show nothing
  go. Drawn one-sided, as engines do: the finned body 79% to 84%, the trees 79.5% to 80.5% and 94.7% to 95%, a ball 90%
  to 91%, a cube the same; a lone cylinder 91% to 89%, with 4 planes 69% to 64% at worst. Drawing no part whole left
  holes. Measure clouds one-sided: `build-work/ic/mask` culls the backs of files whose name holds `CULL`
- [x] As-rigid-as-possible parameterization (R6, `src/unwrap.cpp`, 2026-12-17)
- [x] Displacement and opacity bakes, 16-bit PNG (`bake --displacement`, `--opacity`, 2026-12-17)
- [x] T-junction removal (`repair --t-junctions`, 2026-12-17)
- [x] FBX through the SDK of Autodesk, in builds that have it (`src/fbx.cpp`, 2026-12-17). CI cannot test it
- [x] OpenEXR: read and written, floats, uncompressed or ZIP (`src/exr.cpp`, 2026-12-18). Not PIZ, DWA, tiles or several parts
- [x] C, .NET and Python bindings (`liboptima_c`, `bindings/`, 2026-12-18)
- [x] Distributed runs (2026-12-19): no service of our own. Output is the same on every machine and with any number of
  threads, so any job runner spreads the work; the manual shows files shared out over machines with `awk` and `xargs`.
  ~~Plug-ins for content tools.~~ Small helpers for Blender, Unity and Unreal exist (`examples/`); full plug-ins do not

## 5. Research

| ID | Item | Basis |
|---|---|---|
| ~~R1~~ | ~~Arena allocation for the simplifier, on Linux~~ | Done as flat tables, see D1 |
| ~~R2~~ | ~~Refuse an atlas that cannot hold its charts~~ | Done (D2) |
| ~~R3~~ | ~~4-ary cache-line heap~~ | Done 2026-12-17 in another way. Four children would order equal keys differently from the proved heap, and both must give the same file. The binary heap keeps its order but carries entries instead of swapping, with the keys by themselves, no branch for the smaller child, and prefetching: a million triangles to 10% take about a sixth less time on an Apple M4, 2 to 4% less with GCC on Linux |
| ~~R4~~ | ~~SIMD 4-wide BVH~~ | Done 2026-12-17 for occlusion rays (`OcclusionQuery`): four boxes at once, no intrinsics, a third to almost half less time. Not for nearest points and nearest hits: no gain was measured there, and equally near triangles would be chosen in another order |
| ~~R5~~ | ~~Parallel independent-set edge collapses~~ | Done 2026-12-18 in another way. Independent sets would change the order of every collapse. Instead eight parts, fixed by the model, are reduced at once with locked borders to twice the target, then the whole: 3 to 4 times faster on 1 and 2 million triangles, error the same or smaller, 30% more memory. The setup is a tenth of the time; the collapses themselves stay in order |
| ~~R6~~ | ~~As-rigid-as-possible UV relaxation~~ | Done 2026-12-17. Charts are relaxed (local/global), split while they flip or cover themselves, and joined with neighbours. 7 to 13 times fewer charts, about half the seams, a third of the mean stretch or less |
| ~~R9~~ | ~~Make the quadric deviation estimate conservative~~ | Done differently, 2026-12-17: the estimate is an average and cannot be a bound. The remesher now also measures (`DeviationMode::ExactAndEstimate`). Measuring alone also fixed it and gave 6 to 14 times fewer triangles, but 12 to 36% more mean error: rejected, because relief goes first |
| ~~R10~~ | ~~Remeshed output is not always manifold~~ | Done 2026-12-17 for edges. The pass that filled pinches chose an already solid voxel in half of the cases. Filling the right one closed narrow gaps, so touching parts now get separate vertices instead. Single vertices may still join two sheets |
| ~~R11~~ | ~~Exact symmetry~~ | Done 2026-12-17. Both halves are one change, judged together on the triangles around them; plane, locks and placement are part of the cost. When a model is not symmetric enough for the requested count, the count goes first and `symmetryKept` is false. Partly symmetric models lost up to 2.5 times the worst distance at first; since the same day single pairs give way instead, and both sides of a pair are priced |
| ~~R12~~ | ~~Charts that overlap themselves~~ | Done 2026-12-17 with R6: no texel belongs to two places on any test model |
| ~~R13~~ | ~~Symmetry plane by voting~~ | Done 2026-12-17. Vertices vote for the plane, the candidates and the centre are counted; 2 to 4 times faster than before on symmetric models |
| ~~R14~~ | ~~Watertight rays~~ | Done 2026-12-17: neighbouring triangles compute opposite values for their common edge, so no ray slips between them. From far away up to 8% of the rays aimed at vertices did |
| ~~R15~~ | ~~Small parts of the quadric minimum~~ | Done 2026-12-17: no absolute thresholds left in the choice of positions, and attributes count as distances on the surface. The same model in five units gives the same result |
| ~~R16~~ | ~~Remeshed open sheets~~ | Done 2026-12-17: parts that enclose nothing skip the voxels. They are reduced on their own surface and get a back joined along the border, so nothing cuts: a cloth had 2,010 cuts in 1,328 triangles. Left in the voxels, with cuts: sheets that are fused with or close to another part, or whose gaps get filled |
| ~~R17~~ | ~~Thin fins vanish at low counts~~ | Done 2026-12-17: a collapse also pays for the surface it takes away, measured from the old positions to what remains. Of 54 finned bodies between 400 and 80 triangles 37 lost more than 6% of the model at one place, 43 with symmetry; now none. At 2% of a real model with 5,673 triangles the fins still go, among the last collapses possible |
| ~~R7~~ | ~~Floating-point interval proofs in Lean 4~~ | Done 2026-12-19 for the quadric error (`Optima.Rounding.Proofs`): forward error tracking in the standard model; the engine's `double` error is within $((1+u)^7-1)M \le 2^{-50}M$ of the exact one, and errors further apart than both bounds are ordered as exactly. Building quadrics and the solve are open |
| ~~R8~~ | ~~Reach very low ratios on detailed meshes~~ | Done 2026-12-17. The cause was a defect, not a limit: recycled edge ids (`CHANGELOG.md`) |

## 6. Small items

- [x] ~~C1, C2, C3: corrections in the research notes.~~ Those files are not part of this repository.
- [x] **C4** glTF buffer names with percent-encoded characters (2026-12-17).
- [x] **C5** AO, displacement and opacity maps are written as grey PNG (2026-12-17).

## 7. Closed, so that nobody does it twice

- Byte-identical output across six toolchains on two operating systems and two architectures.
- Atlas projection defect; maximum stretch is 0.28-0.31 on every mesh measured.
- The allocator question: measured on both platforms. D1 is the implementation.
- 2026-12-17: V direction of OBJ and PLY, inverted normal maps, damaged input files, silent command-line
  mistakes. See `CHANGELOG.md`.
