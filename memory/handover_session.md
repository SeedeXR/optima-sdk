# Hand-over log

Newest entry first. Times are local (EAT, UTC+3), format `YYYY-MM-DD hh:mm:ss`. Each entry: goal, done,
decisions with reasons, findings, open, next.

---

## Session 2026-12-18 to 2026-12-19 (the same session, continued)

**Resume here (2026-12-19).** Scratch lives in `build-work/` (ignored): `fin.sh` (build, record hashes, gate),
`rec.py`, `gcc13.sh` (Docker, warnings as errors), `linux_tests.sh` (Ubuntu with GCC, all tests: run before any push
that can change bytes), `includes.py`, `tools.sh` (Blender, Maya, Unity, Unreal), quick builds `bapp` (Lean) and `bnat`
(no Lean), models `big.obj`, `rock.obj`, `terrain.obj` and `bb/tree.glb` (make them again from the commands in the
session record if `build-work/` is cleared, as the owner did once). Python and its packages go through uv. The research
session (find it with ListAgents; it works on `../simplygon_research`) answers questions on behaviour and measures
independently; its mask test for impostors and billboards is `build-work/ic/` (`cmp.py`, `mask`). CI runs on `main`;
a newer push cancels the older run; macOS "cancelled" means no runner: rerun the failed jobs.

**Done today, each reviewed (code and ponytail), gated, run on Linux and pushed with CI green**

| What | Note |
|---|---|
| Parts of large models in input order | `nth_element` left another order on libstdc++ and MSVC and broke `main` for an hour |
| Billboards darkened by the sky they see; a quad across by default | owner approved the default |
| Octahedral impostors (`impostor`), frames nearest by angle in `examples/impostor/view.py` | independent check: worst view of a solid model 0.55 to 0.83 |
| Hidden removal: leaves whose tip only shows; small parts seen through a slit | both found by the research session's renders |
| Billboard clouds (`billboard --cloud 48`) | tree 80% silhouette overlap against 67% crossed and 82% impostor |
| numpy through uv in CI and CMake | owner: all Python through uv |

