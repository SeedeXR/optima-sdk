#!/usr/bin/env bash
# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#
# Builds and validates the Blender extension, installs it into a temporary Blender user folder, and runs the
# headless tests and then the test with Blender's window open. Exits non-zero on any failure.
#
#   plugins/blender/tests/run.sh               # both
#   plugins/blender/tests/run.sh --headless    # without a display
#
# BLENDER and OPTIMA choose the executables. Scratch files go to build-plugin/tests/. Your own Blender
# settings are never read or changed: BLENDER_USER_RESOURCES points into the scratch folder.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
TESTS="$ROOT/plugins/blender/tests"
SCRATCH="$ROOT/build-plugin/tests"

BLENDER="${BLENDER:-$(command -v blender || echo /Applications/Blender.app/Contents/MacOS/Blender)}"
if [ -z "${OPTIMA:-}" ]; then
  for candidate in "$(command -v optima || true)" "$ROOT/build-work/rel/optima" "$ROOT/build-plugin/rel/optima"; do
    if [ -n "$candidate" ] && [ -x "$candidate" ]; then OPTIMA="$candidate"; break; fi
  done
fi
[ -x "$BLENDER" ] || { echo "Blender not found: set BLENDER" >&2; exit 2; }
[ -x "${OPTIMA:-}" ] || { echo "optima not found: set OPTIMA, or build it (docs/installation.md)" >&2; exit 2; }
echo "Blender: $("$BLENDER" --version 2>/dev/null | head -1)"
echo "optima:  $("$OPTIMA" --version)"

rm -rf "$SCRATCH"
mkdir -p "$SCRATCH/user" "$SCRATCH/tmp"
export BLENDER_USER_RESOURCES="$SCRATCH/user" TMPDIR="$SCRATCH/tmp"
blender() { "$BLENDER" --factory-startup "$@"; }

echo "== build, validate and install the extension"
blender --command extension build --source-dir "$ROOT/plugins/blender/optima" --output-dir "$SCRATCH"
blender --command extension validate "$SCRATCH/optima-"*.zip
blender --command extension install-file -r user_default -e "$SCRATCH/optima-"*.zip

echo "== headless"
blender --background --python-exit-code 1 --python "$TESTS/test_headless.py" -- "$OPTIMA" "$SCRATCH" \
  > "$SCRATCH/headless.log" 2>&1 || { cat "$SCRATCH/headless.log"; echo "headless tests failed" >&2; exit 1; }
grep -E '^(ok|FAIL|--)|passed|failure' "$SCRATCH/headless.log"
! grep -B2 -A12 Traceback "$SCRATCH/headless.log" || { echo "a Python error in the headless run" >&2; exit 1; }

if [ "${1:-}" != "--headless" ]; then
  echo "== with the window open"
  blender --enable-event-simulate --no-window-focus --window-geometry 0 0 1600 1000 \
    --python "$TESTS/test_window.py" -- "$OPTIMA" "$SCRATCH" \
    > "$SCRATCH/window.log" 2>&1 || { cat "$SCRATCH/window.log"; echo "window test failed" >&2; exit 1; }
  grep -E '^(ok|FAIL)|passed|failure' "$SCRATCH/window.log"
  ! grep -B2 -A12 Traceback "$SCRATCH/window.log" || { echo "a Python error in the window run" >&2; exit 1; }
fi
echo "all Blender tests passed; logs and screenshots in build-plugin/tests/"
