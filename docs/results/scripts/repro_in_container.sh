#!/bin/bash
# Builds optima with three Linux toolchains and runs repro_stages.sh on every test mesh.
# Runs INSIDE debian:bookworm-slim: /src is the optima tree (read-only), /work the work
# directory (holding input/ and receiving out/), /scripts this directory (read-only).
# Start it through reproducibility.sh, never by hand.
set -uo pipefail
export DEBIAN_FRONTEND=noninteractive

apt-get update -qq >/dev/null 2>&1
apt-get install -y -qq cmake ninja-build g++ clang libc++-dev libc++abi-dev libc++1 libc++abi1 >/dev/null 2>&1
echo "apt_rc=$? kernel=$(uname -srm)"

rm -rf /tmp/optima && mkdir -p /tmp/optima
cp -a /src/include /src/src /src/cli /src/CMakeLists.txt /src/VERSION /tmp/optima/

extra="${EXTRA_CXXFLAGS:-}"   # optional extra compiler flags, identical for every toolchain
for tc in gcc clang clang-libcxx; do
    case "$tc" in
        gcc)          cc=gcc;   cxx=g++;     stdlib="" ;;
        clang)        cc=clang; cxx=clang++; stdlib="" ;;
        clang-libcxx) cc=clang; cxx=clang++; stdlib="-stdlib=libc++" ;;
    esac
    flags=("-DCMAKE_CXX_FLAGS=$stdlib${extra:+ $extra}")
    [ -n "$stdlib" ] && flags+=("-DCMAKE_EXE_LINKER_FLAGS=$stdlib")
    if ! cmake -S /tmp/optima -B "/tmp/b_$tc" -G Ninja -DCMAKE_BUILD_TYPE=Release -DOPTIMA_WITH_LEAN=OFF \
            -DOPTIMA_BUILD_TESTS=OFF -DOPTIMA_BUILD_BENCHMARKS=OFF \
            -DCMAKE_C_COMPILER="$cc" -DCMAKE_CXX_COMPILER="$cxx" "${flags[@]}" >/tmp/configure_$tc.log 2>&1; then
        echo "## toolchain $tc: CONFIGURE FAILED"; continue
    fi
    if ! cmake --build "/tmp/b_$tc" >/tmp/build_$tc.log 2>&1; then
        echo "## toolchain $tc: BUILD FAILED"; tail -n 20 "/tmp/build_$tc.log"; continue
    fi
    echo "## toolchain $tc: $($cxx --version | head -n 1 | cut -c1-60), warnings=$(grep -c 'warning:' /tmp/build_$tc.log)"
    : > "/work/out/$tc.txt"
    for f in /work/input/*.obj; do
        [ -f "$f" ] || continue
        bash /scripts/repro_stages.sh "/tmp/b_$tc/optima" "$f" "/work/out/$tc/$(basename "$f" .obj)" >> "/work/out/$tc.txt"
    done
done
