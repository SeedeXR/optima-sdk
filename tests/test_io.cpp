// optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
#include <filesystem>
#include <clocale>
#include <cmath>
#include <cstring>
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

namespace {
/// A document of two triangles: the first with material 0 (textured, two-sided, with extensions), the second without one.
std::string texturedGltf(const std::string& image, bool external) {
    std::vector<uint8_t> bin;
    auto put = [&](std::initializer_list<float> values) {
        for (float v : values) {
            uint8_t b[4];
            std::memcpy(b, &v, 4);
            bin.insert(bin.end(), b, b + 4);
        }
    };
    put({0, 0, 0, 1, 0, 0, 0, 1, 0});    // positions, 36 bytes
    put({0, 0, 1, 0, 0, 1});             // uv, 24
    put({0.5f, 0.5f, 1, 0.5f, 0.5f, 1}); // uv1, 24
    const std::string picture = external ? R"({"name": "bark", "uri": ")" + image + R"("})"
                                         : R"({"name": "bark", "mimeType": "image/png", "uri": "data:image/png;base64,)" + image + R"("})";
    return R"({"asset": {"version": "2.0"}, "extensionsUsed": ["KHR_texture_transform", "KHR_materials_ior", "UNRELATED_lights"],
      "buffers": [{"byteLength": 84, "uri": "data:application/octet-stream;base64,)" + base64Encode(bin.data(), bin.size()) + R"("}],
      "bufferViews": [{"buffer": 0, "byteLength": 36}, {"buffer": 0, "byteOffset": 36, "byteLength": 24}, {"buffer": 0, "byteOffset": 60, "byteLength": 24}],
      "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0,0,0], "max": [1,1,0]},
                    {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC2"}, {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC2"}],
      "materials": [{"name": "leaf", "doubleSided": true, "alphaMode": "MASK", "alphaCutoff": 0.25,
        "pbrMetallicRoughness": {"baseColorFactor": [0.5, 1, 0.25, 1], "roughnessFactor": 0.75,
          "baseColorTexture": {"index": 0, "extensions": {"KHR_texture_transform": {"scale": [2, 2]}}}},
        "occlusionTexture": {"index": 0, "texCoord": 1}, "extensions": {"KHR_materials_ior": {"ior": 1.4}}}],
      "textures": [{"source": 0, "sampler": 0}], "samplers": [{"wrapS": 33071}], "images": [)" + picture + R"(],
      "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1, "TEXCOORD_1": 2}, "material": 0}]},
                 {"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1, "TEXCOORD_1": 2}}]}],
      "nodes": [{"mesh": 0}, {"mesh": 1, "translation": [0, 0, 5]}], "scenes": [{"nodes": [0, 1]}], "scene": 0})";
}
}  // namespace

