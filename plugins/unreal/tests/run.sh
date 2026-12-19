#!/bin/sh
# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#
# Tests the Unreal plugin inside Unreal Engine 5.9: headless, then once with the editor window.
#
#   plugins/unreal/tests/run.sh [--headless]
#
# Makes a scratch project in build-plugin/ue-test/ with the plugin copied into its Plugins/ folder.
# UE_ROOT    the folder of Unreal Engine 5.9, the one that holds Engine/ (required)
# OPTIMA     the optima executable (default: optima on PATH)
# UE_TIMEOUT seconds for the run with the window (default 3600: the first start compiles shaders)
set -eu

tests=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$tests/../../.." && pwd)
UE_ROOT=${UE_ROOT:-}
OPTIMA=${OPTIMA:-$(command -v optima || true)}
work="$root/build-plugin/ue-test"
project="$work/OptimaTest"

[ -x "$OPTIMA" ] || { echo "Set OPTIMA to the optima executable (cmake --build gives build/<dir>/optima)." >&2; exit 2; }
[ -x "$UE_ROOT/Engine/Binaries/Mac/UnrealEditor-Cmd" ] || { echo "Set UE_ROOT to the folder of Unreal Engine 5.9, the one that holds Engine/." >&2; exit 2; }

# A fresh project with the plugin installed as a user installs it. The engine caches stay between runs.
rm -rf "$project/Plugins" "$project/Content" "$project/Config" "$project/Saved/Logs" "$work"/*.png "$work"/*.log "$work"/*.obj "$work"/*.mtl
mkdir -p "$project/Plugins"
cp -R "$root/plugins/unreal/Optima" "$project/Plugins/"
cat > "$project/OptimaTest.uproject" <<'EOF'
{
  "FileVersion": 3,
  "EngineAssociation": "5.9",
  "Plugins": [ { "Name": "Optima", "Enabled": true } ]
}
EOF
export OPTIMA OPTIMA_TEST_WORK="$work" OPTIMA_TEST_DIR="$tests"
# A derived data cache of its own: a Zen sandbox that only these tests use, kept between runs, so results do not
# depend on what other projects cached, and these runs add nothing to the user's cache.
ddc="-ddc=(ZenLocal(Sandbox=OptimaTests))"

# Prints the OPTIMA_TEST lines of a log and fails unless it ends with the OK marker.
verdict() {
    grep -E "OPTIMA_TEST|Traceback" "$1" | sed 's/^\[[^]]*\]\[[^]]*\]//' || true
    tail -n 400 "$1" | grep -q "OPTIMA_TEST OK" && ! grep -q "OPTIMA_TEST FAILED" "$1"
}

echo "== headless: UnrealEditor-Cmd -run=pythonscript"
"$UE_ROOT/Engine/Binaries/Mac/UnrealEditor-Cmd" "$project/OptimaTest.uproject" -run=pythonscript \
    -script="$tests/test_headless.py" -nullrhi -unattended -nop4 -nosplash -nosound "$ddc" -stdout -FullStdOutLogOutput \
    > "$work/headless.log" 2>&1 || true
verdict "$work/headless.log" || { echo "headless: FAILED, log in $work/headless.log"; exit 1; }
echo "headless: OK"
[ "${1:-}" = "--headless" ] && exit 0

echo "== editor window: UnrealEditor -ExecutePythonScript"
"$UE_ROOT/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$project/OptimaTest.uproject" \
    -ExecutePythonScript="$tests/test_editor.py" -unattended -nop4 -nosplash -nosound "$ddc" -abslog="$work/editor.log" \
    > /dev/null 2>&1 &
editor=$!
waited=0
while kill -0 $editor 2>/dev/null; do
    sleep 5
    waited=$((waited + 5))
    [ $waited -lt "${UE_TIMEOUT:-3600}" ] || { kill $editor; echo "editor window: timed out after $waited s"; exit 1; }
done
verdict "$work/editor.log" || { echo "editor window: FAILED, log in $work/editor.log"; exit 1; }
echo "editor window: OK, screenshots in $work"
