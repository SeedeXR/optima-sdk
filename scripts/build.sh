#!/bin/bash
# Builds, tests and packages optima on macOS or Linux (Windows: scripts/build.ps1).
#
#   scripts/build.sh           native SDK: executable, library, headers, CMake package, manual
#   scripts/build.sh --lean    executable with the Lean-verified heap (needs elan)
#
# Result: dist/optima-<version>-<os>-<arch>[-lean]/ and the same as .tar.gz
# Needs:  CMake 3.21 or newer and a C++20 compiler.
set -euo pipefail
cd "$(dirname "$0")/.."

case "${1:-}" in
    "")     lean=OFF suffix="" ;;
    --lean) lean=ON suffix=-lean ;;
    *)      sed -n '2,8p' "$0"; exit 2 ;;
esac

version=$(sed -n 's/^project(optima VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
os=$(uname -s | tr '[:upper:]' '[:lower:]'); [ "$os" = darwin ] && os=macos
name="optima-$version-$os-$(uname -m)$suffix"
build="build-package$suffix"
jobs=$(getconf _NPROCESSORS_ONLN)

rm -rf "$build" "dist/$name" "dist/$name.tar.gz"
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release -DOPTIMA_WITH_LEAN=$lean -DOPTIMA_BUILD_BENCHMARKS=OFF
cmake --build "$build" -j "$jobs"
ctest --test-dir "$build" --output-on-failure
cmake --install "$build" --prefix "dist/$name" --strip
tar -C dist -czf "dist/$name.tar.gz" "$name"

"dist/$name/bin/optima" --version
echo "package: dist/$name.tar.gz"
