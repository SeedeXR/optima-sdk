// optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
#include <clocale>
#include <cmath>
#include <locale>
#include <string>
#include <vector>

#include "optima/optima.h"
#include "test_util.h"

using namespace optima;
using namespace optima::test;

namespace {
Mesh makeCubeMesh() {
    Mesh m;
    const Vec3 pts[8] = {{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},
                         {-1,-1, 1},{1,-1, 1},{1,1, 1},{-1,1, 1}};
    for (auto p : pts) m.addVertex(p);
    const Index tris[12][3] = {
        {0,2,1},{0,3,2}, {4,5,6},{4,6,7},
        {0,1,5},{0,5,4}, {2,3,7},{2,7,6},
        {0,4,7},{0,7,3}, {1,2,6},{1,6,5},
    };
    for (int i = 0; i < 12; ++i) m.addTriangle(tris[i][0], tris[i][1], tris[i][2], Index(i / 6));
    computeNormals(m);
    int ui = m.requireAttribute(attr::kUv, 2);
    for (Index t = 0; t < m.triangleCount(); ++t) {
        Real* a = m.corner[ui].at(t, 0); a[0] = 0; a[1] = 0;
        Real* b = m.corner[ui].at(t, 1); b[0] = 1; b[1] = 0;
        Real* c = m.corner[ui].at(t, 2); c[0] = 1; c[1] = 1;
    }
    return m;
}
}  // namespace

OPTIMA_TEST(io, json_parse_and_dump) {
    const std::string src = R"({"name":"optima\n\u0041","ok":true,"n":3.5,"arr":[1,null,false,{"k":"v"}]})";
    Json j;
    std::string err;
    CHECK(parseJson(src.c_str(), src.size(), j, err));
    CHECK(j.isObject());
    CHECK(j.getBool("ok", false));
    CHECK_NEAR(j.getNumber("n", 0.0), 3.5, 1e-12);
    std::string fallback;
    CHECK(j.getString("name", fallback) == "optima\nA");

    std::string dumped = j.dump(2);
    Json j2;
    CHECK(parseJson(dumped.c_str(), dumped.size(), j2, err));
    CHECK_NEAR(j2.getNumber("n", 0.0), 3.5, 1e-12);
}

OPTIMA_TEST(io, base64_roundtrip) {
    std::vector<uint8_t> raw(257);
    for (size_t i = 0; i < raw.size(); ++i) raw[i] = uint8_t((i * 37) & 0xFFu);
    std::string b64 = base64Encode(raw.data(), raw.size());
    std::vector<uint8_t> dec;
    CHECK(base64Decode(b64, dec));
    CHECK(dec == raw);
}