**Done 2026-12-19, same steps:** hidden removal aims through the opening a nearby part is seen through, then through
the openings themselves (rims where lines of sight graze the model; each triangle keeps the point it was seen from);
billboard clouds draw a closed part whole only on planes with a tenth of it, drop sides that show nothing, and choose
their tolerance (loosest within 15% of the least flattening; planes through the middle of their triangles); crossed
billboards got a quad facing down. Measure clouds one-sided (`ONESIDED=1` with the research session's `cmp.py`).
Then `buildClusterLod` (`src/clusters.cpp`): groups of 8 clusters by their own middles, outer border locked, reduced
in parallel with `SimplifySettings::noFolds`, clusters in 8 failed groups retire with their positions frozen; the test
checks every cut for cracks and double drawing on six models, and each safeguard was checked by removing it.
`Mesh::append` was quadratic (exact reserve). R7: `proofs/Optima/Rounding/Proofs.lean` bounds `Quadric::error` in
`double` (standard model, 35 audited theorems); `math.h` refuses excess precision. Reduction in parts and `noFolds`,
and distributed runs, were measured or decided and closed.

**Owner, 2026-12-19:** both sessions are autonomous; do not ask. Never publish, delete or retag releases (their legal
and provenance review is the owner's). `build-work/` was cleared twice by something outside this work: rebuild with
`build-work/rebuild.sh` after restoring the scripts from the session record; run long jobs under `nohup caffeinate -i`,
as the Mac sleeps.

**Plugins (2026-12-19):** `plugins/blender`, `plugins/unity`, `plugins/unreal`, each with `tests/run.sh` that installs
it as a user does and tests it inside the tool, without and with the window (Unity refuses while any editor runs and
restores its preferences; Unreal tests use their own Zen sandbox). Each passed several review rounds. Blender's window
test stalled once in about eight runs (timers stopped, perhaps App Nap): rerun. The video's script is
`docs/media/make_video.py`.

**Open.** In `todo.md`: V10 waits for an idle machine; D6 and V9 are dropped. Smaller notes kept there: no file format for
the cluster hierarchy; its grouping is by position, not by shared edges; rounding of building quadrics and the solve.

---

## Session 2026-12-17, 09:57:20 to open

**Resume here (2026-12-18).** Helper scripts live in the session scratchpad and vanish with it: the gate is
`scripts/verify.sh` plus recording changed hashes in `tests/cli_test.cmake`; GCC 13 runs in Docker (start Docker
first); the four tools are checked with `examples/blender_roundtrip.py` and `examples/dcc/` (see its README). CI runs
on `main` only; start it on a branch with `gh workflow run ci.yml --ref <branch>`. Left in `todo.md`: occlusion
meshes, billboards and impostors; cluster LOD; parallel collapses (R5); interval proofs (R7); distributed runs; V9 and
V10 need other machines; D6 needs the owner.

**Goal.** Owner: "proceed with other todo items ... keep building until you exhaust". One item per branch.
Items in `todo.md` are approved, including those that change output bytes; each change is marked in
`CHANGELOG.md`.

**Done**

| Time | What |
|---|---|
| 09:57:20 | `VERSION` file, `scripts/version.py`; `main` is 0.2.0 |
| 10:05:14 | R11: `--symmetry` leaves no vertex without a partner; everything else keeps its bytes |
| 10:14:23 | Displacement and opacity bakes, 16-bit and grey PNG, encoded glTF buffer names (C4, C5); ray projection takes the nearest surface that faces the same way |
| 10:39:16 | Baked displacement (16-bit) and opacity, grey ambient occlusion; ray tests no longer depend on size, place or axis (found in review, all with tests). Checked in Blender, Maya, Unity and Unreal. |
| 10:45:42 | Symmetry of partly symmetric models: both sides of a pair are priced, single pairs give way, locks are released. Found by the research session. `--symmetry` takes about 15% longer. Beware: `make` on macOS compares whole seconds, so sources swapped within a second are not rebuilt; keep old and new in separate build directories. |
| 11:11:23 | R13: the mirror plane is found by votes of the vertices, so a part on one side no longer turns symmetry off. Idea and test case from the research session. |
| 12:02:35 | Symmetry along split seams: partners by place and side, planes ranked by mutual partners. Found by the cross-compiler check (its sphere is split along a seam); the review found three flaws in the first version. |
| 11:55:47 | D1: flat tables and marks instead of an arena. 21 million requests for memory became 5; a third to a half less time. The research session found where they came from. |
| 11:55:47 | D5: huge pages and mapped files measured, not worth their code; the unused platform functions are gone. |
| 12:30:24 | Textures follow the surface: attributes used to keep their old values when a vertex moved, also in v0.1.0 (found by the research session; the draft release must not be published). New cost for attributes, texture seams protected, given normals kept, results independent of the unit (R15). |
| 11:29:55 | R6 and R12: new charts (`src/unwrap.cpp`). A mesh of a million triangles takes about 6 s to unwrap, 250,000 take 1 s: the solver dominates, and the last joins of very large charts run one after another. The review found overlaps at triangles without area, quadratic joins and a hang; all fixed and tested. |
| 12:55:47 | Remeshing no longer inflates: corners of the voxel grid were held back a quarter of a voxel outside. Found by measuring the signed distance, which was an open item. Trying to pull tipped faces back made it worse and is not in. |
| 13:20:20 | V6 and V8 closed. The audit of text formats found two defects: too few digits, and files that could not be read under a locale with a decimal comma. |
| 13:27:01 | R14: watertight rays. |
| 15:20:35 | R17: thin fins no longer vanish in one collapse. Cause and generator from the research session; the price was derived, not tuned (a sixth of area times distance squared) |
| 17:32:41 | glTF materials and images, report of what changed, thin fins, leaves and FBX are on `main`; each was reviewed independently, and each review found something worth fixing. 0.2.0 measured: 28 of 28 outputs identical on six toolchains |
| 18:00:49 | R16: remeshed sheets no longer cut themselves. No new way to extract surfaces was needed: what encloses nothing is left to the simplifier |
| 20:22:01 | R3: the native queue saves about a sixth of the time on large models on macOS, little on Linux, and keeps the order of the proved one, also among equal keys; a test now checks that order. Standard headers: MSVC brings none along by accident, so check each `std::` name for its header before a push |
| 21:13:09 | R4: occlusion rays on nodes of four boxes, made for that bake only, so that no other output and no other memory changes. `raycast` with a limit misses a flat surface exactly at the limit; left as it is, `OcclusionQuery` counts it |
| 22:30:43 | JPEG reader (`src/jpeg.cpp`), needed before materials can be combined: most textures are JPEG. Compared with `djpeg -dct int`: 798 files identical here and 4,332 of 4,384 in the review; the other 52 have no fine passes, and djpeg smooths those |
| 23:29:01 | Materials combine into one set of textures. Compared in Blender with ten materials, also after reduction and remeshing: the difference is below the noise of the renderer. Blender clears an image when its colour space changes after the pixels were set: a first test with black textures proved nothing |
| 2026-12-18 00:59 | Combined materials pushed after two reviews: thin walls, black backs of sheets, blur and aliasing of stretched textures, facets of normal maps (tangents blended as engines do), hostile numbers |
| 2026-12-18 02:58 | `repair --remove-hidden <rays>`: what no viewer outside can see. Sampling alone missed what shows through windows and deep in pipes; neighbours now try the viewer of a seen neighbour, so visibility spreads along the surface. Lamps inside a closed housing lose shadows (documented) |
| 2026-12-18 03:45 | OpenEXR read and written; `--displacement x.exr` holds distances. The review found a 4 KB file that allocated 8 GB, refused now |
| 2026-12-18 11:20 | `merge` of several files; glTF primitives that share vertices read only those they use (a ten-material file had ten times its vertices) |
| 2026-12-18 12:10 | `liboptima_c` with Python and C# bindings, tested in the Python of Blender, Maya and Unreal and in Unity. On branch `c-bindings`, CI started on the branch by hand, review running |

---

## Session 2026-12-17, 00:31:00 to 03:11:37

**Goal.** Turn the finished engine into a clean, installable, documented repository; review; push.

**Done**

| Started or recorded at | What |
|---|---|
| 00:31:55 | Baseline: 30 of 30 tests under ASan + UBSan and with the Lean core |
| 00:34:53 | `memory/` files written from the code and the list of open items |
| 00:39:33 | Decoders hardened after fuzzing; suite `robust` |
| 00:43:05 | Install rules, CMake package, consumer test, manual page, `scripts/`, workflows, ignore files |
| 00:43:33 | Wrong V direction and inverted normal maps found by measuring in Blender, fixed |
| 00:45:30 | Command line refuses mistakes; `cli` test with recorded output hashes |
| 00:54:14 | First x86_64 run: the remesher depended on argument evaluation order, fixed |
| 00:58:10 | Helpers for Blender, Unity and Unreal, each run in the real application |
| 01:10:20 | Clip of optimised assets, guides, README, knowledge graph |
| 01:20:33 | Code review: 9 findings, all fixed and re-tested. Complexity review: 5 cuts applied |
| 01:27:32 | Benchmarks recorded on the final tree |
| 01:29:01 | First push. GitHub started no CI job: billing or spending limit of the account |
| 01:43:25 | CI steps run by hand: Ubuntu 24.04 arm64 and x86_64 pass; Windows build passes under Wine |
| 01:50:10 | Owner made the repository public; CI started. First Visual Studio build: all tests and hashes pass |
| 02:06:43 | Packaging script fixed for PowerShell; CI green on all platforms, proofs green on Ubuntu |
| 02:10:59 | Mirrored glTF nodes loaded inside out: reported by the research session, reproduced, fixed with a test |
| 02:31:32 | Simplifier fix for recycled edge ids, with new recorded hashes, matrix and benchmarks |
| 02:48:36 | `repair --t-junctions` and `--remove-interior`, off by default, byte-neutral for everything else |
| 03:11:37 | Hollow remeshed models fixed (found while reviewing interior removal) |
| 03:39:52 | Interior removal decides per connected part: by distance alone it deleted visible triangles in narrow pits |
| 06:48:18 | Exact deviation limit holds both ways; flat areas coarsen evenly and over 100 times faster |
| 07:42:22 | Remeshed edges always have two triangles (cause found by the research session) |
| 08:51:41 | Copyright name unified, v0.1.0 prepared; the owner approved both |

**Decisions**

| Decision | Reason | Rejected |
|---|---|---|
| V points down inside a `Mesh`; OBJ and PLY convert | glTF is the main format and the baker already assumed it | Flipping images per format: conversions would stay wrong |
| Green up by default, `--flip-green` for Unreal | glTF, Blender and Unity expect it; it was the documented default | Keeping the bytes and documenting the defect |
| Validate once, in `loadMesh` | Every format and caller passes there | Checks in each algorithm |
| Strict command line | A typing mistake wrote a wrong file with exit code 0 | Warnings |
| Recorded hashes in the `cli` test | Every platform checks reproducibility on every run | A separate comparison job |
| The Lean-linked build installs the executable only | Its library refers to archives inside the Lean toolchain | Shipping a library that breaks elsewhere |
| `docs/results/scripts/` stays where it is | The stored logs quote these paths | Moving it into `scripts/` |
| The clip has no generator script in the repository | Owner's request: a simple clip, not a demo project | |
| Interior removal keeps or removes whole connected parts | No band of voxels was wide enough: at 6 voxels 1,165 visible triangles of a rough sphere still went | A wider band, proposed by the research session |
| The remesher requires the measured and the estimated deviation to hold | Fixes the cut corners and keeps fine relief, as the owner asked | Measuring alone: far lighter, but flattens ripples |
| Free collapses (below a millionth of the model) go first, by edge length; all others keep their old order | Flat areas coarsen evenly and fast, detail is never traded for them, and detailed models keep their bytes | A limit on fans: more slivers, missed targets. A small length term on every edge: flattened a knob before the wall around it |
| Parts that touch along an edge get separate vertices when remeshed | The shape stays as it is, and gaps stay open | Filling the pinch, proposed by the research session: fills can chain and wall up a gap |

**Origin of the two repairs.** Written from a behaviour-level specification supplied by the research
session, which studied an existing commercial tool, and from our own design: candidates sorted along the
edge, every attribute interpolated, folded splits refused. No code was taken or seen. The owner approved
this on 2026-12-17. Next in that list: displacement and opacity bakes, aggregation, ARAP charts.

**Findings**

- `simplify` stopped far above low targets (R8). The first explanation here, that the remaining collapses
  were all invalid, was wrong. The research session found the cause, recycled edge ids; it was confirmed
  with an independent test and fixed.
- Unreal's `-run=pythonscript` has no editor subsystems; use `-ExecutePythonScript`.

**Open.** See `todo.md`: D1, D5, V5, V6, V8 to V10, R11.

**Next.** The owner checks and publishes the draft release v0.1.0. Then: displacement and opacity bakes.
