#!/bin/bash
# Runs a fixed list of optima commands on one input mesh and prints one line per output
# file: "<input> <stage> <sha256>" (or MISSING when a command produced no file). Run it under
# several toolchains and diff the results. Command summaries go to /dev/null, errors stay visible.
#
# Usage: repro_stages.sh <optima binary> <input.obj> <output directory>
set -uo pipefail

OPT="$1"
IN="$2"
OUT="$3"
NAME="$(basename "$IN" .obj)"
rm -rf "$OUT"
mkdir -p "$OUT"
cd "$OUT" || exit 2

hash_of() {
    if [ -f "$1" ]; then
        if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1
        else shasum -a 256 "$1" | cut -d' ' -f1; fi
    else
        echo "MISSING"
    fi
}
emit() {   # emit <stage> <file>
    echo "$NAME $1 $(hash_of "$2")"
}

"$OPT" simplify "$IN" -o simplify.obj --ratio 0.25 >/dev/null             && emit simplify_obj simplify.obj
"$OPT" simplify "$IN" -o simplify.glb --ratio 0.25 >/dev/null             && emit simplify_glb simplify.glb
"$OPT" simplify "$IN" -o simplify_sym.glb --ratio 0.10 --symmetry >/dev/null && emit simplify_sym simplify_sym.glb
"$OPT" simplify "$IN" -o simplify_dev.glb --max-deviation 0.02 >/dev/null && emit simplify_dev simplify_dev.glb
"$OPT" atlas "$IN" -o atlas_input.glb --size 512 --gutter 4 >/dev/null    && emit atlas_input atlas_input.glb
"$OPT" atlas "$IN" -o atlas_preserve.glb --size 512 --gutter 4 --preserve >/dev/null && emit atlas_preserve atlas_preserve.glb
"$OPT" atlas simplify.glb -o atlas_of_lod.glb --size 512 --gutter 4 >/dev/null && emit atlas_of_lod atlas_of_lod.glb
"$OPT" lod "$IN" --ratios 0.5,0.25,0.1 --prefix lod --ext .glb >/dev/null
for i in 0 1 2; do emit "lod$i" "lod_lod$i.glb"; done
"$OPT" remesh "$IN" -o remesh.glb --on-screen-size 64 --hole-filling medium >/dev/null && emit remesh remesh.glb
"$OPT" bake "$IN" atlas_of_lod.glb --size 512 --normal normal.png --ao ao.png --ao-rays 32 >/dev/null
emit bake_normal normal.png
emit bake_ao ao.png
"$OPT" repair "$IN" -o repair.glb >/dev/null                               && emit repair repair.glb