OPTIMA_TEST(io, obj_ply_stl_gltf_glb_roundtrip) {
    Mesh cube = makeCubeMesh();
    const Real origArea = cube.surfaceArea();

    const MeshFormat formats[] = {MeshFormat::Obj, MeshFormat::Ply, MeshFormat::Stl,
                                  MeshFormat::Glb, MeshFormat::Gltf};
    for (MeshFormat fmt : formats) {
        MeshSaveOptions so;
        so.format = fmt;
        so.binary = true;
        so.materials = {"matA", "matB"};
        std::vector<uint8_t> buf;
        std::string err;
        CHECK_MSG(saveMesh(cube, so, buf, err), err);

        Mesh loaded;
        MeshLoadInfo info;
        MeshLoadOptions lo;
        lo.weldPositions = (fmt == MeshFormat::Stl);
        if (fmt == MeshFormat::Obj) lo.pathHint = "cube.obj";
        else if (fmt == MeshFormat::Gltf) lo.pathHint = "cube.gltf";
        CHECK_MSG(loadMesh(buf.data(), buf.size(), lo, loaded, info, err), err);
        CHECK_EQ(loaded.triangleCount(), cube.triangleCount());
        CHECK_NEAR(loaded.surfaceArea(), origArea, 1e-3);
        if (fmt != MeshFormat::Stl) {
            CHECK(loaded.findAttribute(attr::kNormal) >= 0);
            CHECK(loaded.findAttribute(attr::kUv) >= 0);
        }
    }

    // UVs keep their place in the image across formats that disagree on the direction of V.
    const int ui = cube.findAttribute(attr::kUv);
    for (MeshFormat fmt : {MeshFormat::Obj, MeshFormat::Ply, MeshFormat::Glb}) {
        MeshSaveOptions so;
        so.format = fmt;
        std::vector<uint8_t> buf;
        std::string err;
        CHECK(saveMesh(cube, so, buf, err));
        Mesh loaded;
        MeshLoadInfo info;
        CHECK(loadMesh(buf.data(), buf.size(), {}, loaded, info, err));
        const int li = loaded.findAttribute(attr::kUv);
        for (Index c = 0; c < 36; ++c) CHECK_EQ(loaded.corner[li].at(c / 3, c % 3)[1], cube.corner[ui].at(c / 3, c % 3)[1]);
    }
    const std::string obj = "v 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\nf 1/1 2/2 3/3\n";
    Mesh tri;
    MeshLoadInfo triInfo;
    std::string triErr;
    CHECK(loadMesh(reinterpret_cast<const uint8_t*>(obj.data()), obj.size(), {}, tri, triInfo, triErr));
    CHECK_EQ(tri.corner[0].at(0, 0)[1], Real(1));  // OBJ (0,0) is the bottom of the image
    CHECK_EQ(tri.corner[0].at(0, 2)[1], Real(0));

    // Also test ASCII PLY and ASCII STL.
    for (MeshFormat fmt : {MeshFormat::Ply, MeshFormat::Stl}) {
        MeshSaveOptions so;
        so.format = fmt;
        so.binary = false;
        std::vector<uint8_t> buf;
        std::string err;
        CHECK(saveMesh(cube, so, buf, err));
        Mesh loaded;
        MeshLoadInfo info;
        MeshLoadOptions lo;
        lo.pathHint = (fmt == MeshFormat::Ply) ? "a.ply" : "a.stl";
        CHECK(loadMesh(buf.data(), buf.size(), lo, loaded, info, err));
        CHECK_EQ(loaded.triangleCount(), cube.triangleCount());
    }
}

// Two instances of one cube, the second mirrored by its node. glTF defines the winding of a node with
// a negative determinant as reversed, so both must come out facing outward, normals included.
OPTIMA_TEST(io, mirrored_gltf_nodes_keep_facing_outward) {
    Mesh cube = makeCubeMesh();
    MeshSaveOptions so;
    so.format = MeshFormat::Gltf;
    std::vector<uint8_t> buf;
    std::string err;
    CHECK(saveMesh(cube, so, buf, err));
    Json root;
    CHECK(parseJson(reinterpret_cast<const char*>(buf.data()), buf.size(), root, err));
    Json nodes;
    const std::string two = R"([{"mesh":0},{"mesh":0,"translation":[5,0,0],"scale":[-1,2,1]}])";
    CHECK(parseJson(two.data(), two.size(), nodes, err));
    root.set("nodes", nodes);
    const std::string text = root.dump();

    Mesh m;
    MeshLoadInfo info;
    MeshLoadOptions lo;
    lo.pathHint = "two.gltf";
    lo.weldPositions = true;
    CHECK_MSG(loadMesh(reinterpret_cast<const uint8_t*>(text.data()), text.size(), lo, m, info, err), err);
    CHECK_EQ(m.triangleCount(), 24u);
    CHECK_NEAR(Topology::enclosedVolume(m), 8.0 + 16.0, 1e-4);
    const int ni = m.findAttribute(attr::kNormal);
    CHECK(ni >= 0);
    for (Index t = 0; t < m.triangleCount(); ++t) {
        const Vec3 face = normalize(triangleNormal(m.positions[m.indices[t * 3]], m.positions[m.indices[t * 3 + 1]],
                                                   m.positions[m.indices[t * 3 + 2]]));
        for (uint32_t k = 0; k < 3; ++k) {
            const Real* n = m.corner[ni].at(t, k);
            CHECK(dot(face, Vec3{n[0], n[1], n[2]}) > Real(0.99));
        }
    }
}

