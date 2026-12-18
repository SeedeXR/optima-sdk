# Architecture

## 1. System view

```mermaid
flowchart LR
    user([User or build job]) --> cli[cli/main.cpp<br/>optima]
    app([C++ application]) --> api
    cli --> api[include/optima/*.h<br/>public API]
    cli --> pipe[pipeline.cpp<br/>JSON stages]
    pipe --> api
    api --> io[io.cpp, image.cpp<br/>codecs, JSON]
    api --> geo[mesh, simplify, remesh,<br/>atlas, bake]
    geo --> spatial[spatial.cpp<br/>BVH]
    geo --> pq[report.h PriorityQueue]
    geo --> plat[platform.cpp<br/>threads, files, memory]
    geo --> fp[fpmath.cpp, math.cpp]
    pq --> shim[verified.cpp<br/>C ABI optima_pq_*]
    shim --> native[native C++ heap]
    shim --> lean[core/ Lean 4 heap<br/>compiled to C]
    proofs[proofs/] -. proves .-> lean
```

One static library (`optima`), one executable (`optima_cli`, installed as `optima`), one test binary
and one benchmark binary. There is no server, database or network access; all state is in memory and
in the files named on the command line.

## 2. Modules

| Module | Public header | Responsibility | Depends on |
|---|---|---|---|
| `mesh.cpp` | `mesh.h` | Mesh container, topology, weld, T-junctions, seams, normals, orientation, validation | math, fpmath |
| `math.cpp` | `math.h` | Vectors, AABB, quadrics, closest point, ray-triangle | - |
| `fpmath.cpp` | `fpmath.h` | `acos sin cos exp log pow cbrt` with fixed bit patterns | - |
| `spatial.cpp` | `spatial.h` | BVH build and queries, sampled Hausdorff distance | math, platform |
| `simplify.cpp` | `simplify.h` | Quadric edge collapse | mesh, spatial, report |
| `remesh.cpp` | `simplify.h` | Voxel remeshing, then reduction; interior removal on the same grid, hidden-triangle removal by rays | spatial, simplify |
| `atlas.cpp` | `bake.h` | Charts, stretch, packing | mesh |
| `cards.cpp` | `cards.h` (internal) | Finds leaf cards, keeps some and enlarges them | mesh |
| `flat_map.h` | internal | Hash map in one array for the simplifier | |
| `bake.cpp` | `bake.h` | Texel mapping, normal, AO and colour bakes, LOD chains | spatial, image, simplify |
| `image.cpp` | `image.h` | PNG, TGA, BMP, deflate and inflate | - |
| `materials.cpp` | `bake.h` | All materials of a source as one set of images for new UVs | mesh, spatial, image, io |
| `jpeg.cpp` | `image.h` | Reads JPEG, baseline and progressive, in whole numbers only | - |
| `exr.cpp` | `image.h` | Reads and writes OpenEXR: half and float, uncompressed or ZIP, scanline | deflate in image.cpp |
| `capi.cpp` | `optima_c.h` | The C interface of `liboptima_c`, for `bindings/python` and `bindings/dotnet` | pipeline, io |
| `fbx.cpp` | `fbx.h` (internal) | FBX through the Autodesk SDK, only with `OPTIMA_FBX_SDK`; a message otherwise | mesh, io, image |
| `io.cpp` | `io.h` | JSON, OBJ, PLY, STL, glTF, GLB | mesh |
| `pipeline.cpp` | `pipeline.h` | JSON pipeline runner | everything above |
| `report.cpp` | `report.h` | Queue template, statistics and platform JSON | verified, io |
| `verified.cpp` | `verified.h` | C ABI for both heaps, Lean runtime start-up per thread | Lean runtime (optional) |
| `platform.cpp` | `platform.h` | Thread pool, CPU features, memory, file views | OS |

## 3. Data model

`Mesh` holds shared `positions`, three `indices` per triangle, an optional `materials` id per triangle,
and named per-corner streams (`normal` 3, `uv` 2, `color` 4). Seams are expressed by corners that share
a vertex and differ in value, so welding positions never loses attributes.

`MappingImage` stores, per texel, the source triangle and barycentric coordinates. Every baker reads it,
so projection happens once per bake.

## 4. Main flow: simplify

1. Decode the file. The decoder rejects non-finite positions and out-of-range indices.
2. Weld coincident positions (CLI: glTF, GLB and STL).
3. Build per-vertex quadrics in double precision, plus boundary and seam planes.
4. Push every edge with an order-preserving 64-bit key (`priorityKeyOf`).
5. Pop the cheapest live edge. Reject it when it would mirror a triangle, break the link condition,
   flip a normal, move a locked vertex or exceed the deviation limit.
6. Collapse, update neighbours, push new generations. Old entries die lazily when popped.
7. Stop at the target, recompute normals, encode.

## 5. The verified kernel

`core/` is compiled by Lake to C, then linked. The C ABI passes ownership: `push` and `pop` consume
their handle and return a new one, so Lean can update arrays in place. `BasicPriorityQueue` adds lazy
invalidation, whose policy is proved as `Q` in `proofs/Optima/Heap/Proofs.lean`.

| Platform | How the Lean runtime is linked |
|---|---|
| macOS | Static archives against the system libc++ |
| Linux | One relocatable object with all but 19 symbols made local (`cmake/lean_bundle.cmake`) |
| Windows, cross builds | Not supported; native heap |

## 6. Concurrency

`platform::ThreadPool` runs batched index ranges. BVH build and texel work are parallel; the result
does not depend on the thread count. Queries on `MeshQuery` are read-only and thread-safe. A `Mesh` or
a queue belongs to one thread at a time. Simplification itself is sequential.

## 7. Reproducibility invariants

- Hash maps are never iterated on the output path.
- Every sort key is a total order, with ties resolved by index.
- `-ffp-contract=off` is a public compile option of the target.
- Float functions come from `fpmath`, not from the C library.

## 8. Security

Untrusted input enters through `loadMesh`, `loadImage`, `parseJson` and the command line.

| Rule | Enforced in |
|---|---|
| A size read from a file is bounded by the bytes actually present before it is allocated | `io.cpp`, `image.cpp` |
| Meshes leaving a decoder have finite positions and valid indices | `loadMesh` |
| Nesting and node depth are limited; a glTF node has one parent | `parseJson`, `loadGltfCommon` |
| Unknown options and malformed numbers are errors | `cli/main.cpp` |

A `.gltf` file may name external buffers next to it; the loader opens the path it is given. Do not run
`.gltf` files from untrusted sources with access to private files. Prefer `.glb`.

## 9. Build and distribution

`CMakeLists.txt` defines everything. `cmake --install` of a native build produces
`bin/ lib/ include/ share/man/` and a CMake package (`optima::optima`). A Lean-linked build installs
the executable and manual only, because its library refers to archives inside the Lean toolchain.

## 10. Scaling limits

| Limit | Cause |
|---|---|
| 2^32 vertices and triangles | 32-bit indices |
| Simplification is single-threaded | `R5` |
| Voxel remeshing grows with the cube of the resolution | dense grid |
