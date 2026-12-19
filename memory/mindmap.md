# Mind map

```mermaid
mindmap
  root((optima))
    Engine
      mesh
        weld, normals, orientation
        validate
      simplify
        quadrics
        priority queue
        symmetry, locks, deviation
      remesh
        voxels, hole filling
      atlas
        charts, packing
      bake
        normal, AO, colour
        LOD chains
      io and image
        OBJ PLY STL glTF GLB
        PNG TGA BMP
    Verified
      core: Lean heap
      proofs: 35 theorems
      Audit.lean
    Interfaces
      CLI optima
      JSON pipelines
      CMake package
      Blender, Unity, Unreal helpers
    Quality
      unit and property tests
      CLI and consumer tests
      ASan UBSan TSan
      reproducibility matrix
    Delivery
      scripts/build
      scripts/verify
      GitHub workflows
      manual page, guides, video
```

## Where is it

| I need | Look in |
|---|---|
| Public API | `include/optima/` (`optima.h` includes all) |
| Engine code | `src/` |
| Command-line options | `cli/main.cpp`, `man/optima.1` |
| Verified heap, proofs | `core/Optima/Core/Heap.lean`, `proofs/Optima/` |
| Build rules | `CMakeLists.txt`, `cmake/` |
| Build, package, verify | `scripts/` |
| Tests | `tests/` (C++), `tests/cli_test.cmake`, `tests/consumer/` |
| Benchmarks | `benches/bench_main.cpp`, logs in `docs/results/` |
| Evidence and the scripts behind it | `docs/verification.md`, `docs/results/` |
| User guides | `docs/installation.md`, `docs/blender.md`, `docs/unity.md`, `docs/unreal.md` |
| Tool integrations | `examples/`; the Blender extension in `plugins/blender/`, the Unity package in `plugins/unity/`, the Unreal plugin in `plugins/unreal/` (tests: `plugins/*/tests/run.sh`) |
| Agent and project notes | `memory/` |
| Generated knowledge graph | `graphify-out/` (only `GRAPH_REPORT.md` is committed) |

## Data flow

```mermaid
flowchart LR
    A[heavy mesh] --> B[load and check] --> C[repair] --> D[simplify or remesh] --> E[atlas] --> F[bake] --> G[mesh + PNG maps]
    B -. original kept for baking .-> F
```

## What moves together

| If you change | Also update |
|---|---|
| A CLI option | help text, option table in `main.cpp`, `man/optima.1`, `tests/cli_test.cmake` |
| A pipeline key | `pipeline.cpp`, `man/optima.1` (PIPELINE FILES) |
| A public header | `tests/consumer/`, `CHANGELOG.md` |
| OBJ reading or writing (`usemtl`, `vt`, `vn`, the `lod` names) | `plugins/unity/com.seedexr.optima/Editor/ObjMesh.cs`, then `plugins/unity/tests/run.sh` |
| The heap | `core/`, `proofs/`, native heap in `verified.cpp`, `tests/test_queue.cpp` |
| Anything that changes output bytes | fixed hashes in tests, `docs/results/`, `CHANGELOG.md` |
| The version | Only `VERSION`, with `scripts/version.py <new>`; it updates and checks the rest |