// Text files and JSON are the same in every country. A program around the library may have set a locale with a
// decimal comma and dots between thousands; and no digit may be lost on the way.
OPTIMA_TEST(io, numbers_in_text_survive_every_locale) {
    struct Comma : std::numpunct<char> {
        char do_decimal_point() const override { return ','; }
        char do_thousands_sep() const override { return '.'; }
        std::string do_grouping() const override { return "\3"; }
    };
    const std::string cBefore = std::setlocale(LC_ALL, nullptr);
    const std::locale before = std::locale::global(std::locale(std::locale::classic(), new Comma));
    for (const char* name : {"de_DE.UTF-8", "fr_FR.UTF-8", "de-DE", "German_Germany.1252"}) {
        if (std::setlocale(LC_ALL, name)) break;  // not installed everywhere; the C++ locale above always is
    }

    Mesh m;
    uint32_t h = 1;
    auto next = [&] {
        h = h * 1664525u + 1013904223u;
        return Real((double(h >> 8) / 16777216.0 - 0.5) * (h % 7 == 0 ? 1e6 : h % 5 == 0 ? 1e-6 : 10.0));
    };
    for (int i = 0; i < 1500; ++i) {  // more than 1,000 vertices: indices with a thousands separator
        const Index a = m.addVertex({next(), next(), next()});
        m.addVertex({next(), next(), next()});
        m.addVertex({next(), next(), next()});
        m.addTriangle(a, a + 1, a + 2);
    }
    for (MeshFormat format : {MeshFormat::Obj, MeshFormat::Ply, MeshFormat::Stl, MeshFormat::Gltf}) {
        MeshSaveOptions save;
        save.format = format;
        save.binary = false;
        std::vector<uint8_t> bytes;
        std::string error;
        CHECK_MSG(saveMesh(m, save, bytes, error), error);
        MeshLoadOptions load;
        load.pathHint = format == MeshFormat::Obj ? "a.obj" : format == MeshFormat::Ply ? "a.ply" : format == MeshFormat::Stl ? "a.stl" : "a.gltf";
        Mesh back;
        MeshLoadInfo info;
        CHECK_MSG(loadMesh(bytes.data(), bytes.size(), load, back, info, error), error);
        CHECK_EQ(back.triangleCount(), m.triangleCount());
        size_t changed = 0;
        for (size_t c = 0; c < m.indices.size(); ++c) changed += !(back.positions[back.indices[c]] == m.positions[m.indices[c]]);
        CHECK_MSG(changed == 0, std::to_string(changed) + " corners changed in format " + std::to_string(int(format)));
    }
    Json j;
    std::string error;
    const std::string text = R"({"n": 1234.5, "big": 1234567})";
    CHECK(parseJson(text.c_str(), text.size(), j, error));
    CHECK_EQ(j.getNumber("n", 0), 1234.5);
    CHECK(j.dump(0).find("1234.5") != std::string::npos);

    std::locale::global(before);
    std::setlocale(LC_ALL, cBefore.c_str());
}

// Coordinates can be tiny, down to numbers a float can only just hold.
OPTIMA_TEST(io, tiny_numbers_do_not_end_an_ascii_stl) {
    Mesh m;
    for (int i = 0; i < 50; ++i) {
        const Index a = m.addVertex({Real(i), Real(1e-39), 0});
        m.addVertex({Real(i), 1, Real(-3e-42)});
        m.addVertex({Real(i) + Real(0.5), 0, 1});
        m.addTriangle(a, a + 1, a + 2);
    }
    MeshSaveOptions save;
    save.format = MeshFormat::Stl;
    save.binary = false;
    std::vector<uint8_t> bytes;
    std::string error;
    CHECK(saveMesh(m, save, bytes, error));
    MeshLoadOptions load;
    load.pathHint = "a.stl";
    Mesh back;
    MeshLoadInfo info;
    CHECK(loadMesh(bytes.data(), bytes.size(), load, back, info, error));
    CHECK_EQ(back.triangleCount(), m.triangleCount());
}
