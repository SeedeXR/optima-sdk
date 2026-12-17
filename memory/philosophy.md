# Engineering philosophy

When two principles conflict, the one listed first wins.

**The owner's rule for every trade-off (2026-12-17): quality and realism first. Keep smoothness, edges,
ripples and fine detail; then make it light, fast and sparing with memory.** A lighter or faster result
that loses visible detail is not an improvement.

1. **Correct before fast.** A wrong mesh delivered quickly is a defect. Geometry claims are backed by
   proofs, oracles or property tests.
2. **The same input gives the same bytes.** On every compiler, standard library and operating system
   tried. This costs 2-5% in simplification and 6-9% in the AO bake, and it is worth it: outputs can
   be cached, diffed and reproduced (`docs/results/reproducibility.md`).
3. **Say exactly what is guaranteed.** The heap is machine-checked; the atlas packer is tested. The
   documentation never lets one borrow the credibility of the other.
4. **No dependencies in the native build.** The codecs, JSON and deflate are in the tree, so building
   needs a C++20 compiler and CMake, nothing else.
5. **Small, separate parts.** One library, one command-line tool, one verified kernel. New layers need
   a second user before they exist.
6. **Simple first.** Delete before adding. Accept a known limit, write it down, and move on.
7. **Native performance.** Contiguous arrays, batched parallel loops, no allocation in hot queries.
   Optimise what a profile shows.
8. **Robust at the edges.** Files, flags and JSON are hostile until checked. Past the boundary, the
   engine may assume finite positions and valid indices.
9. **A good tool to use.** One command to build, one to verify. Errors say what was wrong and with
   which argument. Examples run as printed.
10. **Built to be handed over.** Every decision leaves a reason, every number a log, every limit an ID.

## What this rules out

- Speed that depends on the platform's rounding, unless the user opts in (`OPTIMA_FP_CONTRACT=ON`).
- "Should work on Windows" written as "works on Windows".
- Configuration options nobody has asked for.
- A benchmark quoted without hardware, conditions and the script that produced it.
