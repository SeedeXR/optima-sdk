# Graph Report - optima-sdk  (2026-12-17)

## Corpus Check
- 95 files · ~87,762 words
- Verdict: corpus is large enough that graph structure adds value.

## Summary
- 1362 nodes · 3179 edges · 73 communities (71 shown, 2 thin omitted)
- Extraction: 85% EXTRACTED · 15% INFERRED · 0% AMBIGUOUS · INFERRED: 467 edges (avg confidence: 0.82)
- Token cost: 257,757 input · 0 output

## Community Hubs (Navigation)
- Image Codecs
- Priority Queue and Heaps
- Verification Evidence
- Mesh File Options
- Lean Proofs
- Allocator Arena Shim
- Deterministic Math
- Mesh Attributes and Repair
- Unit Test Harness
- Test and Tool Targets
- Vector Operations
- Contributor Guidance
- Simplify Settings
- Edge Collapse Loop
- Evidence Scripts
- Math Primitives
- JSON Pipelines
- BVH Build and Ties
- Documentation Map
- Mesh Container
- Quadrics
- UV Conventions and Installation
- BVH Queries
- JSON Values
- Lean Linking and Build Options
- Platform Layer
- Baking
- Corner Attributes
- Release Notes and Fixes
- Blender Add-on
- Thread Pool Internals
- Rays and Vectors
- BVH Oracle Tests
- Command Line
- Thread Pool
- Mesh Topology
- Engine Import Checks
- Remesh Settings
- Simplify Results
- Agent Profile
- CMake Targets
- LOD Levels
- glTF Loading
- Mesh Statistics
- Unity LOD Helper
- Unreal LOD Helper
- CPU Features
- Symmetry Settings
- Benchmarks
- Mapping Image
- Math Tests
- Atlas Settings
- CI Workflows
- Bounding Boxes
- UV Rasterization
- Pipeline Tests
- Toolchain Constraints
- Matrix Type
- Normal Map Conventions
- Blender Guide
- Atlas Results
- File Views
- Remesh Results
- JSON Parser
- Projection Settings
- Pipeline Runner
- Voxel Remeshing
- Vertex Welding Grid
- Isolated: BakeSettings
- Isolated: OrientationReport
- Isolated: Rect
- Isolated: main()
- Isolated: large_mesh.sh

## God Nodes (most connected - your core abstractions)
1. `Mesh` - 98 edges
2. `Vec3` - 52 edges
3. `OPTIMA_TEST()` - 43 edges
4. `Verification Report` - 40 edges
5. `To do (decisions, gaps, limits, research)` - 40 edges
6. `Image` - 37 edges
7. `OptimaPq` - 37 edges
8. `OPTIMA_TEST()` - 37 edges
9. `Json` - 36 edges
10. `runPipeline()` - 36 edges

## Surprising Connections (you probably didn't know these)
- `Edge-collapse validity` --conceptually_related_to--> `simplify()`  [INFERRED]
  docs/verification.md → src/simplify.cpp
- `reduce_object()` --implements--> `Simplify, atlas, bake workflow`  [INFERRED]
  examples/blender/optima_addon.py → docs/blender.md
- `One projection per bake (MappingImage)` --rationale_for--> `MappingImage`  [EXTRACTED]
  memory/architecture.md → include/optima/bake.h
- `Release 0.1.0 (unreleased)` --references--> `weldPositions`  [EXTRACTED]
  CHANGELOG.md → include/optima/io.h
- `Quadric error algebra` --conceptually_related_to--> `Quadric`  [INFERRED]
  docs/verification.md → include/optima/math.h

## Import Cycles
- None detected.

