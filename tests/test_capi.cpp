// optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <thread>
#include <string>
#include <vector>

#include "optima/optima_c.h"
#include "test_util.h"

namespace {
/// A wavy sheet of n x n quads with normals, texture coordinates and two materials, as an engine holds it.
struct Sheet {
    std::vector<float> positions, normals, uvs;
    std::vector<uint32_t> indices, materials;
    explicit Sheet(uint32_t n) {
        for (uint32_t y = 0; y <= n; ++y) {
            for (uint32_t x = 0; x <= n; ++x) {
                const float u = float(x) / float(n), v = float(y) / float(n), h = 0.05f * std::sin(6 * u) * std::cos(5 * v);
                positions.insert(positions.end(), {u, v, h});
                normals.insert(normals.end(), {0, 0, 1});
                uvs.insert(uvs.end(), {u, 1 - v});
            }
        }
        for (uint32_t y = 0; y < n; ++y) {
            for (uint32_t x = 0; x < n; ++x) {
                const uint32_t a = y * (n + 1) + x, b = a + 1, c = a + n + 2, d = a + n + 1;
                indices.insert(indices.end(), {a, b, c, a, c, d});
                materials.insert(materials.end(), {x < n / 2 ? 0u : 1u, x < n / 2 ? 0u : 1u});
            }
        }
    }
};
}  // namespace

OPTIMA_TEST(capi, arrays_in_stages_arrays_out) {
    CHECK(std::strlen(optima_version()) >= 5);
    const Sheet sheet(40);
    optima_mesh* mesh = optima_mesh_create(sheet.positions.data(), uint32_t(sheet.positions.size() / 3), sheet.indices.data(), uint32_t(sheet.indices.size()));
    CHECK(mesh != nullptr);
    CHECK_EQ(optima_mesh_set_vertex_attribute(mesh, "normal", 3, sheet.normals.data(), sheet.normals.size()), 0);
    CHECK_EQ(optima_mesh_set_vertex_attribute(mesh, "uv", 2, sheet.uvs.data(), sheet.uvs.size()), 0);
    CHECK(optima_mesh_set_vertex_attribute(mesh, "uv", 2, sheet.uvs.data(), sheet.uvs.size() - 2) != 0);
    std::vector<uint32_t> huge = sheet.materials;
    huge[7] = 30000000;  // a number that would make as many materials
    CHECK(optima_mesh_set_materials(mesh, huge.data(), huge.size()) != 0);
    huge[7] = 0xffffffffu;  // and the largest, one more than which is 0 in 32 bits
    CHECK(optima_mesh_set_materials(mesh, huge.data(), huge.size()) != 0);
    CHECK_EQ(optima_mesh_set_materials(mesh, sheet.materials.data(), sheet.materials.size()), 0);
    std::vector<float> before(size_t(optima_mesh_vertex_count(mesh)) * 3);  // sized for the mesh as it is now
    CHECK_EQ(optima_mesh_vertex_count(mesh), 41u * 41u);  // nothing differs between corners yet
    CHECK_EQ(optima_mesh_index_count(mesh), uint32_t(sheet.indices.size()));

    char* report = nullptr;
    CHECK_EQ(optima_mesh_run(mesh, R"({"stages": [{"type": "simplify", "triangleRatio": 0.1}]})", &report), 0);
    CHECK(report && std::string(report).find("\"simplify\"") != std::string::npos);
    optima_free(report);

    const uint32_t vertices = optima_mesh_vertex_count(mesh), count = optima_mesh_index_count(mesh);
    CHECK(count / 3 <= 400 && count / 3 >= 250);
    std::vector<float> positions(size_t(vertices) * 3), uvs(size_t(vertices) * 2), normals(size_t(vertices) * 3);
    std::vector<uint32_t> indices(count), materials(count / 3);
    CHECK_EQ(optima_mesh_attribute_dimension(mesh, "uv"), 2u);
    CHECK_EQ(optima_mesh_attribute_dimension(mesh, "color"), 0u);
    CHECK(optima_mesh_get_positions(mesh, before.data(), before.size()) != 0);  // the mesh changed since
    CHECK(std::string(optima_last_error()).find("needed") != std::string::npos);
    // Several threads may read one mesh.
    std::vector<std::thread> readers;
    std::vector<std::vector<float>> seen(4, std::vector<float>(positions.size()));
    for (auto& s : seen) readers.emplace_back([&mesh, &s] { optima_mesh_get_positions(mesh, s.data(), s.size()); });
    for (std::thread& t : readers) t.join();
    CHECK_EQ(optima_mesh_get_positions(mesh, positions.data(), positions.size()), 0);
    for (const auto& s : seen) CHECK(s == positions);
    CHECK_EQ(optima_mesh_get_indices(mesh, indices.data(), indices.size()), 0);
    CHECK_EQ(optima_mesh_get_vertex_attribute(mesh, "uv", uvs.data(), uvs.size()), 0);
    CHECK_EQ(optima_mesh_get_vertex_attribute(mesh, "normal", normals.data(), normals.size()), 0);
    CHECK_EQ(optima_mesh_get_materials(mesh, materials.data(), materials.size()), 0);
    CHECK(optima_mesh_set_vertex_attribute(mesh, "uv", 2, sheet.uvs.data(), sheet.uvs.size()) != 0);  // its vertices are others now
    // Every vertex is used, texture coordinates still follow the positions, and both materials are kept where they were.
    std::vector<uint8_t> used(vertices, 0);
    for (uint32_t i : indices) used[i] = i < vertices;
    int unused = 0, slipped = 0, wrongSide = 0;
    for (uint32_t v = 0; v < vertices; ++v) {
        unused += !used[v];
        slipped += std::fabs(uvs[v * 2] - positions[v * 3]) > 1e-3f || std::fabs(uvs[v * 2 + 1] - (1 - positions[v * 3 + 1])) > 1e-3f;
    }
    for (uint32_t t = 0; t < count / 3; ++t) {
        const float x = (positions[indices[t * 3] * 3] + positions[indices[t * 3 + 1] * 3] + positions[indices[t * 3 + 2] * 3]) / 3;
        wrongSide += (x < 0.5f) != (materials[t] == 0);
    }
    CHECK_EQ(unused, 0);
    CHECK_EQ(slipped, 0);
    CHECK_EQ(wrongSide, 0);

    // A file and back, and what is refused.
    const std::string path = (std::filesystem::temp_directory_path() / "optima_capi_test.glb").string();
    CHECK_EQ(optima_mesh_save(mesh, path.c_str()), 0);
    optima_mesh* back = optima_mesh_load(path.c_str());
    CHECK(back != nullptr);
    CHECK_EQ(optima_mesh_index_count(back), count);
    optima_mesh_destroy(back);
    std::filesystem::remove(path);
    CHECK(optima_mesh_load("/no/such/file.glb") == nullptr);
    CHECK(std::strlen(optima_last_error()) > 0);
    CHECK(optima_mesh_run(mesh, R"({"stages": [{"type": "fly"}]})", nullptr) != 0);
    CHECK(std::string(optima_last_error()).find("fly") != std::string::npos);
    CHECK(optima_mesh_run(mesh, "{not json", nullptr) != 0);
    CHECK(optima_mesh_set_vertex_attribute(mesh, "uv", 0, uvs.data(), 0) != 0);
    const uint32_t bad[3] = {0, 1, 7};
    CHECK(optima_mesh_create(sheet.positions.data(), 3, bad, 3) == nullptr);
    optima_mesh_destroy(mesh);
    optima_mesh_destroy(nullptr);
}
