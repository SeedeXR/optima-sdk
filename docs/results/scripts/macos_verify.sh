#!/bin/bash
# macOS verification: clean rebuild + test suite for the four supported configurations
# (Lean-linked Release, native Release, native ASan+UBSan, native TSan).
#
# Usage: macos_verify.sh [<optima source dir>] [<log output dir>]
# Needs: cmake >= 3.21, ninja, a C++20 compiler, and (for the Lean configuration) elan with
# the toolchain pinned in optima/core/lean-toolchain.
set -uo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="${1:-$(cd "$HERE/../../.." && pwd)}"
OUT="${2:-${TMPDIR:-/tmp}/optima_macos_out}"
mkdir -p "$OUT"

run_cfg() {
    local name=$1 dir=$2
    shift 2
    rm -rf "$SRC/$dir"
    cmake -S "$SRC" -B "$SRC/$dir" -G Ninja "$@" >"$OUT/${name}_configure.log" 2>&1
    local cfg=$?
    cmake --build "$SRC/$dir" >"$OUT/${name}_build.log" 2>&1
    local build=$?
    local warnings
    warnings=$(grep -c "warning:" "$OUT/${name}_build.log")
    ctest --test-dir "$SRC/$dir" --output-on-failure >"$OUT/${name}_ctest.log" 2>&1
    local ct=$?
    local passed
    passed=$("$SRC/$dir/optima_tests" 2>/dev/null | grep -E "^PASSED|^FAILED" | tail -n 1)
    local ctest_time
    ctest_time=$(grep "Total Test time" "$OUT/${name}_ctest.log" | sed 's/.*= *//')
    local cli_size
    cli_size=$(ls -l "$SRC/$dir/optima" 2>/dev/null | awk '{printf "%.2f MiB", $5/1048576}')
    echo "$name: configure=$cfg build=$build warnings=$warnings ctest=$ct cli=$cli_size ctest_time=$ctest_time :: $passed"
}

echo "host: $(sw_vers -productVersion 2>/dev/null) $(uname -m) $(clang++ --version | head -n 1)"
run_cfg lean   build-lean -DCMAKE_BUILD_TYPE=Release -DOPTIMA_WITH_LEAN=ON
run_cfg native build      -DCMAKE_BUILD_TYPE=Release -DOPTIMA_WITH_LEAN=OFF
run_cfg asan   build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DOPTIMA_WITH_LEAN=OFF -DOPTIMA_SANITIZERS=ASAN_UBSAN
run_cfg tsan   build-tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DOPTIMA_WITH_LEAN=OFF -DOPTIMA_SANITIZERS=TSAN
echo "logs: $OUT"
