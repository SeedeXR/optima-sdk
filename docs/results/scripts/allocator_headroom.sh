#!/bin/bash
# Allocator headroom: how much of the simplification time a platform's system allocator costs.
#
# Builds one CLI executable from the optima tree and runs it unchanged under different
# allocators: the system allocator; the measurement arena in allocator/arena_shim.cpp (size
# classes, per-thread free lists, bump allocation), loaded as a shared library into the process;
# the same arena told to release nothing (no free-list work, but no reuse of warm blocks either,
# and more page faults); and, on Linux, tcmalloc and jemalloc when their libraries are installed.
# The variants alternate over several rounds on one mesh and change places from one round to the
# next, so that no variant always runs at the same point of a round; the number reported is the
# simplification time the CLI measures itself, so file reading and writing are excluded. The
# outputs of all variants are compared byte for byte; the peak resident set size of each variant
# is reported, and on Linux its minor page faults as well.
#
# Usage: allocator_headroom.sh [<optima source dir>] [<out dir>] [<input.obj>] [<rounds>]
# Without an input mesh one is generated with make_test_mesh.py (1,046,528 triangles; needs
# python3). Needs cmake, make or ninja, a C++20 compiler, and on Linux /usr/bin/time (package
# `time`) plus libjemalloc2 and libtcmalloc-minimal4 for the extra variants.
set -uo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "${1:-$HERE/../../..}" && pwd)"
OUT="${2:-${TMPDIR:-/tmp}/optima_allocator_out}"
INPUT="${3:-}"
ROUNDS="${4:-5}"
CXX="${CXX:-c++}"
if [ -d "$OUT" ]; then find "$OUT" -mindepth 1 -delete 2>/dev/null; else mkdir -p "$OUT"; fi   # may be a mount point
OUT="$(cd "$OUT" && pwd)"

os_name="$(uname -s)"
if [ "$os_name" = Darwin ]; then
    os_version="macOS $(sw_vers -productVersion 2>/dev/null)"
else
    os_version="$(ldd --version 2>/dev/null | head -n 1)"
fi
echo "## host: $os_version, $(uname -rm), $("$CXX" --version | head -n 1 | cut -c1-60)"
echo "## rounds: $ROUNDS, every variant once per round and ratio, simplification only (the CLI's own timing)"

if [ -z "$INPUT" ]; then
    mkdir -p "$OUT/input"
    python3 -I "$HERE/make_test_mesh.py" "$OUT/input" 1024 512 >/dev/null \
        || { echo "python3 is required to generate the mesh, or pass an input.obj"; exit 1; }
    INPUT="$OUT/input/sphere.obj"
fi
echo "## input: $(basename "$INPUT")"

# ---- library, executable and the arena shared library
cmake -S "$SRC" -B "$OUT/build" -DCMAKE_BUILD_TYPE=Release -DOPTIMA_WITH_LEAN=OFF -DOPTIMA_BUILD_TESTS=OFF \
    -DOPTIMA_BUILD_BENCHMARKS=OFF >"$OUT/configure.log" 2>&1 || { echo "configure failed, see $OUT/configure.log"; exit 1; }
cmake --build "$OUT/build" -j >"$OUT/build.log" 2>&1 || { echo "build failed, see $OUT/build.log"; exit 1; }
flags="-O2 -std=c++20 -ffp-contract=off -DNDEBUG"
"$CXX" $flags -I"$SRC/include" "$SRC/cli/main.cpp" "$OUT/build/liboptima.a" -o "$OUT/optima_system" || exit 1
if [ "$os_name" = Darwin ]; then
    ARENA="$OUT/libarena.dylib"
    "$CXX" $flags -dynamiclib -fPIC "$HERE/allocator/arena_shim.cpp" -o "$ARENA" || exit 1
    LOAD=DYLD_INSERT_LIBRARIES
