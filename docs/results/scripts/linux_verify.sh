#!/bin/bash
# Linux + Windows verification on any host with Docker: runs linux_verify_in_container.sh in a
# fresh debian:bookworm-slim container that has the optima tree mounted read-only.
#
# Usage: linux_verify.sh [<optima source dir>] [<results dir>] [<elan cache dir>]
# The results dir receives the console log and every benchmark / build log. The elan cache
# dir persists the downloaded Lean toolchain between runs (it is created if missing).
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "${1:-$HERE/../../..}" && pwd)"
OUT="${2:-${TMPDIR:-/tmp}/optima_linux_out}"
ELAN_CACHE="${3:-${TMPDIR:-/tmp}/optima_elan_cache}"
mkdir -p "$OUT" "$ELAN_CACHE"
OUT="$(cd "$OUT" && pwd)"
ELAN_CACHE="$(cd "$ELAN_CACHE" && pwd)"

docker run --rm \
    -v "$SRC":/src:ro \
    -v "$OUT":/out \
    -v "$ELAN_CACHE":/root/.elan \
    -v "$HERE":/scripts:ro \
    debian:bookworm-slim bash -lc '
        export DEBIAN_FRONTEND=noninteractive
        apt-get update -qq >/dev/null 2>&1
        apt-get install -y -qq cmake ninja-build g++ file mingw-w64 curl ca-certificates zstd >/dev/null 2>&1
        echo "apt_rc=$?"
        if [ ! -x /root/.elan/bin/lake ]; then
            curl -sSf https://raw.githubusercontent.com/leanprover/elan/master/elan-init.sh | sh -s -- -y --default-toolchain none >/dev/null 2>&1
            echo "elan_install_rc=$?"
        fi
        bash /scripts/linux_verify_in_container.sh
    ' 2>&1 | tee "$OUT/final_pass.log"
