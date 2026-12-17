// optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
//
// Hostile and damaged files: a decoder must either fail with a message or return a mesh or image
// the engine can work on. Run under ASan + UBSan (scripts/verify.sh) these also catch silent
// out-of-bounds reads.
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "optima/optima.h"
#include "test_util.h"

using namespace optima;
using namespace optima::test;

namespace {

bool loadText(const std::string& text, const char* hint, Mesh& out, std::string& err) {
    MeshLoadOptions lo;
    lo.pathHint = hint;
    MeshLoadInfo info;
    err.clear();
    return loadMesh(reinterpret_cast<const uint8_t*>(text.data()), text.size(), lo, out, info, err);
}

void expectRejected(const std::string& text, const char* hint, const char* what) {
    Mesh m;
    std::string err;
    CHECK_MSG(!loadText(text, hint, m, err), what);
    CHECK_MSG(!err.empty(), std::string("no error message: ") + what);
}

std::string ply(const std::string& vertexCount, const std::string& v0, const std::string& face) {
    return "ply\nformat ascii 1.0\nelement vertex " + vertexCount +
           "\nproperty float x\nproperty float y\nproperty float z\nelement face 1\n"
           "property list int int vertex_indices\nend_header\n" + v0 + "\n1 0 0\n0 1 0\n" + face + "\n";
}

/// A one-triangle glTF with the given accessor fields and node list.
std::string gltf(const std::string& accessor, const std::string& nodes) {
    std::vector<uint8_t> buf(36, 0);
    const float v[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    std::memcpy(buf.data(), v, sizeof v);
    return R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,)" +
           base64Encode(buf.data(), buf.size()) +
           R"("}],"bufferViews":[{"buffer":0}],"accessors":[{"bufferView":0,"componentType":5126,"type":"VEC3",)" +
           accessor + R"(}],"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],"nodes":[)" + nodes + "]}";
}

Mesh texturedQuad() {
    Mesh m;
    m.positions = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}};
    m.addTriangle(0, 1, 2);
    m.addTriangle(0, 2, 3);
    computeNormals(m);
    const int ui = m.requireAttribute(attr::kUv, 2);
    for (Index c = 0; c < 6; ++c) {
        const Vec3 p = m.positions[m.indices[c]];
        Real* uv = m.corner[size_t(ui)].at(c / 3, c % 3);
        uv[0] = p.x;
        uv[1] = p.y;
    }
    return m;
}

}  // namespace

OPTIMA_TEST(robust, ply_counts_indices_and_positions_are_checked) {
    Mesh m;
    std::string err;
    CHECK_MSG(loadText(ply("3", "0 0 0", "3 0 1 2"), "a.ply", m, err), err);
    CHECK_EQ(m.triangleCount(), 1u);
    expectRejected(ply("3", "0 0 0", "3 0 1 77"), "a.ply", "index past the last vertex");
    expectRejected(ply("3", "0 0 0", "3 0 1 -5"), "a.ply", "negative index");
    expectRejected(ply("3", "0 0 0", "-3 0 1 2"), "a.ply", "negative list count");
    expectRejected(ply("3", "0 0 0", "2000000000 0 1 2"), "a.ply", "list longer than the file");
    expectRejected(ply("900000000000", "0 0 0", "3 0 1 2"), "a.ply", "more vertices than bytes");
}

OPTIMA_TEST(robust, non_finite_positions_are_rejected_and_attributes_zeroed) {
    expectRejected("v nan 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n", "a.obj", "NaN position");
    expectRejected("v inf 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n", "a.obj", "infinite position");
    Mesh m;
    std::string err;
    CHECK(loadText("v 0 0 0\nv 1 0 0\nv 0 1 0\nvn nan 0 1\nf 1//1 2//1 3//1\n", "a.obj", m, err));
    for (const auto& a : m.corner) {
        for (Real x : a.data) CHECK(std::isfinite(x));
    }
}

OPTIMA_TEST(robust, gltf_accessors_and_node_trees_are_checked) {
    Mesh m;
    std::string err;
    CHECK_MSG(loadText(gltf(R"("count":3)", R"({"mesh":0})"), "a.gltf", m, err), err);
    CHECK_EQ(m.triangleCount(), 1u);
    expectRejected(gltf(R"("count":4)", R"({"mesh":0})"), "a.gltf", "count past the buffer");
    // 12 * 2^62 is 0 modulo 2^64: the byte range must not be computed with wrapping arithmetic.
    expectRejected(gltf(R"("count":4611686018427387904)", R"({"mesh":0})"), "a.gltf", "count overflow");
    expectRejected(gltf(R"("count":3,"byteOffset":-12)", R"({"mesh":0})"), "a.gltf", "negative offset");
    expectRejected(gltf(R"("count":3)", R"({"children":[1]},{"children":[2]},{"children":[1]})"), "a.gltf", "node cycle");
    std::string chain;
    for (int i = 1; i < 20000; ++i) chain += "{\"children\":[" + std::to_string(i) + "]},";
    expectRejected(gltf(R"("count":3)", chain + R"({"mesh":0})"), "a.gltf", "node chain too deep");
}