## Hyperedges (group relationships)
- **Causes of toolchain-dependent output** — docs_results_reproducibility_deterministic_iteration_order_and_total_order_tie_breaking, docs_results_reproducibility_floating_point_contraction_disabled_optima_fp_contract, docs_results_reproducibility_libm_free_elementary_functions, docs_results_reproducibility_function_argument_evaluation_order_defect_in_remesher, docs_results_reproducibility_byte_identical_output_across_toolchains [EXTRACTED 1.00]
- **Assurance stack of the priority queue** — core_optima_core_heap, proofs_optima_heap_proofs, proofs_audit, src_verified, include_optima_report_basicpriorityqueue, docs_verification_differential_heap_fuzzing_against_std_map_oracle [EXTRACTED 1.00]
- **DCC and engine round-trip checks** — examples_blender_roundtrip, examples_dcc_verify_maya, examples_dcc_optimaverify, examples_dcc_verify_unreal, examples_dcc_readme_suzanne_verification_asset_set [EXTRACTED 1.00]
- **Verified priority queue stack** — src_simplify_simplify, include_optima_report_basicpriorityqueue, src_verified, core_optima_core_heap, proofs_optima_heap_proofs, proofs_audit [EXTRACTED 1.00]
- **Byte reproducibility mechanisms and checks** — readme_same_input_same_bytes, memory_architecture_reproducibility_invariants, cmakelists_optima_fp_contract, src_fpmath, tests_cli_test, github_workflows_ci_build [INFERRED 0.95]
- **Asset optimisation flow** — src_io_loadmesh, src_simplify_simplify, src_remesh_remesh, src_atlas_generateatlas, src_bake [INFERRED 0.95]

## Communities (73 total, 2 thin omitted)

### Community 0 - "Image Codecs"
Cohesion: 0.05
Nodes (79): array, crc32_and_adler32_vectors, ImageFormat, SampleType, vector, Image, bytes, bytesPerPixel (+71 more)

### Community 1 - "Priority Queue and Heaps"
Cohesion: 0.05
Nodes (46): HeapOps, BasicPriorityQueue, heap_, liveCount_, nextVer_, ops_, present_, version_ (+38 more)

### Community 2 - "Verification Evidence"
Cohesion: 0.05
Nodes (55): Optima.Core.Heap (Lean executable kernel), OPTIMA_SANITIZERS build option, OPTIMA_WITH_LEAN build option, Controlled A/B Logs and Allocator Measurements, Allocator headroom, jemalloc, Measurement arena allocator, Never releasing memory is not a shortcut (+47 more)

### Community 3 - "Mesh File Options"
Cohesion: 0.12
Nodes (39): find, MeshLoadInfo, materials, warnings, MeshLoadOptions, pathHint, splitPrimitivesByMaterial, weldPositions (+31 more)

### Community 4 - "Lean Proofs"
Cohesion: 0.11
Nodes (37): Edge-collapse validity, Lazy-invalidation queue policy Q, Quadric error algebra, Audit.lean (axiom audit), Optima.Collapse.Proofs, collapse_duplicate, collapseMap_injOn_iff, collapseSet_card_eq_three_iff (+29 more)

### Community 5 - "Allocator Arena Shim"
Cohesion: 0.10
Nodes (35): allocate(), allocNoexcept(), arena_delete(), arena_delete_array(), arena_delete_array_nothrow(), arena_delete_array_sized(), arena_delete_nothrow(), arena_delete_sized() (+27 more)

### Community 6 - "Deterministic Math"
Cohesion: 0.12
Nodes (31): bitsToFloat(), feed(), main(), libm-free elementary functions, feed(), main(), sweep(), F (+23 more)

### Community 7 - "Mesh Attributes and Repair"
Cohesion: 0.10
Nodes (27): findAttribute, boundaryEdgeCount, WeldSettings, distance, onlyWithinMaterial, Index, Real, Mesh::addTriangle() (+19 more)

### Community 8 - "Unit Test Harness"
Cohesion: 0.09
Nodes (23): basic_push_pop_remove, damaged_files_never_yield_an_unusable_mesh, differential_lean_vs_native_and_oracle, gltf_accessors_and_node_trees_are_checked, gltf_material_index_is_checked, image_headers_are_checked_before_allocating, multithreaded_isolated_heaps, non_finite_positions_are_rejected_and_attributes_zeroed (+15 more)

### Community 9 - "Test and Tool Targets"
Cohesion: 0.18
Nodes (11): CMake target: optima_tests, vector, string, math, Tests README, One OPTIMA_TEST per property convention, floatFromBits(), sweepValue() (+3 more)

### Community 10 - "Vector Operations"
Cohesion: 0.17
Nodes (26): cross(), dot(), normalize(), triangleNormal(), Chart, cornerUv, h, px (+18 more)

### Community 11 - "Contributor Guidance"
Cohesion: 0.11
Nodes (27): CLAUDE.md (agent entry point), Evidence standard, Scaling limits, Handover session log, Implementation instructions, Code rules, Heap change procedure, Built to be handed over (+19 more)

