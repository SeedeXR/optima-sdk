#!/bin/bash
# Where the simplifier's time goes on macOS: under the system allocator, and under the arena of
# allocator_headroom.sh. Runs the simplification of one large mesh twice, once with the arena
# library inserted into the process, samples each process every millisecond with `sample`, and
# prints the leaf functions that belong to the allocator in use, with their sample counts and
# the share of all samples. Sampling is statistical: counts move by a few percent between runs.
#
# Usage: allocator_profile_macos.sh <optima_system> <libarena.dylib> <mesh.obj> <out.txt>
# The two binaries are produced by allocator_headroom.sh in its output directory. Needs `sample`
# (part of macOS). Writes <out.txt>.system.txt and <out.txt>.arena.txt (the full `sample` reports)
# next to <out.txt>.
set -uo pipefail

BIN="$1"; ARENA="$2"; MESH="$3"; OUT="$4"
[ -x "$BIN" ] && [ -r "$ARENA" ] && [ -r "$MESH" ] || { echo "usage: $0 <optima_system> <libarena.dylib> <mesh.obj> <out.txt>"; exit 2; }

profile() {   # profile <name> [variable=value ...]: one run of ratio 0.10, sampled for 4 seconds
    local name=$1; shift
    env "$@" "$BIN" simplify "$MESH" -o /dev/null --ratio 0.10 >/dev/null 2>&1 &
    local pid=$!
    sleep 0.7   # the mesh is read first; sampling starts when the simplification is under way
    sample "$pid" 4 1 -file "$OUT.$name.txt" >/dev/null 2>&1
    wait "$pid"
}

echo "## host: macOS $(sw_vers -productVersion 2>/dev/null), $(uname -rm), $(sysctl -n machdep.cpu.brand_string 2>/dev/null)"
echo "## binary: $(basename "$BIN"); simplification of $(basename "$MESH") to ratio 0.10, sampled every 1 ms for 4 s"
echo "## allocator leaves = samples whose leaf function is in the allocator, in operator new/delete, or in the stubs that forward to them"

profile system
profile arena DYLD_INSERT_LIBRARIES="$ARENA"

for name in system arena; do
    f="$OUT.$name.txt"
    total=$(grep -m1 -E '^ *[0-9]+ Thread_[0-9]+' "$f" | awk '{print $1}')
    [ -n "$total" ] || { echo "$name: no samples collected"; continue; }
    echo
    echo "$name allocator: $total samples"
    n=$(grep -n 'Sort by top of stack' "$f" | tail -n 1 | cut -d: -f1)
    if [ "$name" = system ]; then
        leaves=$(tail -n +"$((n + 1))" "$f" | grep -E '\(in libsystem_malloc\.dylib\)|operator new|\$operator delete|DYLD-STUB\$operator')
    else
        leaves=$(tail -n +"$((n + 1))" "$f" | grep -E '\(in libarena\.dylib\)')
    fi
    echo "$leaves" | awk -v total="$total" '
        { c = $NF; count[$0] = c; sum += c }   # every line of this section ends with its count
        END { for (l in count) printf "%6d  %5.1f%%  %s\n", count[l], 100 * count[l] / total, l; printf "%6d  %5.1f%%  = allocator leaves in total\n", sum, 100 * sum / total }' | sort -k1,1nr
done
echo
echo "full reports: $OUT.system.txt, $OUT.arena.txt"
