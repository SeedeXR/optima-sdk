#!/bin/bash
# Is this tree ready to push or release? Runs every check that works on this machine from clean
# builds, prints one line per check, and exits non-zero if any failed.
#
#   scripts/verify.sh --quick    native build and tests, package check, manual page
#   scripts/verify.sh            adds the Lean-linked build, ASan + UBSan and TSan
#   scripts/verify.sh --proofs   adds the Lean proofs and the axiom audit (downloads Mathlib once)
#
# Logs: build-verify-logs/. Slower evidence runs (Linux in Docker, byte comparison across compilers,
# allocator experiments) are in docs/results/scripts/.
set -uo pipefail
cd "$(dirname "$0")/.." || exit
export PATH="$PATH:$HOME/.elan/bin"

mode="${1:-full}"
case "$mode" in full|--quick|--proofs) ;; *) sed -n '2,11p' "$0"; exit 2 ;; esac

logs="$PWD/build-verify-logs"
rm -rf "$logs" && mkdir -p "$logs"
failed=0
jobs=$(getconf _NPROCESSORS_ONLN)

check() {   # check <name> <command...>
    local name=$1 start=$SECONDS
    shift
    if "$@" >"$logs/$name.log" 2>&1; then
        printf 'ok      %-16s %4ds\n' "$name" $((SECONDS - start))
    else
        printf 'FAILED  %-16s %4ds  see %s\n' "$name" $((SECONDS - start)) "$logs/$name.log"
        tail -n 15 "$logs/$name.log"
        failed=1
    fi
}

build_and_test() {   # build_and_test <dir> <cmake options...>
    local dir=$1
    shift
    rm -rf "$dir"
    cmake -S . -B "$dir" -DCMAKE_COMPILE_WARNING_AS_ERROR=ON "$@" &&
        cmake --build "$dir" -j "$jobs" &&
        ctest --test-dir "$dir" --output-on-failure -j "$jobs"
}

# A separate project must find the installed package and write the same bytes as the executable.
package_check() {
    local prefix="$PWD/build/install" consumer="$PWD/build/consumer" in="$PWD/build/cli_test/in.obj"
    cmake --install build --prefix "$prefix" &&
        cmake -S tests/consumer -B "$consumer" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$prefix" &&
        cmake --build "$consumer" &&
        "$consumer/consumer" "$in" build/consumer.glb &&
        "$prefix/bin/optima" simplify "$in" -o build/cli.glb --ratio 0.25 &&
        cmp build/consumer.glb build/cli.glb &&
        test -f "$prefix/share/man/man1/optima.1"
}

manual_check() {   # long lines are a matter of taste, everything else counts
    local out
    out=$(mandoc -T lint man/optima.1 | grep -v 'longer than 80 bytes')
    echo "$out"
    test -z "$out"
}

proofs_check() {
    (cd proofs && { lake exe cache get || true; } && lake build Optima audit && lake exe audit)
}

if command -v python3 >/dev/null; then check version python3 scripts/version.py; else echo "skipped version (no python3)"; fi
check native build_and_test build -DCMAKE_BUILD_TYPE=Release -DOPTIMA_WITH_LEAN=OFF
check package package_check
if command -v mandoc >/dev/null; then check manual manual_check; else echo "skipped manual (no mandoc)"; fi

if [ "$mode" != --quick ]; then
    if command -v lake >/dev/null; then
        check lean build_and_test build-lean -DCMAKE_BUILD_TYPE=Release -DOPTIMA_WITH_LEAN=ON
    else
        echo "skipped lean (elan is not installed)"
    fi
    check asan-ubsan build_and_test build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DOPTIMA_WITH_LEAN=OFF \
        -DOPTIMA_SANITIZERS=ASAN_UBSAN -DCMAKE_CXX_FLAGS=-fno-sanitize-recover=undefined
    check tsan build_and_test build-tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DOPTIMA_WITH_LEAN=OFF \
        -DOPTIMA_SANITIZERS=TSAN
fi
[ "$mode" = --proofs ] && check proofs proofs_check

[ $failed = 0 ] && echo "all checks passed"
exit $failed