### Community 12 - "Simplify Settings"
Cohesion: 0.08
Nodes (26): DeviationMode, SimplifySettings, colorImportance, deviationLimit, deviationMode, geometryImportance, hardAngleDegrees, maxDeviation (+18 more)

### Community 13 - "Edge Collapse Loop"
Cohesion: 0.10
Nodes (23): Index, Real, edgeKey(), EdgeRec, alive, cost, keepSecond, targetPos (+15 more)

### Community 14 - "Evidence Scripts"
Cohesion: 0.11
Nodes (15): grid(), main(), Returns (positions, uvs) of a (rings + 1) x (segments + 1) latitude/longitude gr, write_obj(), Evidence scripts README, DEBIAN_FRONTEND, repro_in_container.sh script, emit() (+7 more)

### Community 15 - "Math Primitives"
Cohesion: 0.13
Nodes (20): distance(), Index, Real, length(), lerp(), operator+(), SurfaceHit, t (+12 more)

### Community 16 - "JSON Pipelines"
Cohesion: 0.16
Nodes (17): atomic, Example pipeline (pipeline_suzanne.json), boolean, dump, number, string, resolvePath(), runPipeline() (+9 more)

### Community 17 - "BVH Build and Ties"
Cohesion: 0.16
Nodes (20): Lowest triangle index tie rule for BVH queries, boxDistanceSq(), BuildCtx, leafSize, ByCentroidAxis, axis, Index, Real (+12 more)

### Community 18 - "Documentation Map"
Cohesion: 0.14
Nodes (20): Changelog, optima.1 man page, Architecture, Data model: shared positions, per-corner streams, Lazy queue invalidation, One projection per bake (MappingImage), Simplify main flow, Documentation standard (+12 more)

### Community 19 - "Mesh Container"
Cohesion: 0.12
Nodes (16): Mesh, append, bounds, clear, compact, corner, ensureMaterials, flipOrientation (+8 more)

### Community 20 - "Quadrics"
Cohesion: 0.11
Nodes (17): closest_point_on_triangle, Quadric, a00, a01, a02, a11, a12, a22 (+9 more)

### Community 21 - "UV Conventions and Installation"
Cohesion: 0.15
Nodes (19): Top-left UV origin in Mesh, main(), runVariant(), V-up / V-down texture coordinate conversion, MeshFormat, vector, MeshSaveOptions, binary (+11 more)

### Community 22 - "BVH Queries"
Cohesion: 0.11
Nodes (16): Fn, forEachCandidate(), Index, Real, vector, MeshQuery, a_, b_ (+8 more)

### Community 23 - "JSON Values"
Cohesion: 0.12
Nodes (15): base64_roundtrip, pair, Json, getBool, getNumber, items, members, text (+7 more)

### Community 24 - "Lean Linking and Build Options"
Cohesion: 0.18
Nodes (19): lean_bundle.cmake, OPTIMA_FP_CONTRACT option, Symbol-localized Lean bundle on Linux, Reproducibility invariants, Verified kernel, Asset data flow: load, repair, reduce, atlas, bake, Principle: the same input gives the same bytes, Self-check questions (+11 more)

### Community 25 - "Platform Layer"
Cohesion: 0.12
Nodes (8): condition_variable, mutex, string, FileView::open(), hardwareThreads(), ThreadPool::parallelFor(), ThreadPool::ThreadPool(), thread

### Community 26 - "Baking"
Cohesion: 0.28
Nodes (17): Simplify, atlas, bake workflow, bakeAmbientOcclusion(), bakeColor(), bakeNormals(), bakeVertexColors(), buildUvRasterList(), FillMode, Real (+9 more)

### Community 27 - "Corner Attributes"
Cohesion: 0.12
Nodes (17): CornerAttribute, data, dim, name, Real, string, vector, NormalSettings (+9 more)

### Community 28 - "Release Notes and Fixes"
Cohesion: 0.15
Nodes (15): Release 0.1.0 (unreleased), Damaged input file hardening, GCC x86_64 remeshing byte fix, OBJ and PLY texture V conversion fix, Installation, optima CMake package (find_package), Static C++ runtime on Windows, CI job: windows (MSVC) (+7 more)

