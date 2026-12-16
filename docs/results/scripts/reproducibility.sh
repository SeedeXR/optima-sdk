#!/bin/bash
# Cross-toolchain reproducibility check. Builds the native optima on this host (macOS or
# Linux) and, through Docker, with three more toolchains (GCC, Clang, Clang + libc++ on
# Debian), runs repro_stages.sh on generated test meshes under each, and reports which
# outputs are byte-identical.
#
# Usage: reproducibility.sh [<optima source dir>] [<work dir>] [--no-docker]
# Env:    EXTRA_CXXFLAGS  extra compiler flags, applied to every toolchain (for single-variable
#                        experiments such as EXTRA_CXXFLAGS="-ffp-contract=off")
# Needs: cmake, ninja or make, a C++20 compiler, python3, and Docker unless --no-docker.
set -uo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ARGS=()
USE_DOCKER=1
for a in "$@"; do
    [ "$a" = "--no-docker" ] && USE_DOCKER=0 || ARGS+=("$a")
done
SRC="$(cd "${ARGS[0]:-$HERE/../../..}" && pwd)"
WORK="${ARGS[1]:-${TMPDIR:-/tmp}/optima_repro}"
EXTRA="${EXTRA_CXXFLAGS:-}"
rm -rf "$WORK"
mkdir -p "$WORK/input" "$WORK/out"
WORK="$(cd "$WORK" && pwd)"

python3 -I "$HERE/make_test_mesh.py" "$WORK/input" || { echo "python3 is required to generate the test meshes"; exit 1; }

echo "## source: $SRC"
echo "## extra C++ flags: ${EXTRA:-<none>}"
HOST_TC=host
[ "$(uname -s)" = Darwin ] && HOST_TC=macos

# ---- this host
BUILD="$SRC/build-repro"
rm -rf "$BUILD"
extra_args=()
[ -n "$EXTRA" ] && extra_args+=("-DCMAKE_CXX_FLAGS=$EXTRA")
cmake -S "$SRC" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DOPTIMA_WITH_LEAN=OFF -DOPTIMA_BUILD_TESTS=OFF \
    -DOPTIMA_BUILD_BENCHMARKS=OFF ${extra_args[@]+"${extra_args[@]}"} >"$WORK/host_configure.log" 2>&1 \
    && cmake --build "$BUILD" -j >"$WORK/host_build.log" 2>&1
rc=$?
if [ $rc -ne 0 ]; then
    echo "host build failed (rc=$rc)"; tail -n 20 "$WORK/host_build.log"; exit 1
fi
echo "## toolchain $HOST_TC: $("${CXX:-c++}" --version | head -n 1 | cut -c1-60), warnings=$(grep -c 'warning:' "$WORK/host_build.log")"
: > "$WORK/out/$HOST_TC.txt"
for f in "$WORK"/input/*.obj; do
    bash "$HERE/repro_stages.sh" "$BUILD/optima" "$f" "$WORK/out/$HOST_TC/$(basename "$f" .obj)" >> "$WORK/out/$HOST_TC.txt"
done
rm -rf "$BUILD"

# ---- Docker: three more toolchains
if [ "$USE_DOCKER" = 1 ]; then
    if ! docker info >/dev/null 2>&1; then
        echo "docker is not available; skipping the container toolchains (use --no-docker to silence this)"
    else
        docker run --rm -e EXTRA_CXXFLAGS="$EXTRA" -v "$SRC":/src:ro -v "$WORK":/work -v "$HERE":/scripts:ro \
            debian:bookworm-slim bash /scripts/repro_in_container.sh 2>&1 | grep -v "Pulling\|Download complete\|Pull complete\|Digest:\|Status:\|Unable to find"
    fi
fi

# ---- compare
cd "$WORK/out" || exit 1
FILES=()
for tc in "$HOST_TC" gcc clang clang-libcxx; do
    [ -s "$tc.txt" ] && FILES+=("$tc.txt")
done
echo
echo "outputs compared under ${#FILES[@]} toolchain(s): ${FILES[*]%.txt}"
echo
awk '
    {
        tc = FILENAME; sub(/.*\//, "", tc); sub(/\.txt$/, "", tc)
        if (!(tc in seen)) { seen[tc] = 1; tcs[++m] = tc }
        key = $1 " " $2
        if (!(key in rank)) { rank[key] = ++n; keys[n] = key }
        h[key SUBSEP tc] = $3
        if ($3 == "MISSING") missing[key SUBSEP tc] = 1
    }
    END {
        same = 0; diff = 0; miss = 0
        printf "%-8s %-17s  %s\n", "input", "stage", "result"
        for (i = 1; i <= n; i++) {
            key = keys[i]; split(key, p, " "); ok = 1; label = ""; kmiss = 0
            for (j = 1; j <= m; j++) if (missing[key SUBSEP tcs[j]]) kmiss++
            miss += kmiss
            for (j = 1; j <= m; j++) {
                g = tcs[j]
                if (h[key SUBSEP g] == "") continue
                dup = 0
                for (k = 1; k < j; k++) if (h[key SUBSEP tcs[k]] == h[key SUBSEP g]) dup = 1
                if (!dup) {
                    part = g
                    for (k = j + 1; k <= m; k++) if (h[key SUBSEP tcs[k]] == h[key SUBSEP g]) part = part "=" tcs[k]
                    label = (label == "" ? part : label "  |  " part)
                }
            }
            first = ""
            for (j = 1; j <= m; j++) if (h[key SUBSEP tcs[j]] != "") { first = h[key SUBSEP tcs[j]]; break }
            for (j = 1; j <= m; j++) if (h[key SUBSEP tcs[j]] != "" && h[key SUBSEP tcs[j]] != first) ok = 0
            if (kmiss)        { diff++; printf "%-8s %-17s  MISSING OUTPUT under %d toolchain(s)\n", p[1], p[2], kmiss }
            else if (ok)      { same++; printf "%-8s %-17s  identical\n", p[1], p[2] }
            else              { diff++; printf "%-8s %-17s  DIFFERENT: %s\n", p[1], p[2], label }
        }
        printf "\n%d identical, %d different, %d with a missing output (%d outputs)\n", same, diff, miss, same + diff
        line = "outputs differing per toolchain pair:"
        for (j = 1; j <= m; j++) for (k = j + 1; k <= m; k++) {
            d = 0
            for (i = 1; i <= n; i++) {
                a = h[keys[i] SUBSEP tcs[j]]; b = h[keys[i] SUBSEP tcs[k]]
                if (a != "" && b != "" && a != b) d++
            }
            line = line "  " tcs[j] "/" tcs[k] "=" d
        }
        print line
    }
' "${FILES[@]}"
echo "raw hashes: $WORK/out/*.txt"
