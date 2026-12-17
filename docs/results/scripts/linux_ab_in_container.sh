#!/bin/bash
# Single-variable benchmark experiments on Linux. Runs INSIDE debian:bookworm-slim (start it
# through linux_ab.sh). Every experiment builds the native backend from /src, runs the test
# suite, and alternates the variants over two rounds, writing raw optima_bench logs to /out.
#
#   compiler   GCC vs Clang, both on libstdc++
#   stdlib     libstdc++ vs libc++, both with Clang
#   allocator  glibc malloc vs jemalloc vs tcmalloc through LD_PRELOAD, one GCC binary
set -uo pipefail
export DEBIAN_FRONTEND=noninteractive

EXP="${1:?experiment required: compiler | stdlib | allocator}"
case "$EXP" in
    compiler|stdlib|allocator) ;;
    *) echo "unknown experiment '$EXP'"; exit 2 ;;
esac

apt-get update -qq >/dev/null 2>&1
case "$EXP" in
    compiler)  apt-get install -y -qq cmake ninja-build g++ clang ;;
    stdlib)    apt-get install -y -qq cmake ninja-build clang libc++-dev libc++abi-dev libc++1 libc++abi1 ;;
    allocator) apt-get install -y -qq cmake ninja-build g++ libjemalloc2 libtcmalloc-minimal4 ;;
esac >/dev/null 2>&1
echo "experiment=$EXP apt_rc=$? kernel=$(uname -srm)"

rm -rf /tmp/optima && mkdir -p /tmp/optima
cp -a /src/include /src/src /src/cli /src/tests /src/benches /src/CMakeLists.txt /src/VERSION /tmp/optima/

# build <name> <c compiler> <c++ compiler> [extra cmake arguments...]
build() {
    local name=$1 cc=$2 cxx=$3
    shift 3
    cmake -S /tmp/optima -B "/tmp/b_$name" -G Ninja -DCMAKE_BUILD_TYPE=Release -DOPTIMA_WITH_LEAN=OFF \
        -DCMAKE_C_COMPILER="$cc" -DCMAKE_CXX_COMPILER="$cxx" "$@" >"/out/${EXP}_${name}_configure.log" 2>&1
    local cfg=$?
    cmake --build "/tmp/b_$name" >"/out/${EXP}_${name}_build.log" 2>&1
    local rc=$?
    local warnings
    warnings=$(grep -c "warning:" "/out/${EXP}_${name}_build.log")
    "/tmp/b_$name/optima_tests" >"/out/${EXP}_${name}_tests.txt" 2>&1
    local tests=$?
    echo "$name: configure_rc=$cfg build_rc=$rc warnings=$warnings tests_rc=$tests :: $("$cxx" --version | head -n 1 | cut -c1-70)"
}

bench() {   # bench <build name> <output file> [LD_PRELOAD library]
    if [ -n "${3:-}" ]; then LD_PRELOAD="$3" "/tmp/b_$1/optima_bench" >"$2" 2>&1; else "/tmp/b_$1/optima_bench" >"$2" 2>&1; fi
}

case "$EXP" in
compiler)
    build gcc gcc g++
    build clang clang clang++
    bench gcc /dev/null; bench clang /dev/null          # warm-up, discarded
    for round in 1 2; do
        bench gcc "/out/linux_compiler_gcc_run$round.txt"
        bench clang "/out/linux_compiler_clang_run$round.txt"
    done
    ;;
stdlib)
    build stdcxx clang clang++
    build libcxx clang clang++ -DCMAKE_CXX_FLAGS=-stdlib=libc++ -DCMAKE_EXE_LINKER_FLAGS=-stdlib=libc++
    for name in stdcxx libcxx; do
        echo "$name links: $(ldd "/tmp/b_$name/optima_tests" | grep -o 'libstdc++[^ ]*\|libc++[^ ]*' | sort -u | tr '\n' ' ')"
    done
    bench stdcxx /dev/null; bench libcxx /dev/null
    for round in 1 2; do
        bench stdcxx "/out/linux_stdlib_stdcxx_run$round.txt"
        bench libcxx "/out/linux_stdlib_libcxx_run$round.txt"
    done
    ;;
allocator)
    JE="$(find /usr/lib -name 'libjemalloc.so.2' | head -n 1)"
    TC="$(find /usr/lib -name 'libtcmalloc_minimal.so.4' | head -n 1)"
    echo "jemalloc=$JE"; echo "tcmalloc=$TC"
    for lib in "$JE" "$TC"; do
        echo "$(basename "$lib") mappings in a preloaded process: $(LD_PRELOAD="$lib" /bin/sh -c 'grep -c -e jemalloc -e tcmalloc /proc/self/maps') (0 without preload)"
    done
    build gcc gcc g++
    bench gcc /dev/null
    for round in 1 2; do
        bench gcc "/out/linux_allocator_glibc_run$round.txt"
        bench gcc "/out/linux_allocator_jemalloc_run$round.txt" "$JE"
        bench gcc "/out/linux_allocator_tcmalloc_run$round.txt" "$TC"
    done
    ;;
esac
echo "benchmarks written to /out"
