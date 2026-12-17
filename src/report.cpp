// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/report.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <unordered_map>

#include "optima/fpmath.h"
#include "optima/io.h"
#include "optima/platform.h"
#include "optima/spatial.h"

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

namespace {

/// In double: areas of large and small models leave the range of float.
double areaOf(const Mesh& m, Index t) {
    const Vec3 a = m.positions[m.indices[size_t(t) * 3]], b = m.positions[m.indices[size_t(t) * 3 + 1]], c = m.positions[m.indices[size_t(t) * 3 + 2]];
    const double ux = double(b.x) - a.x, uy = double(b.y) - a.y, uz = double(b.z) - a.z, vx = double(c.x) - a.x, vy = double(c.y) - a.y, vz = double(c.z) - a.z;
    const double x = uy * vz - uz * vy, y = uz * vx - ux * vz, z = ux * vy - uy * vx;
    return 0.5 * std::sqrt(x * x + y * y + z * z);
}

double areaOf(const Mesh& m) {
    double area = 0;
    for (Index t = 0; t < m.triangleCount(); ++t) area += areaOf(m, t);
    return area;
}

/// Calls `fn(triangle, u, v, point)` for a point in every equal share of the area, so that large triangles count as much
/// as many small ones.
template <class Fn>
void forEachPoint(const Mesh& m, double wholeArea, Index samples, const Fn& fn) {
    const double share = wholeArea / double(std::max<Index>(samples, 1));
    double passed = 0, next = share * 0.5;
    for (Index t = 0; t < m.triangleCount(); ++t) {
        const double area = areaOf(m, t), start = next;
        for (; next < passed + area; next += share) {
            // Within one triangle: two steps that never repeat.
            const double k = (next - start) / share + 0.5;
            double u = k * 0.7548776662466927, v = k * 0.5698402909980532;
            u -= std::floor(u);
            v -= std::floor(v);
            if (u + v > 1) { u = 1 - u; v = 1 - v; }
            const Index* c = &m.indices[size_t(t) * 3];
            fn(t, Real(u), Real(v), m.positions[c[0]] * Real(1 - u - v) + m.positions[c[1]] * Real(u) + m.positions[c[2]] * Real(v));
        }
        passed += area;
    }
}

/// Two digits that count, three from 10 on, and never an exponent.
std::string shortNumber(double value) {
    int decimals = 0;
    for (double x = value; x > 0 && x < 10 && decimals < 4; x *= 10) ++decimals;
    if (value >= 10 && value < 99.95) decimals = 1;
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::fixed << std::setprecision(decimals) << value;
    return text.str();
}

}  // namespace