OPTIMA_TEST(robust, gltf_material_index_is_checked) {
    std::string text = gltf(R"("count":3)", R"({"mesh":0})");
    text.replace(text.find(R"("attributes")"), 0, R"("material":2000000000,)");
    text.insert(1, R"("materials":[{"name":"only"}],)");
    Mesh m;
    std::string err;
    CHECK_MSG(loadText(text, "a.gltf", m, err), err);
    CHECK_EQ(m.materials.at(0), 1u);  // the plain one after them, or a writer would list two billion materials
}

OPTIMA_TEST(robust, image_headers_are_checked_before_allocating) {
    std::vector<uint8_t> png;
    std::string err;
    Image out;
    CHECK(saveImage(Image(8, 8, 4), ImageFormat::PNG, {}, png, &err));
    if (png.size() < 33) return;  // signature and header; says so to GCC 16 as well
    auto rejects = [&](std::vector<uint8_t> bytes) {
        err.clear();
        return !loadImage(bytes.data(), bytes.size(), out, {}, &err) && !err.empty();
    };
    auto huge = png;
    for (size_t i : {16u, 20u}) huge[i] = 0x7F;  // 2^31 x 2^31 pixels from a few hundred bytes
    CHECK(rejects(huge));
    auto palette16 = png;
    palette16[24] = 16;  // bit depth 16 ...
    palette16[25] = 3;   // ... does not exist for palette images
    CHECK(rejects(palette16));

    std::vector<uint8_t> packed, bomb;
    zlibDeflate(std::vector<uint8_t>(1 << 20).data(), 1 << 20, packed);
    CHECK(zlibInflate(packed.data(), packed.size(), bomb, 1 << 20));
    bomb.clear();
    CHECK(!zlibInflate(packed.data(), packed.size(), bomb, 1000));
    CHECK(bomb.size() < 2000);  // stops early instead of checking afterwards

    std::vector<uint8_t> tga(18 + 4, 0);
    tga[2] = 10;  // run-length encoded, 65535 x 65535 x 32 bit, one packet
    tga[12] = tga[13] = tga[14] = tga[15] = 0xFF;
    tga[16] = 32;
    CHECK(rejects(tga));
}

// Deterministic mutation fuzzing: 300 damaged variants of one valid file per format.
OPTIMA_TEST(robust, damaged_files_never_yield_an_unusable_mesh) {
    const Mesh quad = texturedQuad();
    Random rng(2026);
    size_t accepted = 0;
    for (MeshFormat fmt : {MeshFormat::Obj, MeshFormat::Ply, MeshFormat::Stl, MeshFormat::Glb, MeshFormat::Gltf}) {
        MeshSaveOptions so;
        so.format = fmt;
        std::vector<uint8_t> seed;
        std::string err;
        CHECK(saveMesh(quad, so, seed, err));
        MeshLoadOptions lo;
        lo.pathHint = std::string("a.") + (fmt == MeshFormat::Gltf ? "gltf" : fmt == MeshFormat::Obj ? "obj" : "bin");
        for (int i = 0; i < 300; ++i) {
            auto bytes = seed;
            for (uint32_t k = 1 + rng.below(4); k > 0; --k) {
                const size_t at = rng.below(uint32_t(bytes.size()));
                if (rng.below(4) == 0) bytes.resize(at + 1);
                else bytes[at] = uint8_t(rng.next());
            }
            lo.weldPositions = (i & 1) != 0;
            Mesh m;
            MeshLoadInfo info;
            err.clear();
            if (!loadMesh(bytes.data(), bytes.size(), lo, m, info, err)) {
                CHECK(!err.empty());
                continue;
            }
            ++accepted;
            const uint32_t issues = validate(m, {false, Real(0)});
            CHECK((issues & ~uint32_t(ValidationIssue::DegenerateIndex)) == 0);
            weldVertices(m);
            removeTJunctions(m, (i & 2) ? Real(0.05) : Real(0));
            removeInteriorTriangles(m, 32);
            fixOrientation(m);
            computeNormals(m);
            Mesh reduced;
            simplify(m, reduced, {});
        }
    }
    CHECK(accepted > 100);  // otherwise the loop above tests nothing
}