// A reduced model has to look like the original: the same materials, textures and images, bit by bit.
OPTIMA_TEST(io, gltf_keeps_materials_textures_and_images) {
    Image picture(4, 4, 3);
    const Real red[3] = {1, 0, 0};
    picture.setTexel(1, 2, red);
    std::vector<uint8_t> png;
    std::string error;
    CHECK(saveImage(picture, ImageFormat::PNG, {}, png, &error));
    const std::string text = texturedGltf(base64Encode(png.data(), png.size()), false);
    for (MeshFormat format : {MeshFormat::Glb, MeshFormat::Gltf}) {
        Mesh m;
        MeshLoadInfo info;
        MeshLoadOptions load;
        load.pathHint = "a.gltf";
        CHECK_MSG(loadMesh(reinterpret_cast<const uint8_t*>(text.data()), text.size(), load, m, info, error), error);
        CHECK(info.warnings.empty());
        CHECK_EQ(m.materials.size(), size_t(2));
        CHECK_EQ(m.materials[0], 0u);
        CHECK_EQ(m.materials[1], 1u);  // not the leaf: it had none
        for (int pass = 0; pass < 2; ++pass) {  // there and back twice: nothing wears off
            MeshSaveOptions save;
            save.format = format;
            save.materials = info.materials;
            save.appearance = info.appearance;
            std::vector<uint8_t> bytes;
            CHECK_MSG(saveMesh(m, save, bytes, error), error);
            load.pathHint = format == MeshFormat::Glb ? "b.glb" : "b.gltf";
            info = {};
            CHECK_MSG(loadMesh(bytes.data(), bytes.size(), load, m, info, error), error);
            const std::string all(bytes.begin(), bytes.end());
            CHECK(all.find("KHR_texture_transform") != std::string::npos && all.find("extensionsUsed") != std::string::npos);
            CHECK(all.find("UNRELATED_lights") == std::string::npos);
        }
        CHECK(info.appearance != nullptr);
        const GltfAppearance& look = *info.appearance;
        const Json& leaf = look.materials.items[0];
        CHECK(leaf.getBool("doubleSided", false));
        CHECK(leaf.getString("alphaMode", "") == "MASK");
        CHECK_EQ(leaf.getNumber("alphaCutoff", 0), 0.25);
        CHECK_EQ(leaf.find("pbrMetallicRoughness")->getNumber("roughnessFactor", 0), 0.75);
        CHECK_EQ(leaf.find("occlusionTexture")->getNumber("texCoord", 0), 1.0);
        CHECK_EQ(look.samplers.items[0].getNumber("wrapS", 0), 33071.0);
        CHECK_EQ(look.images.size(), size_t(1));
        CHECK(look.images[0].bytes && *look.images[0].bytes == png);
        CHECK(look.images[0].properties.getString("name", "") == "bark");
        CHECK_EQ(m.materials.size(), size_t(2));
        CHECK_EQ(m.materials[1], 1u);
        CHECK(!look.materials.items[1].getBool("doubleSided", false));
        const int second = m.findAttribute(attr::kUv1);
        CHECK(second >= 0);
        CHECK_EQ(m.corner[size_t(second)].at(0, 1)[0], Real(1));

        GltfAppearance bare = look;  // for new texture coordinates
        bare.removeTextures();
        CHECK(bare.images.empty() && bare.textures.items.empty());
        CHECK(bare.materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture") == nullptr);
        CHECK(bare.materials.items[0].find("occlusionTexture") == nullptr);
        CHECK_EQ(bare.materials.items[0].find("pbrMetallicRoughness")->getNumber("roughnessFactor", 0), 0.75);
    }
}

// A document can name any file of the disk as an image. Only pictures may travel on into the result.
OPTIMA_TEST(io, gltf_images_that_are_no_images_stay_out) {
    for (const char* uri : {"CMakeLists.txt", "../../../../../../../../etc/passwd", "does-not-exist.png", "%zz"}) {
        const std::string text = texturedGltf(uri, true);
        Mesh m;
        MeshLoadInfo info;
        MeshLoadOptions load;
        load.pathHint = "a.gltf";
        std::string error;
        CHECK_MSG(loadMesh(reinterpret_cast<const uint8_t*>(text.data()), text.size(), load, m, info, error), error);
        CHECK_EQ(info.warnings.size(), size_t(1));
        CHECK(!info.appearance->images[0].bytes);
        CHECK(!info.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));
        MeshSaveOptions save;
        save.format = MeshFormat::Glb;
        save.appearance = info.appearance;
        std::vector<uint8_t> bytes;
        CHECK(saveMesh(m, save, bytes, error));
        CHECK(loadMesh(bytes.data(), bytes.size(), {}, m, info, error));
        CHECK_EQ(info.appearance->images.size(), size_t(1));  // a stand-in, so that numbers stay right
    }
}

namespace {
/// One triangle with texture coordinates and the given rest of the document.
std::string triangleGltf(const std::string& rest, const std::string& attributes = R"("POSITION": 0, "TEXCOORD_0": 1)") {
    const float values[15] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 1};
    return R"({"asset": {"version": "2.0"}, "buffers": [{"byteLength": 60, "uri": "data:application/octet-stream;base64,)" +
           base64Encode(reinterpret_cast<const uint8_t*>(values), sizeof values) + R"("}],
      "bufferViews": [{"buffer": 0, "byteLength": 36}, {"buffer": 0, "byteOffset": 36, "byteLength": 24}],
      "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}, {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC2"},
                    {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}],
      "meshes": [{"primitives": [{"attributes": {)" + attributes + R"(}, "material": 0}]}], )" + rest + "}";
}

