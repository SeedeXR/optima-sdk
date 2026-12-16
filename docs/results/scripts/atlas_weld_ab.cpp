// atlas_weld_ab.cpp — what welding coincident positions does to atlas generation.
//
// GPU-oriented formats (glTF, STL) split one shared position across hard-normal creases and UV
// seams. Loaded without welding, no two triangles share an edge, so chart growth has nothing to
// grow along. The program loads one file both ways and runs the same atlas settings on each,
// printing vertices, triangles, charts, fill, stretch and the time the atlas stage took. Every
// variant is repeated and the minimum and median are reported.
//
// Build against the native Release library:
//   c++ -O2 -std=c++20 -ffp-contract=off -DNDEBUG -I<optima>/include atlas_weld_ab.cpp \
//       <optima>/build/liboptima.a -o atlas_weld_ab
// Run: atlas_weld_ab <mesh.glb|mesh.obj> [size=512] [gutter=4] [repetitions=7]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "optima/optima.h"

using namespace optima;

namespace {

void runVariant(const char* label, const char* path, bool weld, const AtlasSettings& as, int reps) {
    std::vector<double> seconds;
    AtlasResult last{};
    Index verts = 0, tris = 0;
    for (int i = 0; i < reps; ++i) {
        Mesh m;
        MeshLoadInfo info;
        std::string err;
        MeshLoadOptions lo;
        lo.weldPositions = weld;
        if (!loadMeshFile(path, lo, m, info, err)) {
            std::fprintf(stderr, "%s: %s\n", label, err.c_str());
            std::exit(1);
        }
        verts = m.vertexCount();
        tris = m.triangleCount();
        const auto t0 = std::chrono::steady_clock::now();
        last = generateAtlas(m, as);
        seconds.push_back(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    }
    std::sort(seconds.begin(), seconds.end());
    const double median = seconds[seconds.size() / 2];
    std::printf("%-9s vertices=%-6u triangles=%-6u charts=%-5u fill=%.4f maxStretch=%.3f mapped=%u/%u "
                "atlas_seconds min=%.6f median=%.6f (%d repetitions)\n",
                label, unsigned(verts), unsigned(tris), last.charts, double(last.fillRatio),
                double(last.maxStretch), last.mappedTriangles, unsigned(tris), seconds.front(), median, reps);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: atlas_weld_ab <mesh> [size=512] [gutter=4] [repetitions=7]\n");
        return 2;
    }
    AtlasSettings as;
    as.mode = ChartMode::Regenerate;
    as.width = as.height = argc > 2 ? uint32_t(std::atoi(argv[2])) : 512;
    as.gutter = argc > 3 ? uint32_t(std::atoi(argv[3])) : 4;
    const int reps = argc > 4 ? std::atoi(argv[4]) : 7;
    runVariant("welded", argv[1], true, as, reps);
    runVariant("unwelded", argv[1], false, as, reps);
    return 0;
}
