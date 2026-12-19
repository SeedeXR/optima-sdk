#!/usr/bin/env bash
# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#
# Runs the EditMode tests of the Unity package in a temporary project that installs it from disk.
#   plugins/unity/tests/run.sh            batch mode; results in build-plugin/unity/results.xml
#   plugins/unity/tests/run.sh --window   with the editor window: runs the menu item and saves
#                                         build-plugin/unity/screenshot.png
# Environment: OPTIMA (the CLI; else the one on PATH), UNITY (the editor executable), PACKAGE (where the manifest
# gets the package; default file:plugins/unity/com.seedexr.optima), TIMEOUT (seconds for the editor, default 600).
# Exits non-zero on any failure. The editor's global preferences and layouts are restored on every exit.
set -uo pipefail

repo=$(cd "$(dirname "$0")/../../.." && pwd)
package="$repo/plugins/unity/com.seedexr.optima"
unity=${UNITY:-/Applications/Unity/Hub/Editor/6000.4.8f1/Unity.app/Contents/MacOS/Unity}
out="$repo/build-plugin/unity"
mkdir -p "$out"

OPTIMA=${OPTIMA:-$(command -v optima || true)}
[ -x "$OPTIMA" ] || { echo "Set OPTIMA to the optima executable, or put optima on PATH" >&2; exit 1; }
export OPTIMA
[ -x "$unity" ] || { echo "Unity not found at $unity; set UNITY" >&2; exit 1; }

# The runner restores the editor's global preferences when it ends, which would undo what another editor saved in
# the meantime: run it only while no editor runs.
if running=$(pgrep -x Unity); then
  echo "A Unity editor is running (pid $(echo $running)). Close it, then run this again." >&2
  exit 1
fi

project=$(mktemp -d "${TMPDIR:-/tmp}/optima-unity-XXXXXX")
name=$(basename "$project")
saved="$out/prefs-backup"  # not in TMPDIR, which macOS empties
prefs=com.unity3d.UnityEditor5.x
editor_prefs="$HOME/Library/Preferences/Unity/Editor-5.x"  # layouts, overlays, shortcuts
if [ "$(uname)" = Darwin ]; then
  if [ -e "$saved" ]; then
    echo "$saved holds the preferences saved by an earlier run that could not restore them. Restore them with" >&2
    echo "  defaults delete $prefs; defaults import $prefs $saved/prefs.plist" >&2
    echo "  rm -rf \"$editor_prefs\"; cp -Rp $saved/editor \"$editor_prefs\"" >&2
    echo "then delete $saved." >&2
    rm -rf "$project"
    exit 1
  fi
  mkdir -p "$saved" && defaults export "$prefs" "$saved/prefs.plist" &&
    { [ ! -d "$editor_prefs" ] || cp -Rp "$editor_prefs" "$saved/editor"; } ||
    { echo "Could not save the editor's preferences to $saved" >&2; rm -rf "$saved" "$project"; exit 1; }
fi

# No editor of the temporary project may outlive the script: it would write the preferences after they are restored.
# The pattern also finds its asset import workers, which get the project as /private/var/...
mine="MacOS/Unity -.*$name"
stop_editors() {
  pkill -f -- "$mine" || return 0
  for _ in $(seq 20); do pgrep -f -- "$mine" >/dev/null || return 0; sleep 0.5; done
  pkill -9 -f -- "$mine"
  while pgrep -f -- "$mine" >/dev/null; do sleep 0.5; done
}

cleanup() {
  trap '' INT TERM HUP  # a second Ctrl-C must not cut the restore short
  [ -n "${watchdog:-}" ] && kill "$watchdog" 2>/dev/null
  stop_editors
  rm -rf "$project"
  if [ "$(uname)" = Darwin ]; then  # the editor records the last project, window frames and layouts
    defaults delete "unity.DefaultCompany.$name" 2>/dev/null
    rm -f "$HOME/Library/Preferences/unity.DefaultCompany.$name.plist"
    rm -rf "$HOME/Library/Application Support/DefaultCompany/$name"
    # import alone would keep keys that the editor added
    { defaults delete "$prefs" 2>/dev/null; defaults import "$prefs" "$saved/prefs.plist"; } &&
      { [ ! -d "$saved/editor" ] || { rm -rf "$editor_prefs" && cp -Rp "$saved/editor" "$editor_prefs"; }; } &&
      rm -rf "$saved" ||
      echo "Could not restore the editor's preferences; they are saved in $saved (run this script for the commands)" >&2
  fi
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP

# Runs the editor with a time limit: a modal dialog (a wrong PACKAGE, a crash report) would wait forever.
editor() {
  "$unity" -projectPath "$project" "$@" &
  local pid=$!
  perl -e 'sleep shift; print STDERR "Timed out\n"; kill 9, shift' "${TIMEOUT:-600}" "$pid" &
  watchdog=$!
  wait "$pid"
  local status=$?
  kill "$watchdog" 2>/dev/null
  watchdog=
  stop_editors
  return $status
}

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
  mkdir -p "$project/Assets/Editor"
  cp "$repo/plugins/unity/tests/Screenshot.cs" "$project/Assets/Editor/"
  editor -executeMethod Screenshot.Run -screenshot "$out/screenshot.png" -logFile "$out/window.log"
  status=$?
  grep "^optima" "$out/window.log"
  [ $status -eq 0 ] && [ -f "$out/screenshot.png" ] || { echo "FAILED (exit $status); see $out/window.log"; exit 1; }
  echo "Screenshot: $out/screenshot.png"
  exit 0
fi

rm -f "$out/results.xml"
editor -batchmode -nographics -runTests -testPlatform EditMode -testResults "$out/results.xml" -logFile "$out/editor.log"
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
