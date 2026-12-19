// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include "optima/optima.h"

namespace {

/// The extension of a path in small letters, with its dot.
std::string extensionOf(const std::string& path) {
    std::string ext = std::filesystem::path(path).extension().string();
    for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}

void printHelp() {
    std::cout
        << "optima " << optima::versionString() << " (queue: " << optima_pq_implementation() << ")\n"
        << "Usage: optima <command> [options]\n\n"
        << "Commands:\n"
        << "  info     <in>                       Print mesh statistics JSON\n"
        << "  validate <in>                       Validate mesh integrity\n"
        << "  repair   <in> -o <out>              Weld, fix winding, recompute normals\n"
        << "             --weld-distance <f>      Weld distance (default 0 = 1e-6 of the diagonal)\n"
        << "             --t-junctions <f>        Split edges at vertices up to <f> away (0 = 1e-6 of the diagonal)\n"
        << "             --remove-interior <n>    Remove parts enclosed by others, n voxels per diagonal\n"
        << "             --remove-hidden <n>      Remove triangles that cannot be seen from outside, n rays per point (128)\n"
        << "  simplify <in> -o <out> [opts]       QEM edge-collapse reduction\n"
        << "             --ratio <f>              Target triangle ratio (default 0.5)\n"
        << "             --triangles <n>          Target triangle count\n"
        << "             --max-deviation <f>      Max geometric deviation\n"
        << "             --on-screen-size <n>     On-screen pixel budget\n"
        << "             --quadric-dev            Use fast quadric deviation estimate\n"
        << "             --original-verts         Place vertices only at original endpoints\n"
        << "             --symmetry               Preserve bilateral symmetry\n"
        << "             --no-boundary            Do not protect open boundaries\n"
        << "             --no-cards               Reduce leaves and other small open parts like everything else\n"
        << "  remesh   <in> -o <out> [opts]       Solid voxel remeshing\n"
        << "             --on-screen-size <n>     Target screen resolution (default 128)\n"
        << "             --voxel-size <f>         Explicit voxel edge length\n"
        << "             --hole-filling <lvl>     none|low|medium|high (default medium)\n"
        << "             --max-triangles <n>      Triangle target; accuracy goes first\n"
        << "  atlas    <in> -o <out> [opts]       Generate non-overlapping UV atlas\n"
        << "             --size <n>               Atlas resolution (default 1024)\n"
        << "             --gutter <n>             Gutter pixels (default 4)\n"
        << "             --preserve               Preserve existing UV islands\n"
        << "  bake     <high> <low> [opts]        Bake maps from high-res onto low-res UVs\n"
        << "             --size <n>               Texture resolution (default 512)\n"
        << "             -o <out>                 Write <low> with all materials of <high> combined into one set of textures\n"
        << "             --normal <out.png>       Bake tangent-space normal map\n"
        << "             --flip-green             Green points down (DirectX, Unreal Engine)\n"
        << "             --displacement <out.png> Bake the distance to the high mesh, 16-bit grey; .exr: the distances, 32-bit\n"
        << "             --displacement-scale <f> Distance at full black and white (default: measured)\n"
        << "             --opacity <out.png>      Bake opacity through all layers (alpha of --color-in, or solid)\n"
        << "             --projection <mode>      closest or raycast (default closest)\n"
        << "             --ao <out.png>           Bake ambient occlusion map\n"
        << "             --ao-rays <n>            Rays per texel (default 32)\n"
        << "             --color-in <in.png> --color-out <out.png>\n"
        << "  lod      <in> --ratios r1,r2,... --prefix <out_prefix> [--ext .glb]\n"
        << "  merge    <in> <in> ... -o <out>     Join several files into one, each with its materials\n"
        << "  billboard <in> -o <out.glb>         Quads that show the model from far away, cut out\n"
        << "             --planes <n>             Vertical planes at even angles, a quad for each side (default 3)\n"
        << "             --no-top                 Leave out the quad across that shows it from above and below\n"
        << "             --size <n>               Image size (default 1024)\n"
        << "             --cloud <n>              A billboard cloud instead: up to n planes (48 is good, 64 at most)\n"
        << "             --tolerance <f>          Cloud: how far a triangle may lie from its plane, share of the size (0.02, 0.001 at least)\n"
        << "  impostor <in> -o <out.glb>          The model from many directions, for an impostor shader\n"
        << "             --frames <n>             Directions along each side of the grid (default 12)\n"
        << "             --frame-size <n>         Pixels of one frame (default 128)\n"
        << "             --sphere                 From all round, not only from above\n"
        << "             Also writes <out>_normal.png, <out>_depth.png and <out>.json, the layout\n"
        << "  occluder <in> -o <out>              A closed mesh inside the model, for occlusion culling\n"
        << "             --triangles <n>          Goal (default 256)\n"
        << "             --resolution <n>         Voxels along the diagonal (default 128)\n"
        << "  pipeline <spec.json>                Run declarative JSON pipeline\n"
        << "  platform                            Print host platform & SIMD info JSON\n\n"
        << "Global option: --queue default|native   Heap used for simplification\n"
        << "             (default = the Lean 4 machine-checked heap in builds that have it)\n";
}

/// Options of a command, as "--name:kind". Kinds: s text, m mesh file, i image file, f positive
/// number, g .png file, p projection, z number >= 0, r ratio in (0, 1], R comma-separated ratios, n positive integer,
/// N integer >= 0, h hole-filling level, - no value.
struct Command {
    const char* name;
    int positionals;  ///< -2: two or more
    const char* options;
};
const Command kCommands[] = {
    {"info", 1, ""},
    {"validate", 1, ""},
    {"repair", 1, "-o:m --output:m --weld-distance:z --t-junctions:z --remove-interior:n --remove-hidden:n"},
    {"simplify", 1, "-o:m --output:m --ratio:r --triangles:n --max-deviation:f --on-screen-size:n --quadric-dev:- "
                    "--original-verts:- --symmetry:- --no-boundary:- --no-cards:-"},
    {"remesh", 1, "-o:m --output:m --on-screen-size:n --voxel-size:z --hole-filling:h --max-triangles:N"},
    {"atlas", 1, "-o:m --output:m --size:n --gutter:N --preserve:-"},
    {"bake", 2, "-o:m --output:m --size:n --normal:i --flip-green:- --displacement:g --displacement-scale:f --opacity:i --projection:p --ao:i --ao-rays:n --color-in:s --color-out:i"},
    {"lod", 1, "--ratios:R --prefix:s --ext:m"},
    {"merge", -2, "-o:m --output:m"},
    {"occluder", 1, "-o:m --output:m --triangles:n --resolution:n"},
    {"billboard", 1, "-o:m --output:m --planes:n --no-top:- --size:n --cloud:n --tolerance:f"},
    {"impostor", 1, "-o:m --output:m --frames:n --frame-size:n --sphere:-"},
    {"pipeline", 1, ""},
};

/// Parses all of `text` as a finite number.
bool parseNumber(const std::string& text, double& value) {
    char* end = nullptr;
    value = std::strtod(text.c_str(), &end);
    return !text.empty() && end == text.c_str() + text.size() && std::isfinite(value);
}

/// Empty when `value` fits `kind`, otherwise what was expected.
std::string expectation(char kind, const std::string& value) {
    double v = 0;
    const bool number = parseNumber(value, v);
    const bool integer = number && v == std::floor(v) && v <= 2147483647.0 &&
                         value.find_first_not_of("0123456789") == std::string::npos;
    switch (kind) {
        case 'f': return number && v > 0 ? "" : "a positive number";
        case 'z': return number && v >= 0 ? "" : "a number >= 0";
        case 'r': return number && v > 0 && v <= 1 ? "" : "a ratio in (0, 1]";
        case 'n': return integer && v > 0 ? "" : "a positive integer";
        case 'N': return integer ? "" : "an integer >= 0";
        case 'h':
            return value == "none" || value == "low" || value == "medium" || value == "high"
                       ? "" : "none, low, medium or high";
        case 'm':
            if (optima::meshFormatFromPath(value) == optima::MeshFormat::Fbx && !optima::hasFbx()) return "another format: this build has no FBX (see OPTIMA_FBX_SDK)";
            return optima::meshFormatFromPath(value) != optima::MeshFormat::Unknown
                       ? "" : "a .obj, .ply, .stl, .glb, .gltf or .fbx file";
        case 'p': return value == "closest" || value == "raycast" ? "" : "closest or raycast";
        case 'g':  // 16 bits or more
            return extensionOf(value) == ".png" || extensionOf(value) == ".exr" ? "" : "a .png or .exr file";
        case 'i': {
            const std::string ext = extensionOf(value);
            return ext == ".png" || ext == ".tga" || ext == ".bmp" || ext == ".exr" ? "" : "a .png, .tga, .bmp or .exr file";
        }
        case 'R': {
            size_t pos = 0;
            for (;;) {
                const size_t comma = value.find(',', pos);
                if (!expectation('r', value.substr(pos, comma - pos)).empty()) return "ratios in (0, 1] such as 0.5,0.25";
                if (comma == std::string::npos) return "";
                pos = comma + 1;
            }
        }
        default: return value.empty() ? "a value" : "";
    }
}

/// Rejects unknown commands and options, missing or malformed values and stray arguments, so that
/// a typing mistake can never produce a plausible but wrong file.
bool checkArguments(int argc, char** argv) {
    const Command* cmd = nullptr;
    for (const Command& c : kCommands) {
        if (std::strcmp(argv[1], c.name) == 0) cmd = &c;
    }
    if (!cmd) {
        std::cerr << "unknown command: " << argv[1] << " (see optima --help)\n";
        return false;
    }
    int positionals = cmd->positionals;
    if (positionals < 0) {
        positionals = 0;
        while (2 + positionals < argc && argv[2 + positionals][0] != '-') ++positionals;
        if (positionals < -cmd->positionals) {
            std::cerr << cmd->name << ": needs " << -cmd->positionals << " or more input paths\n";
            return false;
        }
        for (int i = 2; i < 2 + positionals; ++i) {
            if (!expectation('m', argv[i]).empty()) {
                std::cerr << cmd->name << ": " << argv[i] << " is not " << expectation('m', argv[i]) << "\n";
                return false;
            }
        }
    }
    if (argc < 2 + positionals) {
        std::cerr << cmd->name << ": missing input path\n";
        return false;
    }
    const std::string options = " --queue:s " + std::string(cmd->options) + " ";
    for (int i = 2 + positionals; i < argc; ++i) {
        const std::string name = argv[i];
        const size_t at = name.find_first_of(" :") == std::string::npos ? options.find(" " + name + ":") : std::string::npos;
        if (name.empty() || name[0] != '-' || at == std::string::npos) {
            std::cerr << cmd->name << ": unknown option or argument '" << name << "' (see optima --help)\n";
            return false;
        }
        const char kind = options[at + name.size() + 2];
        if (kind == '-') continue;
        const std::string value = i + 1 < argc ? argv[++i] : "";
        const std::string expected = expectation(kind, value);
        if (!expected.empty()) {
            std::cerr << cmd->name << ": " << name << " needs " << expected << ", got '" << value << "'\n";
            return false;
        }
    }
    return true;
}

void noteCards(const optima::SimplifyResult& r) {
    if (r.cardsAfter == r.cardsBefore) return;
    std::cerr << "note: " << r.cardsAfter << " of " << r.cardsBefore << " small open parts (leaves?) are left, enlarged to the area of all\n";
}

/// Writes a mesh with the materials of the file it was made from. Says what went wrong or got lost.
bool saveResult(const std::string& path, const optima::Mesh& mesh, const optima::MeshLoadInfo& from) {
    std::vector<std::string> lost;
    std::string error;
    optima::MeshSaveOptions options;
    options.materials = from.materials;
    options.appearance = from.appearance;
    options.warnings = &lost;
    if (!saveMeshFile(path, mesh, options, error)) {
        std::cerr << error << "\n";
        return false;
    }
    for (const std::string& note : lost) std::cerr << "note: " << note << "\n";
    return true;
}

/// A mesh whose remaining collapses would all fold or pinch it cannot be reduced further.
void noteMissedTarget(const optima::SimplifyResult& r, uint32_t target) {
    if (target > 0 && !r.deviationStopped && r.trianglesAfter > target + target / 50 + 2) {
        std::cerr << "note: stopped at " << r.trianglesAfter << " triangles, above the target of " << target
                  << ": every remaining collapse would fold or pinch the surface\n";
    }
}

void noteWarnings(const optima::MeshLoadInfo& info) {
    for (const std::string& w : info.warnings) std::cerr << "note: " << w << "\n";
}

/// New texture coordinates, or none: the images made for the old ones cannot come along.
void noteLostTextures(optima::MeshLoadInfo& info) {
    if (info.appearance && info.appearance->removeTextures()) {
        std::cerr << "note: the textures do not fit the new surface and are left out; put them back with: bake <original> <this result> -o <out>\n";
    }
}

int run(int argc, char** argv) {
    using namespace optima;
    if (argc < 2) {
        printHelp();
        return 1;
    }

    std::string cmd = argv[1];
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "-h") == 0 || std::strcmp(argv[i], "--help") == 0) {
            printHelp();
            return 0;
        }
    }

    // Global option (accepted after the command): --queue default|native selects the heap used by
    // simplification. "default" is the Lean 4 machine-checked heap in builds that have it.
    for (int i = 2; i < argc; ++i) {
        if (std::strcmp(argv[i], "--queue") == 0 && i + 1 < argc) {
            std::string q = argv[++i];
            if (q == "native") setDefaultPriorityQueueBackend(PriorityQueueBackend::Native);
            else if (q == "default") setDefaultPriorityQueueBackend(PriorityQueueBackend::Default);
            else { std::cerr << "unknown queue backend '" << q << "' (use default or native)\n"; return 1; }
        }
    }

    if (cmd == "--version") {
        std::cout << "optima " << versionString() << " (" << optima_pq_implementation() << ")" << (hasFbx() ? ", with Autodesk FBX" : "") << "\n";
        return 0;
    }
    if (cmd == "platform") {
        std::cout << platformJson() << "\n";
        return 0;
    }
    if (!checkArguments(argc, argv)) return 1;
    if (cmd == "pipeline") {
        auto r = runPipelineFile(argv[2]);
        if (!r.ok) {
            std::cerr << "pipeline error: " << r.error << "\n";
            return 1;
        }
        std::cout << r.reportJson << "\n";
        return 0;
    }

    std::string inPath = argv[2];
    std::string outPath;
    auto getArg = [&](int& i) -> std::string {
        return (i + 1 < argc) ? std::string(argv[++i]) : std::string();
    };

    if (cmd == "info" || cmd == "validate") {
        Mesh m;
        MeshLoadInfo info;
        std::string err;
        if (!loadMeshFile(inPath, {}, m, info, err)) {
            std::cerr << "load failed: " << err << "\n";
            return 1;
        }
        if (cmd == "info") {
            std::cout << statsJson(m, inPath.c_str()) << "\n";
            return 0;
        }
        uint32_t mask = validate(m);
        if (mask == 0) {
            std::cout << "OK (" << m.vertexCount() << " vertices, " << m.triangleCount() << " triangles)\n";
            return 0;
        }
        std::cout << "ISSUES (0x" << std::hex << mask << std::dec << "):";
        const ValidationIssue all[] = {
            ValidationIssue::IndexOutOfRange,     ValidationIssue::DegenerateIndex,
            ValidationIssue::ZeroAreaTriangle,    ValidationIssue::AttributeSizeMismatch,
            ValidationIssue::MaterialSizeMismatch, ValidationIssue::NonFinitePosition,
        };
        for (auto iss : all) {
            if (mask & uint32_t(iss)) std::cout << " " << validationIssueName(iss);
        }
        std::cout << "\n";
        return 2;
    }

    if (cmd == "billboard") {
        BillboardSettings bs;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-o" || a == "--output") outPath = getArg(i);
            else if (a == "--planes") bs.planes = uint32_t(std::atoi(getArg(i).c_str()));
            else if (a == "--no-top") bs.top = false;
            else if (a == "--cloud") bs.cloud = uint32_t(std::atoi(getArg(i).c_str()));
            else if (a == "--tolerance") bs.tolerance = Real(std::atof(getArg(i).c_str()));
            else if (a == "--size") bs.size = uint32_t(std::atoi(getArg(i).c_str()));
        }
        if (outPath.empty()) { std::cerr << "missing -o <out>\n"; return 1; }
        for (int i = 3; i < argc; ++i) {
            const std::string a = argv[i];
            if (bs.cloud == 0 && a == "--tolerance") { std::cerr << "billboard: --tolerance is for --cloud\n"; return 1; }
            if (bs.cloud > 0 && (a == "--planes" || a == "--no-top")) { std::cerr << "billboard: " << a << " is not for --cloud\n"; return 1; }
        }
        const MeshFormat format = meshFormatFromPath(outPath);
        if (format != MeshFormat::Glb && format != MeshFormat::Gltf && format != MeshFormat::Fbx) {
            std::cerr << "billboard: -o needs a .glb, .gltf or .fbx file; the others have no place for textures\n";
            return 1;
        }
        Mesh m; MeshLoadInfo info; std::string err;
        if (!loadMeshFile(inPath, {}, m, info, err)) { std::cerr << err << "\n"; return 1; }
        noteWarnings(info);
        Mesh board;
        MeshLoadInfo made;
        if (!bakeBillboards(m, info.appearance ? *info.appearance : GltfAppearance{}, bs, board, made, err)) { std::cerr << "billboard: " << err << "\n"; return 1; }
        noteWarnings(made);
        if (!saveResult(outPath, board, made)) return 1;
        std::cout << "billboard: quads=" << board.triangleCount() / 2 << " size=" << bs.size << "\n";  // a side each
        return 0;
    }

    if (cmd == "impostor") {
        ImpostorSettings is;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-o" || a == "--output") outPath = getArg(i);
            else if (a == "--frames") is.frames = uint32_t(std::atoi(getArg(i).c_str()));
            else if (a == "--frame-size") is.frameSize = uint32_t(std::atoi(getArg(i).c_str()));
            else if (a == "--sphere") is.hemisphere = false;
        }
        if (outPath.empty()) { std::cerr << "missing -o <out>\n"; return 1; }
        const MeshFormat format = meshFormatFromPath(outPath);
        if (format != MeshFormat::Glb && format != MeshFormat::Gltf) {
            std::cerr << "impostor: -o needs a .glb or .gltf file\n";
            return 1;
        }
        Mesh m; MeshLoadInfo info; std::string err;
        if (!loadMeshFile(inPath, {}, m, info, err)) { std::cerr << err << "\n"; return 1; }
        noteWarnings(info);
        Mesh quad;
        MeshLoadInfo made;
        Image normals, depth;
        Json layout;
        if (!bakeImpostor(m, info.appearance ? *info.appearance : GltfAppearance{}, is, quad, made, normals, depth, layout, err)) { std::cerr << "impostor: " << err << "\n"; return 1; }
        noteWarnings(made);
        const std::string stem = outPath.substr(0, outPath.size() - extensionOf(outPath).size());
        ImageSaveOptions rgb, grey;
        rgb.forceChannels = 3;
        grey.forceChannels = 1;
        if (!saveImageFile(stem + "_normal.png", normals, rgb, &err) || !saveImageFile(stem + "_depth.png", depth, grey, &err)) {
            std::cerr << "impostor: " << err << "\n";
            return 1;
        }
        std::ofstream description(stem + ".json", std::ios::binary);
        description << layout.dump(2) << "\n";
        description.close();
        if (!description) { std::cerr << "impostor: cannot write " << stem << ".json\n"; return 1; }
        if (!saveResult(outPath, quad, made)) return 1;
        std::cout << "impostor: frames=" << is.frames << "x" << is.frames << " size=" << depth.width << "\n";
        return 0;
    }

    if (cmd == "occluder") {
        OccluderSettings os;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-o" || a == "--output") outPath = getArg(i);
            else if (a == "--triangles") os.triangles = uint32_t(std::atoi(getArg(i).c_str()));
            else if (a == "--resolution") os.resolution = uint32_t(std::atoi(getArg(i).c_str()));
        }
        if (outPath.empty()) { std::cerr << "missing -o <out>\n"; return 1; }
        Mesh m; MeshLoadInfo info; std::string err;
        if (!loadMeshFile(inPath, {}, m, info, err)) { std::cerr << err << "\n"; return 1; }
        noteWarnings(info);
        weldVertices(m);
        Mesh occluder;
        const OccluderResult r = makeOccluder(m, occluder, os);
        if (occluder.empty()) {
            std::cerr << "occluder: the model encloses no volume thick enough: it has holes, or its parts are thinner than a few voxels (try a larger --resolution)\n";
            return 1;
        }
        computeNormals(occluder);
        if (!saveResult(outPath, occluder, {})) return 1;
        std::cout << "occluder: tris=" << occluder.triangleCount() << " volume=" << std::fixed << std::setprecision(2) << r.volumeShare << "\n";
        return 0;
    }

    if (cmd == "repair") {
        Real weldDist = Real(0), tDist = Real(-1);
        uint32_t interior = 0;
        uint32_t rays = 0;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-o" || a == "--output") outPath = getArg(i);
            else if (a == "--weld-distance") weldDist = Real(std::atof(getArg(i).c_str()));
            else if (a == "--t-junctions") tDist = Real(std::atof(getArg(i).c_str()));
            else if (a == "--remove-interior") interior = uint32_t(std::atoi(getArg(i).c_str()));
            else if (a == "--remove-hidden") rays = uint32_t(std::atoi(getArg(i).c_str()));
        }
        if (outPath.empty()) { std::cerr << "missing -o <out>\n"; return 1; }
        Mesh m; MeshLoadInfo info; std::string err;
        if (!loadMeshFile(inPath, {}, m, info, err)) { std::cerr << err << "\n"; return 1; }
        noteWarnings(info);
        WeldSettings ws; ws.distance = weldDist;
        Index welded = weldVertices(m, ws);
        TJunctionReport tj;
        if (tDist >= Real(0)) tj = removeTJunctions(m, tDist);
        const Index hidden = interior > 0 ? removeInteriorTriangles(m, interior) : 0;
        auto orep = fixOrientation(m);
        VisibilitySettings vs = info.appearance ? visibilityOf(*info.appearance) : VisibilitySettings{};
        vs.rays = rays;
        const Index unseen = rays > 0 ? removeHiddenTriangles(m, vs) : 0;
        computeNormals(m);
        if (!saveResult(outPath, m, info)) return 1;
        std::cout << "repaired: welded=" << welded << " flipped=" << orep.flippedTriangles
                  << " tris=" << m.triangleCount();
        if (tDist >= Real(0)) std::cout << " splitEdges=" << tj.splitEdges << " skippedEdges=" << tj.skippedEdges;
        if (interior > 0) std::cout << " interior=" << hidden;
        if (rays > 0) std::cout << " hidden=" << unseen;
        std::cout << "\n";
        return 0;
    }

    auto autoLoadOpts = [&](const std::string& p) {
        MeshLoadOptions lo;
        MeshFormat fmt = meshFormatFromPath(p);
        // glTF/GLB, STL and some FBX split shared positions across hard normals/UV seams; welding identical
        // positions restores manifold topology while preserving all per-corner attributes.
        lo.weldPositions = (fmt == MeshFormat::Glb || fmt == MeshFormat::Gltf || fmt == MeshFormat::Stl || fmt == MeshFormat::Fbx);
        return lo;
    };

    if (cmd == "merge") {
        std::vector<std::string> inputs;
        int i = 2;
        for (; i < argc && argv[i][0] != '-'; ++i) inputs.push_back(argv[i]);
        for (; i < argc; ++i) {
            if (std::strcmp(argv[i], "-o") == 0 || std::strcmp(argv[i], "--output") == 0) outPath = getArg(i);
        }
        if (outPath.empty()) { std::cerr << "missing -o <out>\n"; return 1; }
        Mesh all;
        MeshLoadInfo allInfo;
        for (const std::string& path : inputs) {
            Mesh m;
            MeshLoadInfo info;
            std::string err;
            if (!loadMeshFile(path, autoLoadOpts(path), m, info, err)) { std::cerr << path << ": " << err << "\n"; return 1; }
            noteWarnings(info);
            if (!appendModel(all, allInfo, m, info)) { std::cerr << "merge: " << path << " has an attribute of another size\n"; return 1; }
        }
        if (!saveResult(outPath, all, allInfo)) return 1;
        std::cout << "merged: files=" << inputs.size() << " tris=" << all.triangleCount() << " materials=" << allInfo.materials.size() << "\n";
        return 0;
    }

    if (cmd == "simplify") {
        SimplifySettings ss;
        bool explicitTarget = false;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-o" || a == "--output") outPath = getArg(i);
            else if (a == "--ratio") { ss.useTriangleRatio = true; ss.triangleRatio = Real(std::atof(getArg(i).c_str())); explicitTarget = true; }
            else if (a == "--triangles") { ss.useTriangleCount = true; ss.triangleCount = uint32_t(std::atoi(getArg(i).c_str())); explicitTarget = true; }
            else if (a == "--max-deviation") { ss.useMaxDeviation = true; ss.maxDeviation = Real(std::atof(getArg(i).c_str())); explicitTarget = true; }
            else if (a == "--on-screen-size") { ss.useOnScreenSize = true; ss.onScreenSize = uint32_t(std::atoi(getArg(i).c_str())); explicitTarget = true; }
            else if (a == "--quadric-dev") ss.deviationMode = DeviationMode::QuadricEstimate;
            else if (a == "--original-verts") ss.placement = Placement::OriginalVertices;
            else if (a == "--symmetry") ss.symmetry.keep = true;
            else if (a == "--no-boundary") ss.preserveBoundary = false;
            else if (a == "--no-cards") ss.keepCardArea = false;
        }
        if (explicitTarget && (ss.useTriangleCount || ss.useMaxDeviation || ss.useOnScreenSize)) {
            bool hadRatio = false;
            for (int i = 3; i < argc; ++i) if (std::strcmp(argv[i], "--ratio") == 0) hadRatio = true;
            if (!hadRatio) ss.useTriangleRatio = false;
        }
        if (outPath.empty()) { std::cerr << "missing -o <out>\n"; return 1; }
        Mesh m, out; MeshLoadInfo info; std::string err;
        if (!loadMeshFile(inPath, autoLoadOpts(inPath), m, info, err)) { std::cerr << err << "\n"; return 1; }
        noteWarnings(info);
        auto r = simplify(m, out, ss);
        if (!saveResult(outPath, out, info)) return 1;
        noteMissedTarget(r, ss.triangleTarget(m));
        noteCards(r);
        if (ss.symmetry.keep && !r.symmetryKept) {
            std::cerr << "note: the result is not symmetric: the model is not, or only with more triangles\n";
        }
        std::cout << "simplified: " << r.trianglesBefore << " -> " << r.trianglesAfter
                  << " tris (collapses=" << r.collapses << ", " << r.seconds << " s, queue=" << r.queueImplementation << ")\n";
        std::cout << "changed: " << describe(measureChange(m, out)) << "\n";
        return 0;
    }

    if (cmd == "remesh") {
        RemeshSettings rs;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-o" || a == "--output") outPath = getArg(i);
            else if (a == "--on-screen-size") rs.onScreenSize = uint32_t(std::atoi(getArg(i).c_str()));
            else if (a == "--voxel-size") rs.voxelSize = Real(std::atof(getArg(i).c_str()));
            else if (a == "--max-triangles") rs.maxTriangleCount = uint32_t(std::atoi(getArg(i).c_str()));
            else if (a == "--hole-filling") {
                std::string hf = getArg(i);
                if (hf == "none") rs.holeFilling = HoleFilling::None;
                else if (hf == "low") rs.holeFilling = HoleFilling::Low;
                else if (hf == "high") rs.holeFilling = HoleFilling::High;
                else rs.holeFilling = HoleFilling::Medium;
            }
        }
        if (outPath.empty()) { std::cerr << "missing -o <out>\n"; return 1; }
        Mesh m, out; MeshLoadInfo info; std::string err;
        if (!loadMeshFile(inPath, {}, m, info, err)) { std::cerr << err << "\n"; return 1; }
        noteWarnings(info);
        rs.preserveMaterials = info.materials.size() > 1;
        auto r = remesh(m, out, rs);
        noteLostTextures(info);
        if (!saveResult(outPath, out, info)) return 1;
        if (rs.maxTriangleCount > 0 && r.trianglesAfterReduction > rs.maxTriangleCount) {
            std::cerr << "note: stopped at " << r.trianglesAfterReduction << " triangles, above the target of "
                      << rs.maxTriangleCount << ", to keep the accuracy; use a smaller --on-screen-size\n";
        }
        std::cout << "remeshed: grid=" << r.gridSize[0] << "x" << r.gridSize[1] << "x" << r.gridSize[2]
                  << " extracted=" << r.trianglesExtracted << " final=" << r.trianglesAfterReduction
                  << " (" << r.seconds << " s)\n";
        return 0;
    }

    if (cmd == "atlas") {
        AtlasSettings as;
        as.mode = ChartMode::Regenerate;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-o" || a == "--output") outPath = getArg(i);
            else if (a == "--size") { uint32_t s = uint32_t(std::atoi(getArg(i).c_str())); as.width = as.height = s; }
            else if (a == "--gutter") as.gutter = uint32_t(std::atoi(getArg(i).c_str()));
            else if (a == "--preserve") as.mode = ChartMode::PreserveIslands;
        }
        if (outPath.empty()) { std::cerr << "missing -o <out>\n"; return 1; }
        Mesh m; MeshLoadInfo info; std::string err;
        if (!loadMeshFile(inPath, autoLoadOpts(inPath), m, info, err)) { std::cerr << err << "\n"; return 1; }
        noteWarnings(info);
        auto r = generateAtlas(m, as);
        noteLostTextures(info);
        if (!r.fits) {
            std::cerr << "atlas: " << r.charts << " charts do not fit a " << as.width << " x " << as.height
                      << " atlas; use a larger --size, a smaller --gutter, or repair the mesh first\n";
            return 1;
        }
        if (!saveResult(outPath, m, info)) return 1;
        std::cout << "atlas: charts=" << r.charts << " fill=" << r.fillRatio
                  << " maxStretch=" << r.maxStretch << " mapped=" << r.mappedTriangles << "/" << m.triangleCount()
                  << " (" << r.seconds << " s)\n";
        return 0;
    }

    if (cmd == "bake") {
        std::string lowPath = argv[3];
        uint32_t size = 512, aoRays = 32;
        std::string normalOut, aoOut, colorIn, colorOut, displacementOut, opacityOut;
        Real displacementScale = Real(0);
        MappingSettings ms;
        BakeSettings bs;
        for (int i = 4; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-o" || a == "--output") outPath = getArg(i);
            else if (a == "--size") size = uint32_t(std::atoi(getArg(i).c_str()));
            else if (a == "--normal") normalOut = getArg(i);
            else if (a == "--flip-green") bs.flipGreen = true;
            else if (a == "--displacement") displacementOut = getArg(i);
            else if (a == "--displacement-scale") displacementScale = Real(std::atof(getArg(i).c_str()));
            else if (a == "--opacity") opacityOut = getArg(i);
            else if (a == "--projection") ms.projection = getArg(i) == "raycast" ? ProjectionMode::Raycast : ProjectionMode::ClosestPoint;
            else if (a == "--ao") aoOut = getArg(i);
            else if (a == "--ao-rays") aoRays = uint32_t(std::atoi(getArg(i).c_str()));
            else if (a == "--color-in") colorIn = getArg(i);
            else if (a == "--color-out") colorOut = getArg(i);
        }
        Mesh high, low; MeshLoadInfo hi, li; std::string err;
        if (!loadMeshFile(inPath, {}, high, hi, err)) { std::cerr << err << "\n"; return 1; }
        if (!loadMeshFile(lowPath, {}, low, li, err)) { std::cerr << err << "\n"; return 1; }
        if (low.findAttribute(attr::kUv) < 0) {
            std::cerr << "bake: " << lowPath << " has no UVs; run 'optima atlas' on it first\n";
            return 1;
        }
        MeshQuery q; q.build(high);
        MappingImage map(size, size);
        buildMappingImage(low, high, q, ms, map);
        ImageSaveOptions grey;  // one value per texel: a quarter of the memory in every tool that loads it
        grey.forceChannels = 1;
        if (!normalOut.empty()) {
            Image img;
            if (!bakeNormals(high, low, map, bs, img) || !saveImageFile(normalOut, img, {}, &err)) {
                std::cerr << "normal bake failed: " << err << "\n"; return 1;
            }
        }
        if (!aoOut.empty()) {
            Image img;
            if (!bakeAmbientOcclusion(high, q, map, aoRays, Real(0), bs, img) || !saveImageFile(aoOut, img, grey, &err)) {
                std::cerr << "ao bake failed: " << err << "\n"; return 1;
            }
        }
        if (!displacementOut.empty()) {
            Image img;
            BakeSettings distances = bs;
            ImageSaveOptions exact = grey;
            const bool exr = extensionOf(displacementOut) == ".exr";
            distances.distances = exr;  // the distances themselves
            exact.halfFloats = false;
            if (!bakeDisplacement(high, low, map, distances, displacementScale, img) || !saveImageFile(displacementOut, img, exact, &err)) {
                std::cerr << "displacement bake failed: " << err << "\n"; return 1;
            }
            if (exr) std::cout << "displacement: distances in the units of the model\n";
            else std::cout << "displacement: scale=" << displacementScale << " (black " << -displacementScale << ", white "
                           << displacementScale << ")\n";
        }
        if (!opacityOut.empty()) {
            Image img, mask;  // as stored: a grey image is the opacity itself
            ImageLoadOptions asStored;
            asStored.forceChannels = 0;
            if (!colorIn.empty() && !loadImageFile(colorIn, mask, asStored, &err)) { std::cerr << err << "\n"; return 1; }
            if (!bakeOpacity(high, colorIn.empty() ? nullptr : &mask, q, low, size, size, Real(0), bs, img) ||
                !saveImageFile(opacityOut, img, grey, &err)) {
                std::cerr << "opacity bake failed: " << err << "\n"; return 1;
            }
        }
        if (!colorIn.empty() && !colorOut.empty()) {
            Image srcTex, dstTex;
            if (!loadImageFile(colorIn, srcTex, {}, &err) || !bakeColor(high, srcTex, map, bs, dstTex) ||
                !saveImageFile(colorOut, dstTex, {}, &err)) {
                std::cerr << "color bake failed: " << err << "\n"; return 1;
            }
        }
        if (!outPath.empty()) {
            if (!hi.appearance) { std::cerr << "bake: " << inPath << " has no materials to combine\n"; return 1; }
            const MeshFormat format = meshFormatFromPath(outPath);
            if (format != MeshFormat::Glb && format != MeshFormat::Gltf && format != MeshFormat::Fbx) {
                std::cerr << "bake: -o needs a .glb, .gltf or .fbx file; the others have no place for textures\n";
                return 1;
            }
            MeshLoadInfo combined;
            if (!bakeMaterials(high, *hi.appearance, q, map, bs, low, combined, err)) { std::cerr << "bake: " << err << "\n"; return 1; }
            noteWarnings(combined);
            if (!saveResult(outPath, low, combined)) return 1;
        }
        std::cout << "baked: mappedTexels=" << map.mappedCount() << "/" << (size_t(size) * size) << "\n";
        return 0;
    }

    if (cmd == "lod") {
        std::string ratiosStr = "0.5,0.25,0.1", prefix = "lod", ext = ".glb";
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--ratios") ratiosStr = getArg(i);
            else if (a == "--prefix") prefix = getArg(i);
            else if (a == "--ext") ext = getArg(i);
        }
        std::vector<LodLevel> levels;
        size_t pos = 0;
        while (pos < ratiosStr.size()) {
            auto comma = ratiosStr.find(',', pos);
            std::string tok = ratiosStr.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
            LodLevel lv;
            lv.triangleRatio = Real(std::atof(tok.c_str()));
            levels.push_back(lv);
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
        Mesh m; MeshLoadInfo info; std::string err;
        if (!loadMeshFile(inPath, autoLoadOpts(inPath), m, info, err)) { std::cerr << err << "\n"; return 1; }
        noteWarnings(info);
        auto outs = buildLodChain(m, {}, levels);
        for (size_t i = 0; i < outs.size(); ++i) {
            std::string p = prefix + "_lod" + std::to_string(i) + ext;
            if (!saveResult(p, outs[i].mesh, info)) return 1;
            noteMissedTarget(outs[i].info, uint32_t(double(levels[i].triangleRatio) * m.triangleCount()));
            noteCards(outs[i].info);
            std::cout << p << ": " << outs[i].info.trianglesAfter << " tris (" << outs[i].info.seconds << " s)\n"
                      << "  changed: " << describe(measureChange(m, outs[i].mesh)) << "\n";
        }
        return 0;
    }

    return 1;  // unreachable: checkArguments rejected every other command
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {  // out of memory, mostly
        std::cerr << "optima: " << e.what() << "\n";
        return 1;
    }
}
