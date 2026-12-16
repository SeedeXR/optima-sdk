#!/bin/bash
# Runs one single-variable benchmark experiment in a fresh debian:bookworm-slim container
# that has the optima tree mounted read-only.
#
# Usage: linux_ab.sh <compiler|stdlib|allocator> [<optima source dir>] [<results dir>]
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
EXP="${1:?experiment required: compiler | stdlib | allocator}"
SRC="$(cd "${2:-$HERE/../../..}" && pwd)"
OUT="${3:-${TMPDIR:-/tmp}/optima_linux_ab}"
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"

docker run --rm \
    -v "$SRC":/src:ro \
    -v "$OUT":/out \
    -v "$HERE":/scripts:ro \
    debian:bookworm-slim bash "/scripts/linux_ab_in_container.sh" "$EXP" 2>&1 | tee "$OUT/linux_${EXP}_summary.txt"
