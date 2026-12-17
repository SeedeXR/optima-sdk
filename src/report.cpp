// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/report.h"

#include <atomic>
#include <unordered_map>

#include "optima/io.h"
#include "optima/platform.h"

namespace optima {

namespace {
std::atomic<int> gDefaultBackend{static_cast<int>(PriorityQueueBackend::Default)};
}  // namespace

PriorityQueueBackend defaultPriorityQueueBackend() {
    return static_cast<PriorityQueueBackend>(gDefaultBackend.load(std::memory_order_relaxed));
}

PriorityQueueBackend setDefaultPriorityQueueBackend(PriorityQueueBackend backend) {
    return static_cast<PriorityQueueBackend>(
        gDefaultBackend.exchange(static_cast<int>(backend), std::memory_order_relaxed));
}

const char* priorityQueueBackendName(PriorityQueueBackend backend) {
    return backend == PriorityQueueBackend::Native ? "native" : optima_pq_implementation();
}

Stats computeStats(const Mesh& mesh) {
    Stats s{};
    s.vertices = mesh.vertexCount();
    s.triangles = mesh.triangleCount();
    s.eulerCharacteristic = Topology::eulerCharacteristic(mesh);
    s.surfaceArea = mesh.surfaceArea();
    s.enclosedVolume = Topology::enclosedVolume(mesh);
    s.bounds = mesh.bounds();
    s.hasNormals = mesh.findAttribute(attr::kNormal) >= 0;
    s.hasUvs = mesh.findAttribute(attr::kUv) >= 0;

    std::unordered_map<uint64_t, uint32_t> edgeCounts;
    edgeCounts.reserve(size_t(s.triangles) * 3 / 2 + 1);
    for (Index t = 0; t < s.triangles; ++t) {
        Index v[3] = {mesh.indices[t * 3], mesh.indices[t * 3 + 1], mesh.indices[t * 3 + 2]};
        for (int k = 0; k < 3; ++k) {
            Index a = v[k], b = v[(k + 1) % 3];
            if (a > b) std::swap(a, b);
            uint64_t key = (uint64_t(a) << 32) | uint64_t(b);
            ++edgeCounts[key];
        }
    }
    for (const auto& kv : edgeCounts) {
        if (kv.second == 1) ++s.boundaryEdges;
        else if (kv.second > 2) ++s.nonManifoldEdges;
    }
    return s;
}

std::string statsJson(const Mesh& mesh, const char* name) {
    Stats s = computeStats(mesh);
    Json root = Json::object();
    root.set("name", Json::string(name ? name : ""));
    root.set("vertices", Json::number_(double(s.vertices)));
    root.set("triangles", Json::number_(double(s.triangles)));
    root.set("eulerCharacteristic", Json::number_(double(s.eulerCharacteristic)));
    root.set("boundaryEdges", Json::number_(double(s.boundaryEdges)));
    root.set("nonManifoldEdges", Json::number_(double(s.nonManifoldEdges)));
    root.set("surfaceArea", Json::number_(double(s.surfaceArea)));
    root.set("enclosedVolume", Json::number_(double(s.enclosedVolume)));
    root.set("hasNormals", Json::boolean_(s.hasNormals));
    root.set("hasUvs", Json::boolean_(s.hasUvs));

    Json bmin = Json::array();
    Json bmax = Json::array();
    if (!s.bounds.empty()) {
        bmin.push(Json::number_(s.bounds.mn.x));
        bmin.push(Json::number_(s.bounds.mn.y));
        bmin.push(Json::number_(s.bounds.mn.z));
        bmax.push(Json::number_(s.bounds.mx.x));
        bmax.push(Json::number_(s.bounds.mx.y));
        bmax.push(Json::number_(s.bounds.mx.z));
    }
    Json bounds = Json::object();
    bounds.set("min", std::move(bmin));
    bounds.set("max", std::move(bmax));
    bounds.set("diagonal", Json::number_(double(s.bounds.diagonal())));
    root.set("bounds", std::move(bounds));
    return root.dump(2);
}

std::string platformJson() {
    auto feat = platform::cpuFeatures();
    auto mem = platform::processMemory();
    Json root = Json::object();
    root.set("os", Json::string(platform::osName()));
    root.set("arch", Json::string(platform::cpuArchName()));
    root.set("hardwareThreads", Json::number_(double(platform::hardwareThreads())));
    root.set("pageSize", Json::number_(double(platform::pageSize())));
    root.set("queueImplementation", Json::string(optima_pq_implementation()));
    root.set("proofId", Json::string(optima_pq_proof_id()));
    root.set("defaultQueueBackend", Json::string(priorityQueueBackendName(defaultPriorityQueueBackend())));

    Json simd = Json::object();
    simd.set("neon", Json::boolean_(feat.neon));
    simd.set("sse2", Json::boolean_(feat.sse2));
    simd.set("ssse3", Json::boolean_(feat.ssse3));
    simd.set("sse41", Json::boolean_(feat.sse41));
    simd.set("avx2", Json::boolean_(feat.avx2));
    simd.set("avx512f", Json::boolean_(feat.avx512f));
    root.set("simd", std::move(simd));

    Json memory = Json::object();
    memory.set("currentBytes", Json::number_(double(mem.currentBytes)));
    memory.set("peakBytes", Json::number_(double(mem.peakBytes)));
    root.set("memory", std::move(memory));
    return root.dump(2);
}

}  // namespace optima