/// Reads the document, writes it as .glb and reads that.
MeshLoadInfo thereAndBack(const std::string& text, std::string& written, Mesh& m, MeshLoadInfo* first = nullptr) {
    MeshLoadInfo info;
    MeshLoadOptions load;
    load.pathHint = "a.gltf";
    std::string error;
    CHECK_MSG(loadMesh(reinterpret_cast<const uint8_t*>(text.data()), text.size(), load, m, info, error), error);
    if (first) *first = info;
    MeshSaveOptions save;
    save.format = MeshFormat::Glb;
    save.appearance = info.appearance;
    std::vector<uint8_t> bytes;
    CHECK_MSG(saveMesh(m, save, bytes, error), error);
    written.assign(bytes.begin(), bytes.end());
    CHECK_MSG(loadMesh(bytes.data(), bytes.size(), {}, m, info, error), error);
    return info;
}

std::string dataUri(const std::string& bytes) {
    return R"({"uri": "data:image/png;base64,)" + base64Encode(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()) + R"("})";
}
const std::string kPng("\x89PNG\r\n\x1a\n and so on", 18);
}  // namespace

// What a texture masked must not cover everything once the texture is gone, be it left out or unreadable.
OPTIMA_TEST(io, gltf_factors_go_with_the_textures_that_masked_them) {
    const std::string material = R"("materials": [{"emissiveFactor": [1, 1, 1], "emissiveTexture": {"index": 0}, "normalTexture": {"index": 0},
      "pbrMetallicRoughness": {"baseColorFactor": [0.5, 0, 0, 1], "baseColorTexture": {"index": 0}, "metallicRoughnessTexture": {"index": 0}},
      "extensions": {"KHR_materials_transmission": {"transmissionFactor": 1, "transmissionTexture": {"index": 0}}, "KHR_materials_clearcoat": {"clearcoatFactor": 0.5, "clearcoatRoughnessFactor": 0.6, "clearcoatRoughnessTexture": {"index": 0}},
        "KHR_materials_specular": {"specularFactor": 0.2, "specularTexture": {"index": 0}, "specularColorFactor": [0.9, 0.4, 0.1], "specularColorTexture": {"index": 0}},
        "KHR_materials_pbrSpecularGlossiness": {"diffuseFactor": [0.5, 1, 1, 1], "diffuseTexture": {"index": 0}, "specularGlossinessTexture": {"index": 0}}},
      "extras": {"lightTexture": {"index": 7}, "extensions": {"mine": 1}}}], "textures": [{"source": 0}], "images": [)";
    for (bool readable : {true, false}) {
        Mesh m;
        std::string written;
        MeshLoadInfo info = thereAndBack(triangleGltf(material + (readable ? dataUri(kPng) : R"({"uri": "missing.png"})") + "]"), written, m);
        if (readable) {
            CHECK(info.appearance->materials.items[0].find("emissiveFactor"));
            CHECK(info.appearance->removeTextures());
            CHECK(!info.appearance->removeTextures());  // none left
        }
        const Json& left = info.appearance->materials.items[0];
        CHECK(!left.find("emissiveTexture") && !left.find("emissiveFactor") && !left.find("normalTexture"));
        CHECK(!left.find("pbrMetallicRoughness")->find("baseColorTexture"));
        CHECK_EQ(left.find("pbrMetallicRoughness")->find("baseColorFactor")->items[0].number, 0.5);
        CHECK_EQ(left.find("pbrMetallicRoughness")->getNumber("metallicFactor", 1), 0.0);
        CHECK(!left.find("extensions")->find("KHR_materials_transmission")->find("transmissionFactor"));
        CHECK_EQ(left.find("extensions")->find("KHR_materials_clearcoat")->getNumber("clearcoatFactor", 0), 0.5);
        CHECK_EQ(left.find("extensions")->find("KHR_materials_clearcoat")->getNumber("clearcoatRoughnessFactor", 0), 0.6);
        CHECK(!left.find("extensions")->find("KHR_materials_clearcoat")->find("clearcoatRoughnessTexture"));
        CHECK_EQ(left.find("extensions")->find("KHR_materials_specular")->getNumber("specularFactor", 1), 0.2);
        CHECK_EQ(left.find("extensions")->find("KHR_materials_specular")->find("specularColorFactor")->items[1].number, 0.4);
        const Json* glossy = left.find("extensions")->find("KHR_materials_pbrSpecularGlossiness");
        CHECK_EQ(glossy->find("diffuseFactor")->items[0].number, 0.5);
        CHECK_EQ(glossy->getNumber("glossinessFactor", 1), 0.0);
        CHECK_EQ(glossy->find("specularFactor")->items[2].number, 0.04);
        CHECK(left.find("extras")->find("lightTexture"));
        CHECK(written.find("\"extensionsUsed\":[\"KHR_materials_clearcoat\",\"KHR_materials_pbrSpecularGlossiness\",\"KHR_materials_specular\",\"KHR_materials_transmission\"]") != std::string::npos);
    }
}