else
    ARENA="$OUT/libarena.so"
    "$CXX" $flags -shared -fPIC "$HERE/allocator/arena_shim.cpp" -o "$ARENA" || exit 1
    LOAD=LD_PRELOAD
fi

# ---- variants: variant i runs with the library in libs[i] and the assignments in envs[i] in
# front of it; both empty is the system allocator itself
names=(system arena arena-nofree)
libs=("" "$ARENA" "$ARENA")
envs=("" "" "ARENA_SHIM_NOFREE=1")
if [ "$os_name" = Linux ]; then
    JE="$(find /usr/lib /usr/local/lib -name 'libjemalloc.so.2' 2>/dev/null | head -n 1)"
    TC="$(find /usr/lib /usr/local/lib -name 'libtcmalloc_minimal.so.4' 2>/dev/null | head -n 1)"
    [ -n "$TC" ] && { names+=(tcmalloc); libs+=("$TC"); envs+=(""); }
    [ -n "$JE" ] && { names+=(jemalloc); libs+=("$JE"); envs+=(""); }
    echo "## extra Linux variants: tcmalloc=${TC:-not installed}, jemalloc=${JE:-not installed}"
fi

variant_cmd() {   # variant_cmd <index>: leaves the command prefix of a variant in cmd (may be empty)
    cmd=()
    local k
    for k in "${envs[$1]}" "$([ -n "${libs[$1]}" ] && echo "$LOAD=${libs[$1]}")"; do
        [ -n "$k" ] && cmd+=("$k")
    done
    [ ${#cmd[@]} -gt 0 ] && cmd=(env "${cmd[@]}")
}

run_variant() {   # run_variant <index> <optima arguments...>
    variant_cmd "$1"
    "${cmd[@]+"${cmd[@]}"}" "$OUT/optima_system" "${@:2}"
}

one_run_stats() {   # one_run_stats <index>: one run at ratio 0.10; sets stat_rss (MiB) and stat_faults
    variant_cmd "$1"
    local out="" pid peak=0 r
    stat_rss="n/a"; stat_faults="n/a"
    if [ "$os_name" = Darwin ]; then
        # /usr/bin/time drops DYLD_INSERT_LIBRARIES on the way, so the resident set size is polled
        # with ps (kibibytes) while the process runs; `env` execs into the executable, same pid
        "${cmd[@]+"${cmd[@]}"}" "$OUT/optima_system" simplify "$INPUT" -o /dev/null --ratio 0.10 >/dev/null 2>&1 &
        pid=$!
        while kill -0 "$pid" 2>/dev/null; do
            r="$(ps -o rss= -p "$pid" 2>/dev/null | tr -d ' ')"
            [ -n "$r" ] && [ "$r" -gt "$peak" ] && peak="$r"
            sleep 0.05
        done
        wait "$pid"
        [ "$peak" -gt 0 ] && stat_rss="$((peak / 1024))"
    else                               # /usr/bin/time -v reports kibibytes and page faults
        out=$(/usr/bin/time -v "${cmd[@]+"${cmd[@]}"}" "$OUT/optima_system" simplify "$INPUT" -o /dev/null --ratio 0.10 2>&1 >/dev/null)
        r="$(echo "$out" | awk '/Maximum resident set size/ {print $NF}')"
        [ -n "$r" ] && stat_rss="$((r / 1024))"
        stat_faults="$(echo "$out" | awk '/Minor.*page faults/ {print $NF}')"
    fi
}

hash_of() {
    if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1
    else shasum -a 256 "$1" | cut -d' ' -f1; fi
}

# ---- the arena library must really be in use, and the output must not depend on the allocator
run_variant 0 simplify "$INPUT" -o "$OUT/out_system.glb" --ratio 0.25 >/dev/null || { echo "the reference run failed"; exit 1; }
ref_hash="$(hash_of "$OUT/out_system.glb")"
if ARENA_SHIM_REPORT=1 run_variant 1 simplify "$INPUT" -o /dev/null --ratio 0.25 2>&1 >/dev/null | grep '^arena: ' | sed 's/^/## arena in use: /'; then :; else
    echo "## the arena library did not report any allocation; its numbers below would be the system allocator's"; exit 1
fi
ARENA_SHIM_REPORT=1 run_variant 2 simplify "$INPUT" -o /dev/null --ratio 0.25 2>&1 >/dev/null | grep '^arena: ' | sed 's/^/## arena without releases, one run at ratio 0.25: /'
echo "## output check (ratio 0.25):"
for i in "${!names[@]}"; do
    run_variant "$i" simplify "$INPUT" -o "$OUT/out_${names[$i]}.glb" --ratio 0.25 >/dev/null || { echo "variant ${names[$i]} failed"; exit 1; }
    if [ "$(hash_of "$OUT/out_${names[$i]}.glb")" = "$ref_hash" ]; then
        echo "##   ${names[$i]}: identical to the system allocator (sha256 ${ref_hash:0:16}...)"
    else
        echo "##   ${names[$i]}: DIFFERENT OUTPUT"
    fi
done

# ---- interleaved measurement; round r starts with variant r - 1, so the variants rotate
RAW="$OUT/allocator_headroom_raw.txt"
: > "$RAW"
count="${#names[@]}"
for round in $(seq 1 "$ROUNDS"); do
    for j in $(seq 0 $((count - 1))); do
        i=$(( (j + round - 1) % count ))
        for ratio in 0.25 0.10; do
            run_variant "$i" simplify "$INPUT" -o "$OUT/out_tmp.glb" --ratio "$ratio" 2>&1 \
                | grep '^simplified:' \
                | sed -E "s/.*simplified: [0-9]+ -> ([0-9]+) tris.*, ([0-9.]+) s, queue.*/${names[$i]} ratio=$ratio \2 tris=\1/" >> "$RAW"
        done
    done
done
rm -f "$OUT/out_tmp.glb"
tris="$(awk '{print $4}' "$RAW" | sort -u | tr '\n' ' ')"
echo "## output sizes seen: $tris triangles"

echo
echo "## simplification time in seconds, minimum / median over $ROUNDS rounds (lower is better):"
awk '
    {
        key = $1 " " $2
        if (!(key in seen)) { seen[key] = 1; order[++k] = key }
        n[key]++; t[key, n[key]] = $3
    }
    END {
        printf "%-13s %-12s %-18s %s\n", "variant", "ratio", "min / median", "vs system allocator"
        for (i = 1; i <= k; i++) {
            key = order[i]; split(key, o, " "); m = n[key]
            for (a = 1; a <= m; a++) v[a] = t[key, a]
            for (a = 2; a <= m; a++) { x = v[a]; b = a - 1; while (b >= 1 && v[b] > x) { v[b + 1] = v[b]; b-- } v[b + 1] = x }
            med = (m % 2) ? v[(m + 1) / 2] : (v[m / 2] + v[m / 2 + 1]) / 2
            if (o[1] == "system") base[o[2]] = v[1]
            name[i] = o[1]; ratio[i] = o[2]; lo[i] = v[1]; md[i] = med
        }
        for (i = 1; i <= k; i++) {
            gain = (base[ratio[i]] > 0) ? sprintf("%+.1f%%", (lo[i] / base[ratio[i]] - 1) * 100) : ""
            printf "%-13s %-12s %.3f / %.3f      %s\n", name[i], ratio[i], lo[i], md[i], gain
        }
    }' "$RAW"
echo
echo "## peak resident set size (MiB) and minor page faults of the process, one run at ratio 0.10:"
for i in "${!names[@]}"; do
    one_run_stats "$i"
    echo "##   ${names[$i]}: rss=${stat_rss} MiB, minor page faults=${stat_faults}"
done
echo "raw samples: $RAW"
