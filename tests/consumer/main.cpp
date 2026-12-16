// Reduces a mesh to a quarter of its triangles through the public API:  consumer <in> <out>
#include <iostream>

#include <optima/optima.h>

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    optima::Mesh input, output;
    optima::MeshLoadInfo info;
    std::string error;
    if (!optima::loadMeshFile(argv[1], {}, input, info, error)) {
        std::cerr << error << "\n";
        return 1;
    }
    optima::SimplifySettings settings;
    settings.triangleRatio = 0.25f;
    const auto result = optima::simplify(input, output, settings);
    if (!optima::saveMeshFile(argv[2], output, {}, error)) {
        std::cerr << error << "\n";
        return 1;
    }
    std::cout << result.trianglesBefore << " -> " << result.trianglesAfter << " triangles\n";
}
