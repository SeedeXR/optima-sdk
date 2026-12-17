// optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
#include <cmath>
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
