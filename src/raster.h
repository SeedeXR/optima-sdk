// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <vector>

#include "optima/bake.h"
#include "optima/fpmath.h"
#include "optima/mesh.h"
#include "optima/platform.h"

namespace optima {

/// Distance to move past a surface so that a ray does not meet it again: small next to the model, but not
/// lost in the precision of its coordinates.
inline Real stepPast(const Mesh& mesh) {
    const AABB b = mesh.bounds();
    Real largest = Real(0);
    for (int k = 0; k < 3; ++k) largest = std::max({largest, std::fabs(b.mn[k]), std::fabs(b.mx[k])});
    return std::max(Real(1e-5) * b.diagonal(), Real(4) * std::numeric_limits<Real>::epsilon() * largest);
}

inline Real edgeFn(Vec2 a, Vec2 b, Vec2 p) {
    return (p.x - a.x) * (b.y - a.y) - (p.y - a.y) * (b.x - a.x);
}

struct ProcTriUv {
    Index tri;
    Vec2 uv0, uv1, uv2;
    int minX, maxX, minY, maxY;
};

inline void buildUvRasterList(const Mesh& processed, uint32_t w, uint32_t h, std::vector<ProcTriUv>& out) {
    out.clear();
    int uvIdx = processed.findAttribute(attr::kUv);
    if (uvIdx < 0 || processed.corner[uvIdx].dim < 2) return;
    const auto& uvAttr = processed.corner[uvIdx];
    const Index tCount = processed.triangleCount();
    out.reserve(tCount);

    for (Index t = 0; t < tCount; ++t) {
        const Real* p0 = uvAttr.at(t, 0);
        const Real* p1 = uvAttr.at(t, 1);
        const Real* p2 = uvAttr.at(t, 2);
        Vec2 uv0{p0[0] * Real(w), p0[1] * Real(h)};
        Vec2 uv1{p1[0] * Real(w), p1[1] * Real(h)};
        Vec2 uv2{p2[0] * Real(w), p2[1] * Real(h)};
        Real area2 = edgeFn(uv0, uv1, uv2);
        if (!(std::fabs(area2) > Real(1e-8))) continue;
        int mnX = int(std::clamp(std::floor(std::min({uv0.x, uv1.x, uv2.x})), Real(0), Real(w - 1)));
        int mxX = int(std::clamp(std::ceil(std::max({uv0.x, uv1.x, uv2.x})), Real(0), Real(w - 1)));
        int mnY = int(std::clamp(std::floor(std::min({uv0.y, uv1.y, uv2.y})), Real(0), Real(h - 1)));
        int mxY = int(std::clamp(std::ceil(std::max({uv0.y, uv1.y, uv2.y})), Real(0), Real(h - 1)));
        out.push_back({t, uv0, uv1, uv2, mnX, mxX, mnY, mxY});
    }
}

inline bool pointInTriUv(Vec2 p, Vec2 uv0, Vec2 uv1, Vec2 uv2, Real& u, Real& v) {
    Real area = edgeFn(uv0, uv1, uv2);
    if (std::fabs(area) <= Real(1e-10)) return false;
    Real w0 = edgeFn(uv1, uv2, p) / area;
    Real w1 = edgeFn(uv2, uv0, p) / area;
    Real w2 = Real(1) - w0 - w1;
    constexpr Real kEps = Real(-1e-4);
    if (w0 >= kEps && w1 >= kEps && w2 >= kEps) {
        u = std::clamp(w1, Real(0), Real(1));
        v = std::clamp(w2, Real(0), Real(1) - u);
        return true;
    }
    return false;
}

/// Calls `fn(x, y, triangle, u, v)` for every texel whose centre lies in a triangle of the atlas of
/// `mesh`. Bands of rows run in parallel, so `fn` may write to its own texel only.
template <class Fn>
void forEachAtlasTexel(const Mesh& mesh, uint32_t width, uint32_t height, Fn&& fn) {
    std::vector<ProcTriUv> tris;
    buildUvRasterList(mesh, width, height, tris);
    const uint32_t bandH = 16, numBands = (height + bandH - 1) / bandH;
    std::vector<std::vector<size_t>> bands(numBands);
    for (size_t i = 0; i < tris.size(); ++i) {
        for (uint32_t b = uint32_t(tris[i].minY) / bandH; b <= uint32_t(tris[i].maxY) / bandH && b < numBands; ++b) {
            bands[b].push_back(i);
        }
    }
    platform::ThreadPool pool(platform::hardwareThreads());
    pool.parallelRegions(numBands, [&](uint32_t b) {
        for (size_t ti : bands[b]) {
            const ProcTriUv& pt = tris[ti];
            const int y0 = std::max(pt.minY, int(b * bandH)), y1 = std::min({pt.maxY, int(b * bandH + bandH) - 1, int(height) - 1});
            for (int y = y0; y <= y1; ++y) {
                for (int x = pt.minX; x <= pt.maxX; ++x) {
                    Real u = 0, v = 0;
                    if (pointInTriUv({Real(x) + Real(0.5), Real(y) + Real(0.5)}, pt.uv0, pt.uv1, pt.uv2, u, v)) {
                        fn(uint32_t(x), uint32_t(y), pt.tri, u, v);
                    }
                }
            }
        }
    });
}

/// The triangle of `processed` that each mapped texel belongs to. Of parts stacked on one texel that is the one that was
/// mapped, the first of equals.
std::vector<Index> texelOwners(const Mesh& source, const Mesh& processed, const MappingImage& mapping);

/// Directions of +U at the corners of the triangles for which `uvOf(triangle, coordinates)` is true. Viewers blend
/// those of the triangles around a vertex, weighted by angle; the same has to happen here, or the edges of a coarse model
/// show. Zero where there are none.
template <class Fn>
std::vector<Vec3> smoothTangents(const Mesh& mesh, const Fn& uvOf) {
    const int normals = mesh.findAttribute(attr::kNormal);
    if (normals < 0 || mesh.corner[size_t(normals)].dim != 3) return {};
    std::vector<Vec3> tangents(mesh.indices.size());
    std::map<std::array<Real, 9>, Vec3> sums;  // by position, normal, coordinates and side: what makes a vertex
    std::vector<const Vec3*> sumOf(mesh.indices.size(), nullptr);
    for (Index t = 0; t < mesh.triangleCount(); ++t) {
        Vec3 p[3], along, down;
        Vec2 q[3];
        if (!uvOf(t, q)) continue;
        for (size_t k = 0; k < 3; ++k) p[k] = mesh.positions[mesh.indices[size_t(t) * 3 + k]];
        if (!triangleTangentFrame(p[0], p[1], p[2], q[0], q[1], q[2], along, down)) continue;
        const Real side = dot(cross(along, down), triangleNormal(p[0], p[1], p[2])) < Real(0) ? Real(-1) : Real(1);
        for (size_t k = 0; k < 3; ++k) {
            const Real* given = mesh.corner[size_t(normals)].at(t, uint32_t(k));
            const std::array<Real, 9> key{p[k].x, p[k].y, p[k].z, given[0], given[1], given[2], q[k].x, q[k].y, side};
            if (!std::all_of(key.begin(), key.end(), [](Real v) { return std::isfinite(v); })) continue;
            const Vec3 n{given[0], given[1], given[2]}, a = normalize(p[(k + 1) % 3] - p[k]), b = normalize(p[(k + 2) % 3] - p[k]);
            Vec3& sum = sums[key];
            sum += normalize(along - n * dot(n, along)) * fp::acos(std::clamp(dot(a, b), Real(-1), Real(1)));
            sumOf[size_t(t) * 3 + k] = &sum;
        }
    }
    for (size_t i = 0; i < tangents.size(); ++i) if (sumOf[i]) tangents[i] = normalize(*sumOf[i]);
    return tangents;
}

}  // namespace optima
