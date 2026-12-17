#!/bin/bash
# Linux + Windows verification pass. Runs INSIDE debian:bookworm-slim with the optima tree
# mounted read-only at /src, a writable results directory at /out, and this script's
# directory at /scripts. Start it through linux_verify.sh, never by hand.
#
#   [1] Linux native Release:      build (0 warnings expected), tests, benchmark log
#   [2] Linux native ASan+UBSan:   build, tests
#   [3] Windows x86_64 cross-compile with MinGW-w64: default and -static link, DLL list
#   [4] Linux Lean-linked Release: the real optima/core package, build, tests, benchmark log
set -uo pipefail
export DEBIAN_FRONTEND=noninteractive
export PATH="/root/.elan/bin:$PATH"

echo "kernel=$(uname -srm) g++=$(g++ --version | head -n 1 | awk '{print $NF}') cmake=$(cmake --version | head -n 1 | awk '{print $NF}')"

# The repository tree without build artifacts, copied from the read-only mount.
rm -rf /tmp/optima && mkdir -p /tmp/optima
cp -a /src/core /src/include /src/src /src/cli /src/tests /src/benches /src/cmake /src/CMakeLists.txt /src/VERSION /tmp/optima/
rm -rf /tmp/optima/core/.lake

verdict() {
    "$1" 2>/dev/null | grep -E "^PASSED|^FAILED" | tail -n 1
}

echo "=== [1] Linux native Release ==="
cmake -S /tmp/optima -B /tmp/bl -G Ninja -DCMAKE_BUILD_TYPE=Release -DOPTIMA_WITH_LEAN=OFF >/out/linux_configure.log 2>&1
echo "configure_rc=$?"
cmake --build /tmp/bl >/out/linux_build.log 2>&1
echo "build_rc=$? warnings=$(grep -c 'warning:' /out/linux_build.log)"
ctest --test-dir /tmp/bl --output-on-failure >/out/linux_ctest.txt 2>&1
echo "ctest_rc=$?"
verdict /tmp/bl/optima_tests
ls -l /tmp/bl/optima | awk '{printf "cli_bytes=%d\n", $5}'
/tmp/bl/optima --version
/tmp/bl/optima_bench >/out/bench_linux_debian12_arm64_native.txt 2>&1
echo "bench_rc=$?"

echo "=== [2] Linux ASan+UBSan ==="
cmake -S /tmp/optima -B /tmp/bla -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DOPTIMA_WITH_LEAN=OFF -DOPTIMA_SANITIZERS=ASAN_UBSAN >/out/linux_asan_configure.log 2>&1
echo "configure_rc=$?"
cmake --build /tmp/bla >/out/linux_asan_build.log 2>&1
echo "build_rc=$? warnings=$(grep -c 'warning:' /out/linux_asan_build.log)"
ctest --test-dir /tmp/bla --output-on-failure >/out/linux_asan_ctest.txt 2>&1
echo "ctest_rc=$?"
grep -E "tests passed|Total Test time" /out/linux_asan_ctest.txt

echo "=== [3] Windows x86_64 MinGW cross-compile (native) ==="
echo "mingw=$(x86_64-w64-mingw32-g++-posix --version | head -n 1 | awk '{print $NF}')"
for variant in default static; do
    extra=""
    [ "$variant" = static ] && extra="-DCMAKE_EXE_LINKER_FLAGS=-static"
    cmake -S /tmp/optima -B /tmp/bw_$variant -G Ninja -DCMAKE_BUILD_TYPE=Release -DOPTIMA_WITH_LEAN=OFF \
        -DCMAKE_SYSTEM_NAME=Windows \
        -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc-posix \
        -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix $extra >/out/win_${variant}_configure.log 2>&1
    rc_cfg=$?
    cmake --build /tmp/bw_$variant >/out/win_${variant}_build.log 2>&1
    rc_build=$?
    if [ -f /tmp/bw_$variant/optima.exe ]; then
        echo "$variant: configure_rc=$rc_cfg build_rc=$rc_build warnings=$(grep -c 'warning:' /out/win_${variant}_build.log) $(ls -l /tmp/bw_$variant/optima.exe | awk '{printf "exe_bytes=%d", $5}')"
        x86_64-w64-mingw32-objdump -p /tmp/bw_$variant/optima.exe | grep "DLL Name" | sort -u | tr -s ' \t' ' ' | tr '\n' ';'
        echo
    else
        echo "$variant: configure_rc=$rc_cfg build_rc=$rc_build FAILED"
        grep -n -A8 "FAILED\|Error" /out/win_${variant}_build.log | head -n 20
    fi
done
file /tmp/bw_static/optima.exe 2>/dev/null

echo "=== [4] Linux Lean 4 verified core (real optima/core package) ==="
(cd /tmp/optima/core && lake build OptimaCore >/out/linux_lake_build.log 2>&1)
echo "lake_rc=$?"
(cd /tmp/optima/core && lean --version)
cmake -S /tmp/optima -B /tmp/bll -G Ninja -DCMAKE_BUILD_TYPE=Release -DOPTIMA_WITH_LEAN=ON >/out/linux_lean_configure.log 2>&1
echo "configure_rc=$?"
cmake --build /tmp/bll >/out/linux_lean_build.log 2>&1
echo "build_rc=$? warnings=$(grep -c 'warning:' /out/linux_lean_build.log)"
if [ -x /tmp/bll/optima_tests ]; then
    ctest --test-dir /tmp/bll --output-on-failure >/out/linux_lean_ctest.txt 2>&1
    echo "ctest_rc=$?"
    verdict /tmp/bll/optima_tests
    ls -l /tmp/bll/optima | awk '{printf "cli_bytes=%d\n", $5}'
    echo "exported_symbols=$(nm --defined-only --extern-only /tmp/bll/lean_core/optima_lean_core.o | wc -l)"
    /tmp/bll/optima --version
    /tmp/bll/optima_bench >/out/bench_linux_debian12_arm64_lean.txt 2>&1
    echo "bench_rc=$?"
else
    grep -n -A8 "FAILED" /out/linux_lean_build.log | head -n 30
fi
echo "=== DONE ==="