SurfaceChange measureChange(const Mesh& original, const Mesh& result, Index samples) {
    SurfaceChange change;
    const double diag = double(original.bounds().diagonal()), before = areaOf(original), after = areaOf(result);
    if (!(diag > 0) || !(before > 0)) return change;
    change.area = Real(after / before);
    if (!(after > 0)) {
        change.meanDistance = change.maxDistance = Real(1);
        return change;
    }
    const Real everywhere = std::numeric_limits<Real>::infinity();
    auto valueAt = [](const CornerAttribute& a, Index t, Real u, Real v, double* to) {
        for (uint32_t j = 0; j < a.dim; ++j) {
            to[j] = double(a.at(t, 0)[j]) * (1 - double(u) - double(v)) + double(a.at(t, 1)[j]) * double(u) + double(a.at(t, 2)[j]) * double(v);
        }
    };
    auto normalOf = [&](const Mesh& m, Index t, Real u, Real v) {
        const int at = m.findAttribute(attr::kNormal);
        if (at >= 0 && m.corner[size_t(at)].dim == 3) {
            double n[3];
            valueAt(m.corner[size_t(at)], t, u, v, n);
            const Vec3 unit = normalize(Vec3{Real(n[0]), Real(n[1]), Real(n[2])});
            if (dot(unit, unit) > Real(0.5)) return unit;
        }
        const Index* c = &m.indices[size_t(t) * 3];
        return normalize(triangleNormal(m.positions[c[0]], m.positions[c[1]], m.positions[c[2]]));
    };
    auto uvOf = [](const Mesh& m) -> const CornerAttribute* {
        const int at = m.findAttribute(attr::kUv);
        return at >= 0 && m.corner[size_t(at)].dim == 2 ? &m.corner[size_t(at)] : nullptr;
    };
    const CornerAttribute *uvBefore = uvOf(original), *uvAfter = uvOf(result);

    double most = 0, sumAngle = 0;
    std::vector<double> slips;
    auto measure = [&](const Mesh& from, const Mesh& to, double area, const auto& look) {
        MeshQuery query;
        query.build(to);
        double sum = 0;
        size_t count = 0;
        Index hit = kInvalidIndex;
        Real hu = 0, hv = 0;
        forEachPoint(from, area, samples, [&](Index t, Real u, Real v, Vec3 p) {
            const double distance = double(query.closestPoint(p, hit, hu, hv, everywhere));
            if (hit == kInvalidIndex) return;
            ++count;
            sum += distance;
            most = std::max(most, distance);
            look(t, u, v, hit, hu, hv);
        });
        // Tips are small and stick out: points by area miss them.
        const size_t step = from.indices.size() / std::max<Index>(samples, 1) + 1;
        for (size_t c = 0; c < from.indices.size(); c += step) most = std::max(most, double(query.distanceToPoint(from.positions[from.indices[c]])));
        if (count > 0) change.meanDistance = std::max(change.meanDistance, Real(sum / double(count) / diag));
        return count;
    };
    const size_t count = measure(original, result, before, [&](Index t, Real u, Real v, Index hit, Real hu, Real hv) {
        sumAngle += fp::acos(std::clamp(dot(normalOf(original, t, u, v), normalOf(result, hit, hu, hv)), Real(-1), Real(1)));
        if (!uvBefore || !uvAfter) return;
        double was[2], is[2];
        valueAt(*uvBefore, t, u, v, was);
        valueAt(*uvAfter, hit, hu, hv, is);
        const Real *s0 = uvBefore->at(t, 0), *s1 = uvBefore->at(t, 1), *s2 = uvBefore->at(t, 2);
        const double texture = 0.5 * std::fabs((double(s1[0]) - s0[0]) * (double(s2[1]) - s0[1]) - (double(s2[0]) - s0[0]) * (double(s1[1]) - s0[1]));
        if (texture > 0) slips.push_back(std::sqrt(((was[0] - is[0]) * (was[0] - is[0]) + (was[1] - is[1]) * (was[1] - is[1])) * areaOf(original, t) / texture));
    });
    measure(result, original, after, [](Index, Real, Real, Index, Real, Real) {});
    change.maxDistance = Real(most / diag);
    if (count > 0) change.normalAngle = Real(sumAngle / double(count) * 57.29577951308232);
    if (!slips.empty()) {  // beside a seam the nearest point can lie on another island: the median ignores that
        std::nth_element(slips.begin(), slips.begin() + std::ptrdiff_t(slips.size() / 2), slips.end());
        change.textureSlip = Real(slips[slips.size() / 2] / diag);
    }
    return change;
}

std::string describe(const SurfaceChange& change) {
    if (!(change.area > Real(0))) return "nothing is left";
    std::string text = "distance " + shortNumber(double(change.meanDistance) * 100) + "% of the size on average, largest found " +
                       shortNumber(double(change.maxDistance) * 100) + "%; normals " + shortNumber(double(change.normalAngle)) + " degrees";
    if (change.textureSlip >= Real(0)) text += "; texture " + shortNumber(double(change.textureSlip) * 100) + "%";
    return text + "; area " + shortNumber(double(change.area) * 100) + "%";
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