OPTIMA_TEST(io, gltf_extensions_stay_declared_and_complete) {
    const std::string ktx("\xABKTX 20\xBB\r\n\x1a\n and so on", 22), avif("\0\0\0\x1c" "ftypavif and so on", 22), dds("DDS | and so on");
    Mesh m;
    std::string written;
    // Only as KTX2, so the reader has to know that extension. What refers to shared data at the top of the document goes.
    MeshLoadInfo info = thereAndBack(triangleGltf(R"("extensionsRequired": ["KHR_texture_basisu", "KHR_unused"], "extensions": {"KHR_xmp_json_ld": {"packets": [{}]}},
      "materials": [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}, "extensions": {"KHR_xmp_json_ld": {"packet": 0}}}],
      "textures": [{"extensions": {"KHR_texture_basisu": {"source": 0}}}], "images": [)" + dataUri(ktx) + "]"), written, m);
    CHECK(written.find("\"extensionsRequired\":[\"KHR_texture_basisu\"]") != std::string::npos);
    CHECK(written.find("KHR_xmp_json_ld") == std::string::npos);
    CHECK(info.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));

    // Other formats with a fallback. An unreadable source goes, the readable one stays.
    info = thereAndBack(triangleGltf(R"("materials": [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}, "normalTexture": {"index": 1, "texCoord": 2}, "occlusionTexture": {"index": 1, "texCoord": 1}}],
      "textures": [{"source": 2, "extensions": {"EXT_texture_avif": {"source": 0}}}, {"source": 3, "extensions": {"MSFT_texture_dds": {"source": 1}}}],
      "images": [)" + dataUri(avif) + "," + dataUri(dds) + R"(, {"uri": "missing.png"}, )" + dataUri(kPng) + "]"), written, m);
    CHECK(info.appearance->images[0].bytes && std::string(info.appearance->images[0].bytes->begin(), info.appearance->images[0].bytes->end()) == avif);
    CHECK(written.find("image/vnd-ms.dds") != std::string::npos);
    CHECK(!info.appearance->textures.items[0].find("source"));
    CHECK(info.appearance->textures.items[1].find("source"));
    CHECK(info.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));
    CHECK(!info.appearance->materials.items[0].find("normalTexture"));     // a third set is not read
    CHECK(!info.appearance->materials.items[0].find("occlusionTexture"));  // the mesh has no second one
}

// A few bytes that name one image again and again must not become gigabytes.
OPTIMA_TEST(io, gltf_images_do_not_multiply) {
    const std::string picture = kPng + std::string(100000, 'x');
    std::string images, overlapping, views;
    for (int i = 0; i < 200; ++i) {
        images += std::string(i ? "," : "") + R"({"bufferView": 0})";
        overlapping += std::string(i ? "," : "") + R"({"bufferView": )" + std::to_string(i) + "}";
        views += std::string(i ? "," : "") + R"({"buffer": 0, "byteLength": )" + std::to_string(picture.size() - size_t(i)) + "}";
    }
    for (const std::string& list : {images, overlapping}) {
        const std::string text = R"({"asset": {"version": "2.0"}, "buffers": [{"byteLength": 1, "uri": "data:application/octet-stream;base64,)" +
            base64Encode(reinterpret_cast<const uint8_t*>(picture.data()), picture.size()) + R"("}], "bufferViews": [)" + views + R"(],
            "accessors": [{"bufferView": 0, "componentType": 5121, "count": 3, "type": "VEC3"}], "images": [)" + list + R"(], "textures": [{"source": 0}],
            "materials": [{"normalTexture": {"index": 0}}], "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "material": 0}]}]})";
        Mesh m;
        MeshLoadInfo info;
        MeshLoadOptions load;
        load.pathHint = "a.gltf";
        std::string error;
        CHECK_MSG(loadMesh(reinterpret_cast<const uint8_t*>(text.data()), text.size(), load, m, info, error), error);
        CHECK_EQ(info.appearance->images.size(), size_t(200));
        m.requireAttribute(attr::kUv, 2);
        MeshSaveOptions save;
        save.format = MeshFormat::Glb;
        save.appearance = info.appearance;
        std::vector<uint8_t> bytes;
        CHECK_MSG(saveMesh(m, save, bytes, error), error);
        CHECK(bytes.size() > picture.size() && bytes.size() < picture.size() + 60000);
    }
}

