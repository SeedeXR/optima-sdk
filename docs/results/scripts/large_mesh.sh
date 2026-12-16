#!/bin/bash
# Wall-clock time, file reading and writing included, of each optima command on a mesh of about one
# million triangles: the numbers in the README. Prints the minimum of five rounds and the peak memory.
#
# Usage: large_mesh.sh <optima executable>      (macOS or Linux; needs python3 for the mesh)
set -euo pipefail
OPTIMA="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
cd "$WORK"
python3 -I "$HERE/make_test_mesh.py" . 1024 512 >/dev/null

measure() {   # measure <label> <arguments...>
    python3 -I - "$OPTIMA" "$@" <<'PY'
import resource, subprocess, sys, time
optima, label, *arguments = sys.argv[1:]
times = []
for _ in range(5):
    start = time.perf_counter()
    subprocess.run([optima, *arguments], check=True, stdout=subprocess.DEVNULL)
    times.append(time.perf_counter() - start)
peak = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss / (2**20 if sys.platform == "darwin" else 2**10)
print(f"{label:42} {min(times):7.2f} s   {peak:6.0f} MiB")
PY
}

"$OPTIMA" --version
echo "$(uname -srm), input: $("$OPTIMA" validate bumpy.obj)"
printf '%-42s %9s   %10s\n' command minimum "peak memory"
measure "simplify to 25%"               simplify bumpy.obj -o a.glb --ratio 0.25
measure "simplify to 10%"               simplify bumpy.obj -o b.glb --ratio 0.1
measure "lod, three levels"             lod bumpy.obj --ratios 0.5,0.25,0.1 --prefix l
measure "remesh, 200 pixels"            remesh bumpy.obj -o r.glb --on-screen-size 200
measure "atlas of the 10% mesh"         atlas b.glb -o c.glb --size 2048
measure "bake normals, 2048 x 2048"     bake bumpy.obj c.glb --size 2048 --normal n.png
measure "bake AO, 1024 x 1024, 32 rays" bake bumpy.obj c.glb --size 1024 --ao o.png --ao-rays 32
