# Tests

```bash
scripts/verify.sh --quick             # build and run everything below, from scratch
ctest --test-dir build                # run again without rebuilding
build/optima_tests mesh.              # tests whose name starts with "mesh."
```

| ctest name | File | What it protects |
|---|---|---|
| `unit.queue` | `test_queue.cpp` | Both heaps against each other and a `std::map`, 40,000 random operations; threads |
| `unit.math` | `test_math.cpp` | Quadrics, closest point, ray against triangle |
| `unit.fpmath` | `test_fpmath.cpp` | Accuracy and fixed bit patterns of `acos`, `sin`, `cos`, `exp`, `log`, `pow`, `cbrt` |
| `unit.image` | `test_image.cpp` | PNG, TGA, BMP, deflate, checksums |
| `unit.io` | `test_io.cpp` | JSON, base64, mesh formats, direction of V |
| `unit.mesh` | `test_mesh_spatial.cpp` | Topology, orientation, welding, seams |
| `unit.spatial` | `test_mesh_spatial.cpp` | BVH against brute force, independence of the thread count, ties |
| `unit.pipeline` | `test_pipeline.cpp` | Simplify, remesh, atlas, bakes, LOD chain, green channel |
| `unit.robust` | `test_robust.cpp` | Hostile and damaged files |
| `cli` | `cli_test.cmake` | Every command, exit codes, refusal of mistakes, exact output bytes |
| (in `verify.sh`) | `consumer/` | The installed package from a separate project |

Conventions: one `OPTIMA_TEST(suite, what_must_hold)` per property; random input comes from a fixed
seed; a bug fix adds a test that fails without it. When output bytes change on purpose, put the hashes
the `cli` test prints into `cli_test.cmake` and say so in `CHANGELOG.md`.