### Community 29 - "Blender Add-on"
Cohesion: 0.16
Nodes (12): find_optima(), glb_material_names(), menu(), OBJECT_OT_optima_reduce, OptimaPreferences, Create a reduced copy of the active mesh with optima, Material name of each primitive, which is the order of the slots Blender creates, Adds a reduced copy of `source` to the scene and returns it. (+4 more)

### Community 30 - "Thread Pool Internals"
Cohesion: 0.12
Nodes (17): exception_ptr, vector, ThreadPool::Impl, activeWorkers, cvDone, cvWork, errMu, firstErr (+9 more)

### Community 31 - "Rays and Vectors"
Cohesion: 0.15
Nodes (13): Ray, dir, origin, Vec3, x, y, z, closestPointOnTriangle() (+5 more)

### Community 32 - "BVH Oracle Tests"
Cohesion: 0.20
Nodes (15): bvh_layout_is_independent_of_thread_count, bvh_matches_bruteforce_closest_and_raycast, exact_ties_resolve_to_the_lowest_triangle_index, for_each_candidate_matches_bruteforce, addTriangle, build, isManifold, parallel_bvh_build_path_matches_bruteforce (+7 more)

### Community 33 - "Command Line"
Cohesion: 0.24
Nodes (14): Strict command-line validation, checkArguments(), Command, name, options, positionals, string, expectation() (+6 more)

### Community 34 - "Thread Pool"
Cohesion: 0.14
Nodes (13): function, Impl, ThreadPool, impl_, parallelFor, parallelIndex, parallelRegions, threads_ (+5 more)

### Community 35 - "Mesh Topology"
Cohesion: 0.22
Nodes (8): Index, Topology, enclosedVolume, eulerCharacteristic, kNone, opposite, vertexEdge, computeStats()

### Community 36 - "Engine Import Checks"
Cohesion: 0.22
Nodes (9): OptimaVerify, DCC / Game-Engine Round-Trip Verification README, Autodesk Maya, OPTIMA_<TOOL> OK verdict lines, Suzanne verification asset set, OptimaVerify.uproject, import_first(), main() (+1 more)

### Community 37 - "Remesh Settings"
Cohesion: 0.14
Nodes (14): HoleFilling, RemeshSettings, geometricalAccuracy, holeFilling, maxDerivedOnScreenSize, maxDeviation, maxTriangleCount, onScreenSize (+6 more)

### Community 38 - "Simplify Results"
Cohesion: 0.14
Nodes (14): SimplifyResult, collapses, deviationStopped, maxDeviation, origin, queueImplementation, rejectedByDeviation, rejectedByLock (+6 more)

### Community 39 - "Agent Profile"
Cohesion: 0.15
Nodes (14): Agent profile, Multi-agent delegation rules, Performance measurement protocol, Stop-and-ask actions, Mandatory testing matrix, Validate at trust boundaries, Untrusted input rules, Engineering philosophy (+6 more)

### Community 40 - "CMake Targets"
Cohesion: 0.24
Nodes (13): CMakeLists.txt (build definition), CMake target: optima static library, CMake target: optima_bench, CMake target: optima_cli, CMake target: optima_lean_core, CMake package optima::optima, OPTIMA_WITH_LEAN option, Lean heap C API (Api.lean) (+5 more)

### Community 41 - "LOD Levels"
Cohesion: 0.17
Nodes (12): Real, LodLevel, maxDeviation, onScreenSize, triangleCount, triangleRatio, LodLevelOutput, info (+4 more)

### Community 42 - "glTF Loading"
Cohesion: 0.21
Nodes (9): C4 Percent-encoded glTF buffer names, L6 glTF feature limits, base64Decode(), Index, indexFromNumber(), loadGltfCommon(), Mat4, m (+1 more)

### Community 43 - "Mesh Statistics"
Cohesion: 0.15
Nodes (13): Index, Real, Stats, boundaryEdges, bounds, enclosedVolume, eulerCharacteristic, hasNormals (+5 more)

### Community 44 - "Unity LOD Helper"
Cohesion: 0.23
Nodes (6): Unity LODGroup prefab, string, OptimaLods, float, MenuItem, Object

### Community 45 - "Unreal LOD Helper"
Cohesion: 0.27
Nodes (11): optima with Unreal Engine, glTF to Unreal 100x unit scaling, Nanite fallback mesh triangle count, pythonscript commandlet lacks editor subsystems, Unreal Engine, When to use optima instead of Nanite, import_mesh(), import_with_lods() (+3 more)

