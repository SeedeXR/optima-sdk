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
mac=$([ "$(uname)" = Darwin ] && echo 1 || echo 0)

OPTIMA=${OPTIMA:-$(command -v optima || true)}
[ -x "$OPTIMA" ] || { echo "Set OPTIMA to the optima executable, or put optima on PATH" >&2; exit 1; }
export OPTIMA
[ -x "$unity" ] || { echo "Unity not found at $unity; set UNITY" >&2; exit 1; }
if [ "${1:-}" = --window ] && [ $mac = 1 ] && ioreg -n Root -d1 | grep -q '"CGSSessionScreenIsLocked"=Yes'; then
  echo "The screen is locked: the editor cannot read its own window and crashes. Unlock it, then run --window again." >&2
  exit 1
fi

saved="$out/prefs-backup"  # not in TMPDIR, which macOS empties
prefs=com.unity3d.UnityEditor5.x
editor_prefs="$HOME/Library/Preferences/Unity/Editor-5.x"  # layouts, overlays, shortcuts
lock="${XDG_CACHE_HOME:-$HOME/Library/Caches}/optima-unity-test.lock"
project= locked=0 backed_up=0

# No editor of the temporary project may outlive the script: it would write the preferences after they are restored.
# The pattern also finds its asset import workers, which get the project as /private/var/...
stop_editors() {
  local mine="MacOS/Unity -.*$(basename "$project")"
  pkill -f -- "$mine" || return 0
  for _ in $(seq 20); do pgrep -f -- "$mine" >/dev/null || return 0; sleep 0.5; done
  pkill -9 -f -- "$mine"
  while pgrep -f -- "$mine" >/dev/null; do sleep 0.5; done
}

cleanup() {
  trap '' INT TERM HUP  # a second Ctrl-C must not cut the restore short
  [ -n "${watchdog:-}" ] && kill "$watchdog" 2>/dev/null
  if [ -n "$project" ]; then
    stop_editors
    rm -rf "$project"
    if [ $mac = 1 ]; then  # files the editor made for the project
      local name; name=$(basename "$project")
      defaults delete "unity.DefaultCompany.$name" 2>/dev/null
      rm -f "$HOME/Library/Preferences/unity.DefaultCompany.$name.plist"
      rm -rf "$HOME/Library/Application Support/DefaultCompany/$name"
    fi
  fi
  rm -rf "$saved.partial"
  if [ $backed_up = 1 ]; then  # the editor records the last project, window frames and layouts
    # import alone would keep keys that the editor added; ditto copies into the folder, never inside it
    { defaults delete "$prefs" 2>/dev/null; defaults import "$prefs" "$saved/prefs.plist"; } &&
      { [ ! -d "$saved/editor" ] || { rm -rf "$editor_prefs" && ditto "$saved/editor" "$editor_prefs"; }; } &&
      rm -rf "$saved" ||
      echo "Could not restore the editor's preferences; they are saved in \"$saved\" (run this script for the commands)" >&2
  fi
  [ $locked = 1 ] && rm -rf "$lock"
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP

# One run at a time: two runs would each restore what the other changed. mkdir is atomic.
mkdir -p "$(dirname "$lock")"
if ! mkdir "$lock" 2>/dev/null; then
  sleep 1  # a run that has just taken the lock writes its pid now
  other=$(cat "$lock/pid" 2>/dev/null)
  if [ -n "$other" ] && kill -0 "$other" 2>/dev/null; then
    echo "Another run (pid $other) is going. Wait for it, then run this again." >&2
    exit 1
  fi
  rm -rf "$lock"  # left by a run that was killed
  mkdir "$lock" 2>/dev/null || { echo "Could not take the lock $lock" >&2; exit 1; }
fi
locked=1
echo $$ > "$lock/pid"

# Restoring the preferences at the end would undo what another editor saved in the meantime.
if running=$(pgrep -x Unity); then
  echo "A Unity editor is running (pid $(echo $running)). Close it, then run this again." >&2
  exit 1
fi

if [ $mac = 1 ]; then
  if [ -e "$saved" ]; then
    echo "\"$saved\" holds the preferences saved by an earlier run that could not restore them. Restore them with" >&2
    echo "  defaults delete $prefs; defaults import $prefs \"$saved/prefs.plist\"" >&2
    echo "  rm -rf \"$editor_prefs\"; ditto \"$saved/editor\" \"$editor_prefs\"" >&2
    echo "then delete \"$saved\"." >&2
    exit 1
  fi
  # Under another name until complete: an interrupted copy must never look like a backup.
  rm -rf "$saved.partial"
  mkdir -p "$saved.partial" && defaults export "$prefs" "$saved.partial/prefs.plist" &&
    { [ ! -d "$editor_prefs" ] || cp -Rp "$editor_prefs" "$saved.partial/editor"; } &&
    mv "$saved.partial" "$saved" ||
    { echo "Could not save the editor's preferences to \"$saved\"" >&2; exit 1; }
  backed_up=1
fi

project=$(mktemp -d "${TMPDIR:-/tmp}/optima-unity-XXXXXX")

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