// Parts without vertex colours are white, also next to coloured ones. Nothing of an earlier file stays in `info`.
OPTIMA_TEST(io, gltf_parts_without_colours_are_white) {
    const std::string coloured = R"({"primitives": [{"attributes": {"POSITION": 0, "COLOR_0": 2}}]})", plain = R"({"primitives": [{"attributes": {"POSITION": 0}}]})";
    for (bool first : {true, false}) {
        std::string text = triangleGltf(R"("materials": [{"name": "x"}])");
        const size_t at = text.find("\"meshes\": [") + 11;
        text = text.substr(0, at) + (first ? coloured + "," + plain : plain + "," + coloured) + text.substr(text.find("], \"materials\"")).insert(1, R"(, "nodes": [{"mesh": 0}, {"mesh": 1}], "scenes": [{"nodes": [0, 1]}], "scene": 0)");
        Mesh m;
        std::string written;
        MeshLoadInfo info = thereAndBack(text, written, m);
        CHECK_EQ(m.triangleCount(), 2u);
        const CornerAttribute& colour = m.corner[size_t(m.findAttribute(attr::kColor))];
        int white = 0;
        for (Index t = 0; t < 2; ++t) white += colour.at(t, 0)[0] == 1 && colour.at(t, 0)[1] == 1 && colour.at(t, 0)[2] == 1 && colour.at(t, 0)[3] == 1;
        CHECK_EQ(white, 1);

        const std::string obj = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
        MeshLoadOptions load;
        load.pathHint = "a.obj";
        std::string error;
        CHECK(loadMesh(reinterpret_cast<const uint8_t*>(obj.data()), obj.size(), load, m, info, error));
        CHECK(!info.appearance);
    }
}

