# Implementation instructions

## 1. Layout

```text
include/optima/   public API, one header per area
src/              engine, one .cpp per area, no third-party code
cli/              the optima command
core/             Lean 4 heap compiled to C (no Lean dependencies)
proofs/           Lean proofs and the axiom audit (needs Mathlib)
cmake/            build helpers and the package config template
tests/            C++ tests, CLI test, package consumer test
benches/          benchmark harness
examples/         JSON pipeline and Blender, Unity, Unreal helpers
man/              manual page
scripts/          build, package, verify
docs/             guides, verification report, recorded evidence
memory/           agent and project notes
```

Commit sources, documentation, recorded logs and the two demo media files. Never commit `build*/`,
`dist/`, `.lake/`, `graphify-out/` (except `GRAPH_REPORT.md`), binaries or generated meshes.

## 2. Build, test, package

```bash
scripts/build.sh                 # macOS, Linux: build, test, package into dist/
scripts/build.ps1                # Windows: the same
scripts/verify.sh --quick        # native build, every test, package check, manual page
scripts/verify.sh                # adds the Lean build, ASan+UBSan and TSan; before every push
scripts/verify.sh --proofs       # adds the proof build and axiom audit; after editing core/ or proofs/
build/optima_tests mesh.         # run the tests whose name starts with "mesh."
```

## 3. Code rules

- C++20 without compiler extensions. Zero warnings with `-Wall -Wextra -Wpedantic` and MSVC `/W4`.
- 4-space indent, `camelCase` functions, `PascalCase` types, `kConstant`, `member_` for private data.
- Public functions report failure through a return value and an error string. Exceptions are for
  programming errors and out-of-memory; they never leave `main`.
- Output path: no iteration over hash maps, no sort without a full tie-break, no `std::` float
  trigonometry, exponentials or powers (use `optima::fp`).
- A count or offset read from a file is checked against the bytes present before it is used.
- Comments give the reason, not a paraphrase of the code.
- No third-party dependency in the native build.

## 4. Changing the engine

1. Write the failing test first.
2. Fix the shared path, not one caller.
3. Compare output bytes before and after with `docs/results/scripts/repro_stages.sh`. If they change on
   purpose, say so in `CHANGELOG.md` and re-record `docs/results/`.
4. Run `scripts/verify.sh`.

Changing the heap: edit `core/Optima/Core/Heap.lean`, then the native twin in `src/verified.cpp`, then
the proofs. `lake exe audit` must still report 30 theorems on the three standard axioms.

## 5. Testing strategy

| Layer | Runs as | Protects |
|---|---|---|
| Unit, property, oracle | `ctest -R unit` (one entry per suite) | Engine behaviour |
| Malformed input | suite `robust` | Decoders against hostile files |
| CLI | `ctest -R cli` | Commands, exit codes, option checks |
| Package | `scripts/verify.sh` with `tests/consumer/` | Install tree, `find_package`, same bytes as the CLI |
| Sanitizers | `scripts/verify.sh` | Memory errors, undefined behaviour, races |
| Reproducibility | `docs/results/scripts/reproducibility.sh` | Same bytes across toolchains |

## 6. Optimisation

Measure first with `optima_bench`, change one variable, alternate builds in one session, quote minima,
store the log in `docs/results/`. Simplification of large meshes is limited by the allocator (`D1`),
baking by ray casts (`R4`).

## 7. Continuous integration

| Workflow | Runs on | Does |
|---|---|---|
| `ci.yml` | Push to `main`, pull requests | Lint; `scripts/verify.sh` and `scripts/build.sh` on Linux x86_64, Linux arm64 and macOS arm64; `scripts/build.ps1` on Windows. Recorded hashes check for the same bytes everywhere |
| `proofs.yml` | Changes in `core/` or `proofs/`, manual | Proof build and axiom audit |
| `release.yml` | Tag `v*` | Builds packages on every platform and attaches them to a draft release |

CI calls the scripts in `scripts/`, so a failure can be repeated locally with one command.

## 8. Release

1. `scripts/version.py 0.2.0` sets `VERSION` and every file that repeats it; date the `CHANGELOG.md` entry.
2. `scripts/verify.sh --proofs`.
3. Merge to `main`, wait for CI, then tag: `git tag "v$(cat VERSION)" && git push origin "v$(cat VERSION)"`. The release
   workflow refuses a tag that differs from `VERSION`.
4. Review the draft release and publish it.

## 9. Git

Branch from `main`, one topic per branch, imperative subject line, and the reason in the body. Review
the diff for correctness and for needless complexity before pushing.
