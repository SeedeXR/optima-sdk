# Project context

## Vision

A small, open, dependable geometry-optimisation SDK: give it a heavy mesh, get back a light one with
UVs and baked maps, with the same bytes on every platform, and a simplifier whose priority queue is
formally verified.

## Objectives

| Objective | Measure | Status (2026-12-17) |
|---|---|---|
| Reduce, remesh, unwrap, bake, build LODs | CLI and library cover all five | Done |
| Verified kernel | 30 audited theorems, standard axioms only | Done, checked on macOS |
| Reproducible output | 28 of 28 files identical across 4 toolchains | Done for arm64 macOS and Linux |
| Cross-platform | Tests pass on macOS, Linux and Windows | Done, checked on every change |
| Usable in production tools | Import checked in Blender, Maya, Unity, Unreal | Done on macOS arm64 |
| Installable SDK | `find_package(optima)` works from an install tree | Done (`tests/consumer`) |

## Deliverables

`liboptima` and headers, the `optima` command-line tool with a manual page, the Lean core and its
proofs, build and verification scripts, documentation for installation and for Blender, Unity and
Unreal Engine, and recorded evidence for every performance and correctness claim.

## Users

- **Technical artists**: run the CLI or the Blender, Unity and Unreal helpers on assets.
- **Pipeline engineers**: run JSON pipelines in batch jobs and rely on exit codes and stable bytes.
- **C++ developers**: link the library.
- **Researchers**: study the verified kernel and repeat the measurements.

## Constraints

- C++20, CMake 3.21 or newer, no third-party libraries in the native build.
- Lean is pinned in `core/lean-toolchain`; the Lean-linked build supports macOS and Linux only.
- MIT licence. No third-party vendor code or names. One format needs a library with a licence of its own: FBX, which only
  works when the builder supplies the SDK (`OPTIMA_FBX_SDK`, owner, 2026-12-17). Nothing of it goes into the repository or
  the releases.
- Triangles only, 32-bit indices, 32-bit float positions.

## Not goals

Interactive editing, rendering, animation and skinning, USD support, GPU execution. Each needs
a decision before work starts. See the feature gaps in `todo.md`.

## How a change is judged

Correct (tests and, for the heap, proofs), reproducible (bytes unchanged, or the change is announced),
measured, documented, and smaller than the alternative.
