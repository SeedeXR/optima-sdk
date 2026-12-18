// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
//
// The C interface (include/optima/optima_c.h). No exception crosses it: every function catches and reports.

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <vector>

#include "optima/optima.h"
#include "optima/optima_c.h"

struct optima_mesh {
    optima::Mesh mesh;
    optima::MeshLoadInfo info;
    bool packedNow = false;
    optima::Mesh packed;  ///< vertices split where corners differ, made when asked for
};

namespace {

thread_local std::string lastError;

int fail(const std::string& why) {
    lastError = why;
    return 1;
}

/// Runs `body`, which returns 0 or the result of fail(), and turns exceptions into messages.
template <class Body>
int guarded(Body&& body) {
    lastError.clear();
    try {
        return body();
    } catch (const std::exception& e) {
        return fail(std::string("optima: ") + e.what());
    } catch (...) {
        return fail("optima: unknown error");
    }
}

const optima::Mesh& packedOf(optima_mesh* m) {
    if (!m->packedNow) {
        m->packed = m->mesh;
        if (!m->packed.corner.empty()) optima::splitVertexSeams(m->packed);
        m->packedNow = true;
    }
    return m->packed;
}

}  // namespace

extern "C" {

const char* optima_version(void) {
    static const std::string version = optima::versionString();
    return version.c_str();
}

const char* optima_last_error(void) { return lastError.c_str(); }

void optima_free(void* memory) { std::free(memory); }

optima_mesh* optima_mesh_create(const float* positions, uint32_t vertex_count, const uint32_t* indices, uint32_t index_count) {
    optima_mesh* made = nullptr;
    guarded([&] {
        if ((!positions && vertex_count) || (!indices && index_count) || index_count % 3) return fail("optima_mesh_create: no arrays, or an index count that is not a multiple of 3");
        for (uint32_t i = 0; i < index_count; ++i) {
            if (indices[i] >= vertex_count) return fail("optima_mesh_create: index " + std::to_string(i) + " is out of range");
        }
        auto* m = new optima_mesh;
        m->mesh.positions.resize(vertex_count);
        for (uint32_t v = 0; v < vertex_count; ++v) m->mesh.positions[v] = {positions[v * 3], positions[v * 3 + 1], positions[v * 3 + 2]};
        m->mesh.indices.assign(indices, indices + index_count);
        made = m;
        return 0;
    });
    return made;
}

optima_mesh* optima_mesh_load(const char* path) {
    optima_mesh* made = nullptr;
    guarded([&] {
        auto* m = new optima_mesh;
        std::string error;
        if (!path || !optima::loadMeshFile(path, {}, m->mesh, m->info, error)) {
            delete m;
            return fail(path ? error : "optima_mesh_load: no path");
        }
        made = m;
        return 0;
    });
    return made;
}

void optima_mesh_destroy(optima_mesh* mesh) { delete mesh; }

int optima_mesh_save(const optima_mesh* mesh, const char* path) {
    return guarded([&] {
        if (!mesh || !path) return fail("optima_mesh_save: no mesh or path");
        optima::MeshSaveOptions options;
        options.materials = mesh->info.materials;
        options.appearance = mesh->info.appearance;
        std::string error;
        return optima::saveMeshFile(path, mesh->mesh, options, error) ? 0 : fail(error);
    });
}

int optima_mesh_set_vertex_attribute(optima_mesh* mesh, const char* name, uint32_t dimension, const float* values) {
    return guarded([&] {
        if (!mesh || !name || !*name || !values || dimension < 1 || dimension > 4) return fail("optima_mesh_set_vertex_attribute: no mesh, name or values, or a dimension outside 1 to 4");
        optima::Mesh& m = mesh->mesh;
        m.removeAttribute(name);
        optima::CornerAttribute& a = m.corner[size_t(m.requireAttribute(name, dimension))];
        for (size_t c = 0; c < m.indices.size(); ++c) {
            for (uint32_t k = 0; k < dimension; ++k) a.data[c * dimension + k] = values[size_t(m.indices[c]) * dimension + k];
        }
        mesh->packedNow = false;
        return 0;
    });
}

int optima_mesh_set_materials(optima_mesh* mesh, const uint32_t* materials) {
    return guarded([&] {
        if (!mesh || !materials) return fail("optima_mesh_set_materials: no mesh or materials");
        optima::Mesh& m = mesh->mesh;
        m.materials.assign(materials, materials + m.triangleCount());
        const uint32_t count = m.materials.empty() ? 0 : *std::max_element(m.materials.begin(), m.materials.end()) + 1;
        if (!mesh->info.appearance) {  // names for the files it may be written to
            while (mesh->info.materials.size() < count) mesh->info.materials.push_back("material" + std::to_string(mesh->info.materials.size()));
        }
        mesh->packedNow = false;
        return 0;
    });
}

int optima_mesh_run(optima_mesh* mesh, const char* stages_json, char** report) {
    if (report) *report = nullptr;
    return guarded([&] {
        if (!mesh || !stages_json) return fail("optima_mesh_run: no mesh or stages");
        optima::Json spec;
        std::string error;
        if (!optima::parseJson(stages_json, std::strlen(stages_json), spec, error)) return fail("optima_mesh_run: " + error);
        mesh->packedNow = false;
        const optima::PipelineRunResult result = optima::runPipeline(spec, mesh->mesh, mesh->info);
        if (!result.ok) return fail(result.error);
        if (report) {
            *report = static_cast<char*>(std::malloc(result.reportJson.size() + 1));
            if (!*report) return fail("optima_mesh_run: out of memory");
            std::memcpy(*report, result.reportJson.c_str(), result.reportJson.size() + 1);
        }
        return 0;
    });
}

uint32_t optima_mesh_vertex_count(optima_mesh* mesh) {
    uint32_t n = 0;
    guarded([&] { n = mesh ? packedOf(mesh).vertexCount() : 0; return 0; });
    return n;
}

uint32_t optima_mesh_index_count(optima_mesh* mesh) { return mesh ? uint32_t(mesh->mesh.indices.size()) : 0; }

uint32_t optima_mesh_attribute_dimension(optima_mesh* mesh, const char* name) {
    if (!mesh || !name) return 0;
    const int at = mesh->mesh.findAttribute(name);
    return at < 0 ? 0 : mesh->mesh.corner[size_t(at)].dim;
}

int optima_mesh_get_positions(optima_mesh* mesh, float* positions) {
    return guarded([&] {
        if (!mesh || !positions) return fail("optima_mesh_get_positions: no mesh or array");
        const optima::Mesh& p = packedOf(mesh);
        for (size_t v = 0; v < p.positions.size(); ++v) {
            positions[v * 3] = float(p.positions[v].x);
            positions[v * 3 + 1] = float(p.positions[v].y);
            positions[v * 3 + 2] = float(p.positions[v].z);
        }
        return 0;
    });
}

int optima_mesh_get_indices(optima_mesh* mesh, uint32_t* indices) {
    return guarded([&] {
        if (!mesh || !indices) return fail("optima_mesh_get_indices: no mesh or array");
        const optima::Mesh& p = packedOf(mesh);
        std::copy(p.indices.begin(), p.indices.end(), indices);
        return 0;
    });
}

int optima_mesh_get_vertex_attribute(optima_mesh* mesh, const char* name, float* values) {
    return guarded([&] {
        if (!mesh || !name || !values) return fail("optima_mesh_get_vertex_attribute: no mesh, name or array");
        const optima::Mesh& p = packedOf(mesh);
        const int at = p.findAttribute(name);
        if (at < 0) return fail(std::string("optima_mesh_get_vertex_attribute: the mesh has no ") + name);
        const optima::CornerAttribute& a = p.corner[size_t(at)];
        for (size_t c = 0; c < p.indices.size(); ++c) {
            for (uint32_t k = 0; k < a.dim; ++k) values[size_t(p.indices[c]) * a.dim + k] = float(a.data[c * a.dim + k]);
        }
        return 0;
    });
}

int optima_mesh_get_materials(optima_mesh* mesh, uint32_t* materials) {
    return guarded([&] {
        if (!mesh || !materials) return fail("optima_mesh_get_materials: no mesh or array");
        const optima::Mesh& m = mesh->mesh;
        for (size_t t = 0; t < m.triangleCount(); ++t) materials[t] = t < m.materials.size() ? m.materials[t] : 0;
        return 0;
    });
}

}  // extern "C"
