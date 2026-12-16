# Evidence scripts

For everyday checks use [`scripts/verify.sh`](../../../scripts/verify.sh). The scripts here are slower
and reproduce the recorded measurements.

The scripts that produced the logs stored next to this directory. They take the `optima`
source directory as their first argument (default: the repository three levels up) and write
their logs to a directory you choose.

| Script | Runs on | Produces |
|---|---|---|
| `macos_verify.sh` | macOS | Deletes and rebuilds `build-lean`, `build`, `build-asan`, `build-tsan` from scratch and runs the test suite in each. |
| `linux_verify.sh` | any host with Docker | Starts a fresh `debian:bookworm-slim` container and runs `linux_verify_in_container.sh` in it: Linux native build, tests and benchmark; Linux ASan + UBSan; Windows x86_64 cross-compile with MinGW-w64 (default and `-static`); Linux Lean-linked build, tests and benchmark. Writes `final_pass.log` and `bench_linux_*.txt`. |
| `linux_ab.sh` | any host with Docker | Runs one single-variable experiment (`compiler`, `stdlib`, or `allocator`) through `linux_ab_in_container.sh` and writes the raw `optima_bench` logs of both rounds. |
| `reproducibility.sh` | macOS or Linux, with Docker | Builds the native backend on the host and, through `repro_in_container.sh`, with GCC, Clang and Clang + libc++ on Debian; runs `repro_stages.sh` on the meshes from `make_test_mesh.py` under each and prints which outputs have the same sha256 (`28 identical, 0 different` for the stored run). `EXTRA_CXXFLAGS` adds one compiler flag to every toolchain; `--no-docker` runs the host build only. |
| `allocator_headroom.sh` | macOS or Linux (in a container for Linux) | Builds one CLI and runs it under the system allocator, the measurement arena in `allocator/arena_shim.cpp`, the same arena told to release nothing, and on Linux tcmalloc and jemalloc, over several rounds on a one-million-triangle mesh with the variants rotating from round to round. Reports the simplification time, the peak resident set size and (Linux) the page faults per allocator, and checks that all variants write the same bytes. |
| `allocator_profile_macos.sh` | macOS | Samples the same simplification under the system allocator and under the arena with `sample` and lists the allocator's leaf functions with their share of the samples. Takes the two binaries that `allocator_headroom.sh` leaves in its output directory. |
| `atlas_weld_ab.cpp` | macOS or Linux | A program, not a script: loads one glTF or OBJ file with and without welding coincident positions and runs the same atlas settings on both. Prints charts, fill, stretch and time (build command in its header). |

Requirements: CMake 3.21 or newer, Ninja, a C++20 compiler, Docker for the `linux_*.sh`
wrappers and `reproducibility.sh`, and elan with the toolchain pinned in
`core/lean-toolchain` for the Lean-linked configurations. The Linux wrappers download the
Lean toolchain into a cache directory (`$TMPDIR/optima_elan_cache` by default) that they reuse
between runs; the experiments need no Lean at all.

```bash
cd docs/results/scripts
./macos_verify.sh                                  # four macOS configurations
./linux_verify.sh                                  # Linux + Windows pass, logs in $TMPDIR/optima_linux_out
./linux_ab.sh allocator                            # one experiment, logs in $TMPDIR/optima_linux_ab
./linux_ab.sh compiler /path/to/optima /tmp/ab_out # explicit source and output directories
./reproducibility.sh                               # 4-toolchain output comparison, logs in $TMPDIR/optima_repro
./allocator_headroom.sh                            # allocator cost on this host, needs python3 for the mesh
./allocator_headroom.sh /path/to/optima /tmp/ah out/sphere.obj 7
./allocator_profile_macos.sh /tmp/ah/optima_system /tmp/ah/libarena.dylib /tmp/ah/input/sphere.obj /tmp/ah/profile.txt
```

The allocator experiment on Linux needs `g++ cmake make time libjemalloc2 libtcmalloc-minimal4`
in the container and an input mesh (generate one first with
`python3 -I make_test_mesh.py <dir> 1024 512`). Let the script build inside the container: an
executable produced on a directory shared from the host cannot always be run inside the
container, so the output directory is `/tmp/allocator_out` here and only the logs are copied to
the shared directory.

```bash
mkdir -p /tmp/ah
docker run --rm -v /path/to/optima:/src:ro -v "$PWD":/scripts:ro -v /tmp/ah:/out -v /tmp/mesh:/input:ro \
    debian:bookworm-slim bash -c 'apt-get update -qq && apt-get install -y -qq g++ cmake make time libjemalloc2 libtcmalloc-minimal4 \
    && bash /scripts/allocator_headroom.sh /src /tmp/allocator_out /input/sphere.obj 5; cp /tmp/allocator_out/*.txt /out/' \
    > /tmp/ah/allocator_headroom_linux.txt
```

Nothing is installed on the host: every Linux step runs in a container that mounts the source
tree read-only and is removed afterwards. Each script returns the exit status of its last
command; the verdicts are in the lines it prints (`PASSED 30 passed, 0 failed`, `warnings=0`).