### Community 46 - "CPU Features"
Cohesion: 0.17
Nodes (11): CpuFeatures, avx2, avx512f, neon, sse2, sse41, ssse3, MemoryInfo (+3 more)

### Community 47 - "Symmetry Settings"
Cohesion: 0.18
Nodes (11): Real, vector, SymmetrySettings, autoDetect, axis, keep, offset, tolerance (+3 more)

### Community 48 - "Benchmarks"
Cohesion: 0.29
Nodes (7): benchPool(), benchQueue(), PriorityQueueBackend, main(), makeSphere(), Samples, v

### Community 49 - "Mapping Image"
Cohesion: 0.20
Nodes (9): Index, MappingImage, bary, height, reset, sampleSource, sourcePoint, triangle (+1 more)

### Community 50 - "Math Tests"
Cohesion: 0.22
Nodes (9): acos_matches_the_c_library_and_is_monotonic, exp_log_pow_and_cbrt_match_the_c_library, results_are_fixed_bit_patterns, sin_and_cos_match_the_c_library, bitsOfFloat(), floatTolerance(), Hash, h (+1 more)

### Community 51 - "Atlas Settings"
Cohesion: 0.20
Nodes (10): ChartMode, AtlasSettings, allowRotation, gutter, height, maxStretch, mode, seedLimit (+2 more)

### Community 52 - "CI Workflows"
Cohesion: 0.22
Nodes (10): OPTIMA_SANITIZERS option (ASan+UBSan, TSan), CI workflow, CI job: unix (Linux x86_64 and arm64, macOS; verify and build), CI job: lint, Proofs workflow, Proofs job: axiom audit, Continuous integration overview, V3 Continuous integration gap (+2 more)

### Community 53 - "Bounding Boxes"
Cohesion: 0.38
Nodes (4): AABB, mn, mx, MeshQuery::triangleOverlapsBox()

### Community 54 - "UV Rasterization"
Cohesion: 0.20
Nodes (10): Index, ProcTriUv, maxX, maxY, minX, minY, tri, uv0 (+2 more)

### Community 55 - "Pipeline Tests"
Cohesion: 0.22
Nodes (9): atlas_mapping_and_bakers, atlas_regenerate_bounds_stretch_and_covers_every_triangle, mappedCount, build, lod_chain_and_thread_pool, normal_map_green_points_up_in_the_image, remesh_watertight_manifold, simplify_ratio_deviation_locks_and_symmetry (+1 more)

### Community 56 - "Toolchain Constraints"
Cohesion: 0.25
Nodes (8): Pinned Lean toolchain (core/lean-toolchain), No dependencies in the native build, Project context, Project constraints, Non-goals, Target users, Feature gaps, R6 As-rigid-as-possible UV relaxation

### Community 58 - "Normal Map Conventions"
Cohesion: 0.32
Nodes (8): Normal map green-up convention, optima with Unity, com.unity.cloud.gltfast package, FBX not read by optima, Unity, Green-down normal maps via --flip-green, Green-up normal map convention, flipGreen

### Community 59 - "Blender Guide"
Cohesion: 0.29
Nodes (6): optima with Blender, Blender, Non-Color colour space for normal maps, World-coordinate output moves object origin, baked_material(), V9 Other tool versions and systems

### Community 60 - "Atlas Results"
Cohesion: 0.25
Nodes (8): AtlasResult, charts, fillRatio, fits, mappedTriangles, maxStretch, meanStretch, seconds

### Community 61 - "File Views"
Cohesion: 0.25
Nodes (5): FileView, handle_, open, D5 Huge pages and memory-mapped input, adviseHugePages()

### Community 62 - "Remesh Results"
Cohesion: 0.25
Nodes (8): Index, RemeshResult, gridSize, sealedVoxels, seconds, trianglesAfterReduction, trianglesExtracted, voxelSize

### Community 63 - "JSON Parser"
Cohesion: 0.32
Nodes (4): JsonParser, len, pos, s

### Community 64 - "Projection Settings"
Cohesion: 0.33
Nodes (7): MappingSettings, projection, searchDistance, supersample, ProjectionMode, buildMappingImage(), buildMappingImageFromOrigin()

