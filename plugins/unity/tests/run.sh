#!/usr/bin/env bash
# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#
# Runs the EditMode tests of the Unity package in a temporary project that installs it from disk.
#   plugins/unity/tests/run.sh            batch mode; results in build-plugin/unity/results.xml
#   plugins/unity/tests/run.sh --window   with the editor window: runs the menu item and saves
#                                         build-plugin/unity/screenshot.png
# Environment: UNITY (the editor executable), OPTIMA (the CLI; else PATH, else built into build-plugin/rel),
# PACKAGE (where the manifest gets the package; default file:plugins/unity/com.seedexr.optima).
# Exits non-zero on any failure. Restores the editor's global preferences afterwards.
set -uo pipefail

repo=$(cd "$(dirname "$0")/../../.." && pwd)
package="$repo/plugins/unity/com.seedexr.optima"
unity=${UNITY:-/Applications/Unity/Hub/Editor/6000.4.8f1/Unity.app/Contents/MacOS/Unity}
out="$repo/build-plugin/unity"
mkdir -p "$out"

if [ -z "${OPTIMA:-}" ]; then
  OPTIMA=$(command -v optima || true)
  if [ -z "$OPTIMA" ]; then
    OPTIMA="$repo/build-plugin/rel/optima"
    if [ ! -x "$OPTIMA" ]; then
      cmake -S "$repo" -B "$repo/build-plugin/rel" -G Ninja -DCMAKE_BUILD_TYPE=Release -DOPTIMA_WITH_LEAN=OFF >/dev/null &&
        cmake --build "$repo/build-plugin/rel" --target optima >/dev/null || { echo "Building optima failed" >&2; exit 1; }
    fi
  fi
fi
export OPTIMA
[ -x "$unity" ] || { echo "Unity not found at $unity; set UNITY" >&2; exit 1; }

project=$(mktemp -d "${TMPDIR:-/tmp}/optima-unity-XXXXXX")
name=$(basename "$project")
prefs=com.unity3d.UnityEditor5.x
if [ "$(uname)" = Darwin ]; then defaults export "$prefs" "$out/prefs.plist" 2>/dev/null; fi
cleanup() {
  rm -rf "$project"
  if [ "$(uname)" = Darwin ]; then  # the editor records the last project and makes per-project files
    [ -f "$out/prefs.plist" ] && defaults import "$prefs" "$out/prefs.plist" && rm "$out/prefs.plist"
    defaults delete "unity.DefaultCompany.$name" 2>/dev/null
    rm -f "$HOME/Library/Preferences/unity.DefaultCompany.$name.plist"
    rm -rf "$HOME/Library/Application Support/DefaultCompany/$name"
  fi
}
trap cleanup EXIT

mkdir -p "$project/Assets" "$project/Packages" "$project/ProjectSettings"
echo "m_EditorVersion: 6000.4.8f1" > "$project/ProjectSettings/ProjectVersion.txt"  # not a new project: no template packages
cat > "$project/Packages/manifest.json" <<EOF
{
  "dependencies": {
    "com.seedexr.optima": "${PACKAGE:-file:$package}",
    "com.unity.test-framework": "1.6.0",
    "com.unity.modules.imageconversion": "1.0.0"
  },
  "testables": ["com.seedexr.optima"]
}
EOF

if [ "${1:-}" = --window ]; then
  rm -f "$out/screenshot.png"
  "$unity" -projectPath "$project" -executeMethod Seedexr.Optima.Tests.Screenshot.Run \
    -screenshot "$out/screenshot.png" -logFile "$out/window.log"
  status=$?
  grep "^optima" "$out/window.log"
  [ $status -eq 0 ] && [ -f "$out/screenshot.png" ] || { echo "FAILED (exit $status); see $out/window.log"; exit 1; }
  echo "Screenshot: $out/screenshot.png"
  exit 0
fi

rm -f "$out/results.xml"
"$unity" -batchmode -nographics -projectPath "$project" -runTests -testPlatform EditMode \
  -testResults "$out/results.xml" -logFile "$out/editor.log"
status=$?
if [ ! -f "$out/results.xml" ]; then
  grep -E "error CS|Aborting|Exception" "$out/editor.log" | sort -u | head -20
  echo "FAILED: no results (exit $status); see $out/editor.log"
  exit 1
fi
grep -o '<test-case [^>]*' "$out/results.xml" | sed -E 's/.* name="([^"]*)".* result="([^"]*)".* duration="([^"]*)".*/\2  \1  (\3 s)/'
awk '/<test-case /{ failed = /result="Failed"/ } failed && /<message>/{ show = 1 }
     show { end = /]]>/; gsub(/^ *|<message><!\[CDATA\[|]]><\/message>/, ""); if ($0 != "") print "    " $0; if (end) show = 0 }' \
  "$out/results.xml"
grep -o '<test-run [^>]*' "$out/results.xml" | grep -oE '(total|passed|failed|skipped)="[0-9]+"' | tr '\n' ' '
echo
[ $status -eq 0 ] && echo "PASSED" || { echo "FAILED (exit $status)"; exit 1; }