// Several files into one: each keeps its materials, textures and images; colours and normals that one side lacks are
// white and computed, not black and zero.
OPTIMA_TEST(io, models_join_with_their_materials) {
    auto load = [](const std::string& text, const char* name) {
        std::pair<Mesh, MeshLoadInfo> model;
        MeshLoadOptions options;
        options.pathHint = name;
        std::string error;
        CHECK_MSG(loadMesh(reinterpret_cast<const uint8_t*>(text.data()), text.size(), options, model.first, model.second, error), error);
        return model;
    };
    const std::string red = kPng + "red", blue = kPng + "blue";
    auto [all, info] = load(triangleGltf(R"("materials": [{"name": "paint", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}}],
      "textures": [{"source": 0, "sampler": 0}], "samplers": [{"wrapS": 33071}], "images": [)" + dataUri(red) + "]", R"("POSITION": 0, "TEXCOORD_0": 1, "COLOR_0": 2)"), "a.gltf");
    const auto [second, secondInfo] = load(triangleGltf(R"("materials": [{"name": "glass", "alphaMode": "BLEND", "normalTexture": {"index": 0},
      "extensions": {"KHR_materials_clearcoat": {"clearcoatTexture": {"index": 1}}}}],
      "textures": [{"source": 1}, {"source": 0, "sampler": 0}], "samplers": [{"wrapT": 33648}], "images": [)" + dataUri(red) + "," + dataUri(blue) + "]",
      R"("POSITION": 0, "TEXCOORD_0": 1, "NORMAL": 2)"), "b.gltf");
    const auto [third, thirdInfo] = load("v 0 0 2\nv 1 0 2\nv 0 1 2\nusemtl rubber\nf 1 2 3\n", "c.obj");
    CHECK(appendModel(all, info, second, secondInfo));
    CHECK(appendModel(all, info, third, thirdInfo));

    CHECK_EQ(all.triangleCount(), 3u);
    CHECK(all.materials == std::vector<uint32_t>({0, 1, 2}));
    CHECK(info.materials == std::vector<std::string>({"paint", "glass", "rubber"}));
    const GltfAppearance& look = *info.appearance;
    CHECK_EQ(look.materials.items.size(), size_t(3));
    CHECK(look.materials.items[2].getString("name", "") == "rubber");
    auto imageOf = [&](const Json& reference) {
        const Json& texture = look.textures.items[size_t(reference.getNumber("index", -1))];
        return std::string(look.images[size_t(texture.getNumber("source", -1))].bytes->begin(), look.images[size_t(texture.getNumber("source", -1))].bytes->end());
    };
    auto samplerOf = [&](const Json& reference) { return look.samplers.items[size_t(look.textures.items[size_t(reference.getNumber("index", -1))].getNumber("sampler", -1))]; };
    const Json& glass = look.materials.items[1];
    CHECK(imageOf(*look.materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture")) == red);
    CHECK(imageOf(*glass.find("normalTexture")) == blue);
    const Json& coat = *glass.find("extensions")->find("KHR_materials_clearcoat")->find("clearcoatTexture");
    CHECK(imageOf(coat) == red);
    CHECK_EQ(samplerOf(coat).getNumber("wrapT", 0), 33648.0);
    CHECK_EQ(samplerOf(*look.materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture")).getNumber("wrapS", 0), 33071.0);

    const CornerAttribute& colour = all.corner[size_t(all.findAttribute(attr::kColor))];
    const CornerAttribute& normal = all.corner[size_t(all.findAttribute(attr::kNormal))];
    for (Index t = 1; t < 3; ++t) CHECK(colour.at(t, 0)[0] == 1 && colour.at(t, 2)[colour.dim - 1] == 1);
    for (Index t : {0u, 2u}) CHECK_EQ(normal.at(t, 1)[2], Real(1));
    // The same image in two files is kept once; a primitive without material keeps the name of its plain one; a file
    // without texture coordinates brings no textures, which would be read at one place everywhere.
    CHECK(look.images[0].bytes == look.images[1].bytes);
    auto [plainFirst, plainInfo] = load(triangleGltf(R"("materials": [{"name": "x"}])").insert(0, ""), "d.gltf");
    {
        std::string text = triangleGltf(R"("materials": [{"name": "x", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}}], "textures": [{"source": 0}], "images": [)" + dataUri(blue) + "]", R"("POSITION": 0)");
        text.replace(text.find(R"(, "material": 0)"), 15, "");
        const auto [bare, bareInfo] = load(text, "e.gltf");
        CHECK(appendModel(plainFirst, plainInfo, bare, bareInfo));
        CHECK(plainInfo.materials.back() == "default");
        CHECK(plainInfo.appearance->materials.items.back().getString("name", "") == "default");
        for (const Json& material : plainInfo.appearance->materials.items) CHECK(!material.find("pbrMetallicRoughness") || !material.find("pbrMetallicRoughness")->find("baseColorTexture"));
    }

    // And written as one file that reads as it was.
    std::string written;
    Mesh back;
    MeshSaveOptions save;
    save.format = MeshFormat::Glb;
    save.materials = info.materials;
    save.appearance = info.appearance;
    std::vector<uint8_t> bytes;
    std::string error;
    CHECK_MSG(saveMesh(all, save, bytes, error), error);
    MeshLoadInfo again;
    MeshLoadOptions options;
    options.pathHint = "all.glb";
    CHECK_MSG(loadMesh(bytes.data(), bytes.size(), options, back, again, error), error);
    CHECK_EQ(back.triangleCount(), 3u);
    CHECK_EQ(again.appearance->materials.items.size(), size_t(3));
    CHECK(again.appearance->materials.items[1].getString("alphaMode", "") == "BLEND");
}

// Primitives may share their vertices, as ours do: each takes only those it uses, not all of them.
OPTIMA_TEST(io, gltf_primitives_take_only_their_vertices) {
    Mesh m;
    for (int y = 0; y <= 10; ++y) for (int x = 0; x <= 10; ++x) m.addVertex({Real(x), Real(y), 0});
    for (Index y = 0; y < 10; ++y) {
        for (Index x = 0; x < 10; ++x) {
            const Index a = y * 11 + x;
            m.addTriangle(a, a + 1, a + 12);
            m.addTriangle(a, a + 12, a + 11);
        }
    }
    m.materials.resize(m.triangleCount());
    for (Index t = 0; t < m.triangleCount(); ++t) m.materials[t] = t / 40;  // five bands of two rows
    MeshSaveOptions save;
    save.format = MeshFormat::Glb;
    save.materials = {"a", "b", "c", "d", "e"};
    std::vector<uint8_t> bytes;
    std::string error;
    CHECK_MSG(saveMesh(m, save, bytes, error), error);
    Mesh back;
    MeshLoadInfo info;
    MeshLoadOptions load;
    load.pathHint = "a.glb";
    CHECK_MSG(loadMesh(bytes.data(), bytes.size(), load, back, info, error), error);
    CHECK_EQ(back.triangleCount(), m.triangleCount());
    CHECK_EQ(back.vertexCount(), m.vertexCount() + 4 * 11);  // the rows between bands twice
    CHECK_NEAR(back.surfaceArea(), m.surfaceArea(), 1e-9);
    CHECK(back.bounds().mn == m.bounds().mn && back.bounds().mx == m.bounds().mx);
}

// FBX through the SDK, in builds that have it. Others say what is missing.
OPTIMA_TEST(io, fbx_there_and_back) {
    const uint8_t head[] = "Kaydara FBX Binary  \0\x1a\0 and nothing more";
    Mesh m;
    MeshLoadInfo info;
    std::string error;
    CHECK(!loadMesh(head, sizeof head, {}, m, info, error));
    CHECK(error.find("FBX") != std::string::npos);
    MeshLoadOptions load;
    load.pathHint = "a.gltf";
    std::string text = texturedGltf(base64Encode(reinterpret_cast<const uint8_t*>(kPng.data()), kPng.size()), false);
    text.replace(text.find(R"("baseColorTexture")"), 0, R"("metallicFactor": 0.5, )");
    CHECK_MSG(loadMesh(reinterpret_cast<const uint8_t*>(text.data()), text.size(), load, m, info, error), error);
    computeNormals(m);
    const int colour = m.requireAttribute(attr::kColor, 4);
    for (size_t i = 0; i < m.corner[size_t(colour)].data.size(); ++i) m.corner[size_t(colour)].data[i] = Real(i % 5) / 4;
    MeshSaveOptions save;
    save.format = MeshFormat::Fbx;
    save.materials = info.materials;
    save.appearance = info.appearance;
    std::vector<uint8_t> bytes;
    if (!hasFbx()) {
        CHECK(!saveMesh(m, save, bytes, error));
        CHECK(error.find("OPTIMA_FBX_SDK") != std::string::npos);
        return;
    }
    CHECK_MSG(saveMesh(m, save, bytes, error), error);
    Mesh back;
    const std::vector<std::string> names = info.materials;
    load.pathHint = "somewhere/else.fbx";
    CHECK_MSG(loadMesh(bytes.data(), bytes.size(), load, back, info, error), error);
    CHECK(info.warnings.empty());  // the image is inside
    CHECK_EQ(back.triangleCount(), m.triangleCount());
    CHECK(info.materials == names);
    CHECK(back.materials == m.materials);
    for (Index c = 0; c < m.indices.size(); ++c) CHECK(length(back.positions[back.indices[c]] - m.positions[m.indices[c]]) < Real(1e-6));
    for (const char* name : {attr::kNormal, attr::kUv, attr::kUv1, attr::kColor}) {
        const CornerAttribute &was = m.corner[size_t(m.findAttribute(name))], &is = back.corner[size_t(back.findAttribute(name))];
        CHECK_EQ(was.data.size(), is.data.size());
        for (size_t i = 0; i < was.data.size(); ++i) CHECK_NEAR(was.data[i], is.data[i], 1e-6);
    }
    const Json& leaf = info.appearance->materials.items[0];
    const Json* surface = leaf.find("pbrMetallicRoughness");
    CHECK(leaf.getBool("doubleSided", false));
    CHECK(leaf.getString("alphaMode", "") == "MASK");
    CHECK_NEAR(surface->getNumber("roughnessFactor", 0), 0.75, 1e-6);
    CHECK_NEAR(surface->getNumber("metallicFactor", 0), 0.5, 1e-6);
    const Json* scale = surface->find("baseColorTexture")->find("extensions")->find("KHR_texture_transform")->find("scale");
    CHECK_EQ(scale->items[1].number, 2.0);
    CHECK_EQ(info.appearance->images.size(), size_t(1));
    CHECK(std::string(info.appearance->images[0].bytes->begin(), info.appearance->images[0].bytes->end()) == kPng);

    // Damaged files end in an error, not in a crash.
    for (size_t length : {size_t(30), bytes.size() / 4, bytes.size() / 2, bytes.size() - 200}) loadMesh(bytes.data(), length, load, back, info, error);
}

// What an independent review found lost or mixed up without a word.
OPTIMA_TEST(io, fbx_mixes_nothing_up) {
    if (!hasFbx()) return;
    std::string error;
    auto png = [&](Real red, Real green, Real blue, Real alphaLeft, Real alphaRight) {
        Image image(8, 8, 4);
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) {
                const Real c[4] = {red, green, blue, x < 4 ? alphaLeft : alphaRight};
                image.setTexel(x, y, c);
            }
        }
        std::vector<uint8_t> bytes;
        CHECK(saveImage(image, ImageFormat::PNG, {}, bytes, &error));
        return std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
    };
    auto look = std::make_shared<GltfAppearance>();
    look->materials = look->textures = look->samplers = Json::array();
    const std::string names[] = {"a_3.png", "b", "a", "A", "a.jpeg"};  // hard to keep apart
    for (int i = 0; i < 5; ++i) {
        GltfAppearance::Image image;
        image.properties = Json::object();
        image.properties.set("name", Json::string(names[i]));
        image.bytes = png(Real(0.2) * Real(i), Real(0.25), Real(0.75), i == 1 ? Real(0.5) : Real(1), i == 2 ? Real(0) : i == 1 ? Real(0.5) : Real(1));
        look->images.push_back(std::move(image));
        Json texture = Json::object(), reference = Json::object(), surface = Json::object(), material = Json::object();
        texture.set("source", Json::number_(i));
        look->textures.push(std::move(texture));
        reference.set("index", Json::number_(i));
        surface.set("baseColorTexture", reference);
        if (i == 4) surface.set("metallicRoughnessTexture", reference);
        material.set("pbrMetallicRoughness", std::move(surface));
        if (i == 1 || i == 2) material.set("alphaMode", Json::string(i == 1 ? "BLEND" : "MASK"));
        look->materials.push(std::move(material));
    }
    Mesh m;
    for (Index i = 0; i < 5; ++i) {
        const Index a = m.addVertex({Real(i), 0, 0}), b = m.addVertex({Real(i + 1), 0, 0}), c = m.addVertex({Real(i), 1, 0});
        m.addTriangle(a, b, c, i);
    }
    m.materials.assign({0, 1, 2, 3, 4});
    m.requireAttribute(attr::kUv, 2);
    std::vector<std::string> lost;
    MeshSaveOptions save;
    save.format = MeshFormat::Fbx;
    save.appearance = look;
    save.warnings = &lost;
    std::vector<uint8_t> bytes;
    CHECK_MSG(saveMesh(m, save, bytes, error), error);
    CHECK_EQ(lost.size(), size_t(1));
    const std::string folder = std::filesystem::current_path().filename().string();
    CHECK(folder.empty() || std::search(bytes.begin(), bytes.end(), folder.begin(), folder.end()) == bytes.end());  // nobody's business

    Mesh back;
    MeshLoadInfo info;
    CHECK_MSG(loadMesh(bytes.data(), bytes.size(), {}, back, info, error), error);
    CHECK(info.warnings.empty());
    for (Index t = 0; t < 5; ++t) {
        const Json& material = info.appearance->materials.items[back.materials[t]];
        const Json* surface = material.find("pbrMetallicRoughness");
        const size_t texture = size_t(surface->find("baseColorTexture")->getNumber("index", -1));
        const size_t image = size_t(info.appearance->textures.items[texture].getNumber("source", -1));
        CHECK(*info.appearance->images[image].bytes == *look->images[t].bytes);
        CHECK(material.getString("alphaMode", "OPAQUE") == (t == 1 ? "BLEND" : t == 2 ? "MASK" : "OPAQUE"));
        CHECK_NEAR(surface->getNumber("metallicFactor", -1), t == 4 ? 0.75 : 1, 0.01);
        CHECK_NEAR(surface->getNumber("roughnessFactor", -1), t == 4 ? 0.25 : 1, 0.01);
    }
}