### Community 65 - "Pipeline Runner"
Cohesion: 0.29
Nodes (6): string, PipelineRunResult, error, ok, reportJson, io

### Community 66 - "Voxel Remeshing"
Cohesion: 0.43
Nodes (6): closestPoint, triangleOverlapsBox, vector, dilateOrErode(), gridIdx(), remesh()

### Community 67 - "Vertex Welding Grid"
Cohesion: 0.29
Nodes (5): CellHash, CellKey, x, y, z

### Community 68 - "Isolated: BakeSettings"
Cohesion: 0.33
Nodes (6): BakeSettings, dilation, fill, outputSRGB, supersample, FillMode

### Community 69 - "Isolated: OrientationReport"
Cohesion: 0.40
Nodes (5): OrientationReport, components, flippedTriangles, openEdges, fixOrientation()

### Community 70 - "Isolated: Rect"
Cohesion: 0.40
Nodes (5): Rect, h, w, x, y

### Community 71 - "Isolated: main()"
Cohesion: 0.40
Nodes (5): main(), Case, name, next, suite

## Knowledge Gaps
- **324 isolated node(s):** `v`, `name`, `positionals`, `options`, `cls` (+319 more)
  These have ≤1 connection - possible missing edges or undocumented components.
- **2 thin communities (<3 nodes) omitted from report** — run `graphify query` to explore isolated nodes.

## Suggested Questions
_Questions this graph is uniquely positioned to answer:_

- **Why does `Mesh` connect `Mesh Container` to `Mesh File Options`, `Mesh Attributes and Repair`, `Unit Test Harness`, `Test and Tool Targets`, `Vector Operations`, `Edge Collapse Loop`, `JSON Pipelines`, `BVH Build and Ties`, `Documentation Map`, `UV Conventions and Installation`, `BVH Queries`, `JSON Values`, `Baking`, `Corner Attributes`, `Rays and Vectors`, `BVH Oracle Tests`, `Thread Pool`, `Mesh Topology`, `LOD Levels`, `glTF Loading`, `Symmetry Settings`, `Benchmarks`, `Projection Settings`, `Voxel Remeshing`, `Isolated: OrientationReport`?**
  _High betweenness centrality (0.140) - this node is a cross-community bridge._
- **Why does `Architecture` connect `Documentation Map` to `Image Codecs`, `Priority Queue and Heaps`, `Mesh File Options`, `Deterministic Math`, `Mesh Attributes and Repair`, `Vector Operations`, `Contributor Guidance`, `Edge Collapse Loop`, `JSON Pipelines`, `BVH Build and Ties`, `Lean Linking and Build Options`, `Platform Layer`, `Baking`, `Rays and Vectors`, `Command Line`, `Thread Pool`, `Agent Profile`, `CMake Targets`, `Voxel Remeshing`?**
  _High betweenness centrality (0.113) - this node is a cross-community bridge._
- **Why does `simplify()` connect `Vector Operations` to `Verification Evidence`, `Lean Proofs`, `Mesh Attributes and Repair`, `Unit Test Harness`, `Contributor Guidance`, `Simplify Settings`, `Edge Collapse Loop`, `Math Primitives`, `JSON Pipelines`, `Documentation Map`, `Mesh Container`, `Quadrics`, `Lean Linking and Build Options`, `Baking`, `Command Line`, `Simplify Results`, `LOD Levels`, `Symmetry Settings`, `Benchmarks`, `Bounding Boxes`, `Pipeline Tests`, `Voxel Remeshing`?**
  _High betweenness centrality (0.113) - this node is a cross-community bridge._
- **Are the 22 inferred relationships involving `OPTIMA_TEST()` (e.g. with `.expand()` and `normalize()`) actually correct?**
  _`OPTIMA_TEST()` has 22 INFERRED edges - model-reasoned connections that need verification._
- **What connects `v`, `name`, `positionals` to the rest of the system?**
  _324 weakly-connected nodes found - possible documentation gaps or missing edges._
- **Should `Image Codecs` be split into smaller, more focused modules?**
  _Cohesion score 0.05306217858812529 - nodes in this community are weakly interconnected._
- **Should `Priority Queue and Heaps` be split into smaller, more focused modules?**
  _Cohesion score 0.05163511187607573 - nodes in this community are weakly interconnected._