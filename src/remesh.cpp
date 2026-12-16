// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 optima contributors. Licensed under the MIT license (see LICENSE).
#include "optima/fpmath.h"
#include "optima/simplify.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <queue>
#include <unordered_map>
#include <vector>

#include "optima/platform.h"
#include "optima/spatial.h"

namespace optima {

namespace {

inline size_t gridIdx(uint32_t x, uint32_t y, uint32_t z, uint32_t nx, uint32_t ny) {
    return (size_t(z) * ny + size_t(y)) * nx + size_t(x);
}

void dilateOrErode(const std::vector<uint8_t>& src, std::vector<uint8_t>& dst, uint32_t nx, uint32_t ny,
                   uint32_t nz, bool dilate) {
    dst = src;
    const uint8_t target = dilate ? 1 : 0;
    for (uint32_t z = 1; z + 1 < nz; ++z) {
        for (uint32_t y = 1; y + 1 < ny; ++y) {
            for (uint32_t x = 1; x + 1 < nx; ++x) {
                size_t id = gridIdx(x, y, z, nx, ny);
                if (src[id] == target) continue;
                if (src[gridIdx(x - 1, y, z, nx, ny)] == target ||
                    src[gridIdx(x + 1, y, z, nx, ny)] == target ||
                    src[gridIdx(x, y - 1, z, nx, ny)] == target ||
                    src[gridIdx(x, y + 1, z, nx, ny)] == target ||
                    src[gridIdx(x, y, z - 1, nx, ny)] == target ||
                    src[gridIdx(x, y, z + 1, nx, ny)] == target) {
                    dst[id] = target;
                }
            }
        }
    }
}

}  // namespace

RemeshResult remesh(const Mesh& input, Mesh& output, const RemeshSettings& settings) {
    const double t0 = platform::nowSeconds();
    RemeshResult res{};
    output.clear();
    if (input.empty()) {
        res.seconds = platform::nowSeconds() - t0;
        return res;
    }

    const AABB bounds = input.bounds();
    const Real diag = std::max(bounds.diagonal(), Real(1e-6));

    // Derive voxel size.
    Real h = settings.voxelSize;
    if (h <= Real(0)) {
        if (settings.target == RemeshTarget::MaxDeviation && settings.maxDeviation > Real(0)) {
            Real derivedOnScreen = diag / settings.maxDeviation;
            Real cap = Real(std::max<uint32_t>(settings.maxDerivedOnScreenSize, 16));
            Real effective = std::clamp(derivedOnScreen, Real(8), cap);
            h = diag / effective;
        } else {
            uint32_t oss = std::max<uint32_t>(settings.onScreenSize, 8);
            h = diag / Real(oss);
        }
    }

    // Cap grid memory safely (~16M voxels max) while preserving aspect ratio.
    const Vec3 extent = bounds.size();
    constexpr double kMaxVoxels = 16e6;
    {
        double nxEst = std::ceil(double(extent.x) / double(h)) + 6.0;
        double nyEst = std::ceil(double(extent.y) / double(h)) + 6.0;
        double nzEst = std::ceil(double(extent.z) / double(h)) + 6.0;
        double prod = nxEst * nyEst * nzEst;
        if (prod > kMaxVoxels) {
            h = Real(double(h) * fp::cbrt(prod / kMaxVoxels));
        }
    }

    const int pad = (settings.holeFilling == HoleFilling::High)     ? 6
                    : (settings.holeFilling == HoleFilling::Medium) ? 5
                    : (settings.holeFilling == HoleFilling::Low)    ? 4
                                                                    : 3;

    const uint32_t nx = std::max<uint32_t>(4, uint32_t(std::ceil(extent.x / h)) + uint32_t(2 * pad));
    const uint32_t ny = std::max<uint32_t>(4, uint32_t(std::ceil(extent.y / h)) + uint32_t(2 * pad));
    const uint32_t nz = std::max<uint32_t>(4, uint32_t(std::ceil(extent.z / h)) + uint32_t(2 * pad));
    const Vec3 origin = bounds.mn - Vec3(Real(pad) * h);

    res.gridSize[0] = nx;
    res.gridSize[1] = ny;
    res.gridSize[2] = nz;
    res.voxelSize = h;

    const size_t totalVoxels = size_t(nx) * ny * nz;
    std::vector<uint8_t> surface(totalVoxels, 0);

    // 1. Conservative surface voxelisation using triangle-AABB separating-axis overlap test.
    const Index tCount = input.triangleCount();
    const Real invH = Real(1) / h;
    for (Index t = 0; t < tCount; ++t) {
        const Vec3& a = input.positions[input.indices[t * 3]];
        const Vec3& b = input.positions[input.indices[t * 3 + 1]];
        const Vec3& c = input.positions[input.indices[t * 3 + 2]];
        AABB tb;
        tb.expand(a);
        tb.expand(b);
        tb.expand(c);

        int x0 = std::clamp(int(std::floor((tb.mn.x - origin.x) * invH)), 1, int(nx) - 2);
        int y0 = std::clamp(int(std::floor((tb.mn.y - origin.y) * invH)), 1, int(ny) - 2);
        int z0 = std::clamp(int(std::floor((tb.mn.z - origin.z) * invH)), 1, int(nz) - 2);
        int x1 = std::clamp(int(std::floor((tb.mx.x - origin.x) * invH)), 1, int(nx) - 2);
        int y1 = std::clamp(int(std::floor((tb.mx.y - origin.y) * invH)), 1, int(ny) - 2);
        int z1 = std::clamp(int(std::floor((tb.mx.z - origin.z) * invH)), 1, int(nz) - 2);

        for (int z = z0; z <= z1; ++z) {
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    size_t id = gridIdx(uint32_t(x), uint32_t(y), uint32_t(z), nx, ny);
                    if (surface[id]) continue;
                    AABB vbox;
                    vbox.mn = origin + Vec3{Real(x) * h, Real(y) * h, Real(z) * h};
                    vbox.mx = vbox.mn + Vec3(h);
                    if (MeshQuery::triangleOverlapsBox(a, b, c, vbox)) {
                        surface[id] = 1;
                    }
                }
            }
        }
    }

    // 2. Optional morphological closing to seal cracks/holes before flood-fill.
    const int closeRadius = (settings.holeFilling == HoleFilling::High)     ? 3
                            : (settings.holeFilling == HoleFilling::Medium) ? 2
                            : (settings.holeFilling == HoleFilling::Low)    ? 1
                                                                            : 0;
    std::vector<uint8_t> barrier = surface;
    if (closeRadius > 0) {
        std::vector<uint8_t> tmp(totalVoxels, 0);
        for (int r = 0; r < closeRadius; ++r) {
            dilateOrErode(barrier, tmp, nx, ny, nz, true);
            barrier.swap(tmp);
        }
    }

    // 3. Exterior 6-connected flood-fill from border (0,0,0) to classify outside vs solid.
    std::vector<uint8_t> outside(totalVoxels, 0);
    std::queue<uint32_t> q;
    auto pushIfEmpty = [&](uint32_t x, uint32_t y, uint32_t z) {
        size_t id = gridIdx(x, y, z, nx, ny);
        if (!barrier[id] && !outside[id]) {
            outside[id] = 1;
            q.push(static_cast<uint32_t>(id));
        }
    };
    pushIfEmpty(0, 0, 0);
    while (!q.empty()) {
        size_t id = q.front();
        q.pop();
        uint32_t x = uint32_t(id % nx);
        uint32_t y = uint32_t((id / nx) % ny);
        uint32_t z = uint32_t(id / (size_t(nx) * ny));
        if (x > 0) pushIfEmpty(x - 1, y, z);
        if (x + 1 < nx) pushIfEmpty(x + 1, y, z);
        if (y > 0) pushIfEmpty(x, y - 1, z);
        if (y + 1 < ny) pushIfEmpty(x, y + 1, z);
        if (z > 0) pushIfEmpty(x, y, z - 1);
        if (z + 1 < nz) pushIfEmpty(x, y, z + 1);
    }

    std::vector<uint8_t> solid(totalVoxels, 0);
    for (size_t i = 0; i < totalVoxels; ++i) solid[i] = outside[i] ? 0 : 1;

    if (closeRadius > 0) {
        std::vector<uint8_t> eroded = solid;
        std::vector<uint8_t> tmp(totalVoxels, 0);
        for (int r = 0; r < closeRadius; ++r) {
            dilateOrErode(eroded, tmp, nx, ny, nz, false);
            eroded.swap(tmp);
        }
        size_t sealed = 0;
        for (size_t i = 0; i < totalVoxels; ++i) {
            uint8_t s = (eroded[i] || surface[i]) ? 1 : 0;
            if (s && !surface[i] && eroded[i]) ++sealed;
            solid[i] = s;
        }
        res.sealedVoxels = sealed;
    }

    for (uint32_t z = 0; z < nz; ++z)
        for (uint32_t y = 0; y < ny; ++y)
            for (uint32_t x = 0; x < nx; ++x)
                if (x == 0 || y == 0 || z == 0 || x + 1 == nx || y + 1 == ny || z + 1 == nz)
                    solid[gridIdx(x, y, z, nx, ny)] = 0;

    // Resolve edge-pinch checkerboards so extracted surface has manifold edges.
    for (int iter = 0; iter < 3; ++iter) {
        bool changed = false;
        for (uint32_t z = 1; z + 2 < nz; ++z) {
            for (uint32_t y = 1; y + 2 < ny; ++y) {
                for (uint32_t x = 1; x + 2 < nx; ++x) {
                    uint8_t a = solid[gridIdx(x, y, z, nx, ny)];
                    uint8_t b = solid[gridIdx(x + 1, y, z, nx, ny)];
                    uint8_t c = solid[gridIdx(x, y + 1, z, nx, ny)];
                    uint8_t d = solid[gridIdx(x + 1, y + 1, z, nx, ny)];
                    if ((a && d && !b && !c) || (!a && !d && b && c)) {
                        solid[gridIdx(x + 1, y, z, nx, ny)] = 1;
                        changed = true;
                    }
                    uint8_t e = solid[gridIdx(x, y, z + 1, nx, ny)];
                    uint8_t f = solid[gridIdx(x + 1, y, z + 1, nx, ny)];
                    if ((a && f && !b && !e) || (!a && !f && b && e)) {
                        solid[gridIdx(x + 1, y, z, nx, ny)] = 1;
                        changed = true;
                    }
                    uint8_t g = solid[gridIdx(x, y + 1, z + 1, nx, ny)];
                    if ((a && g && !c && !e) || (!a && !g && c && e)) {
                        solid[gridIdx(x, y + 1, z, nx, ny)] = 1;
                        changed = true;
                    }
                }
            }
        }
        if (!changed) break;
    }

    // 4. Feature-sensitive dual-grid surface extraction projected onto input BVH.
    MeshQuery query;
    query.build(input);

    Mesh extracted;
    const uint32_t vx = nx + 1, vy = ny + 1;
    std::unordered_map<size_t, Index> cornerVert;
    cornerVert.reserve(totalVoxels / 8 + 64);

    auto getCorner = [&](uint32_t cx, uint32_t cy, uint32_t cz) -> Index {
        size_t key = (size_t(cz) * vy + size_t(cy)) * vx + size_t(cx);
        auto it = cornerVert.find(key);
        if (it != cornerVert.end()) return it->second;

        Vec3 gp = origin + Vec3{Real(cx) * h, Real(cy) * h, Real(cz) * h};
        Index hitTri = kInvalidIndex;
        Real u = 0, v = 0;
        Real dist = query.closestPoint(gp, hitTri, u, v, h * Real(1.5));
        Vec3 pos = gp;
        if (hitTri != kInvalidIndex && dist < h * Real(1.5)) {
            const Vec3& p0 = input.positions[input.indices[hitTri * 3]];
            const Vec3& p1 = input.positions[input.indices[hitTri * 3 + 1]];
            const Vec3& p2 = input.positions[input.indices[hitTri * 3 + 2]];
            Vec3 cp = p0 * (Real(1) - u - v) + p1 * u + p2 * v;
            Vec3 delta = cp - gp;
            Real clampR = Real(0.45) * h;
            delta.x = std::clamp(delta.x, -clampR, clampR);
            delta.y = std::clamp(delta.y, -clampR, clampR);
            delta.z = std::clamp(delta.z, -clampR, clampR);
            pos = gp + delta;
        }
        Index vid = extracted.addVertex(pos);
        cornerVert.emplace(key, vid);
        return vid;
    };

    const bool flipSide = (settings.side == RemeshSide::Inside);
    // Takes a braced list because getCorner numbers new vertices: list elements are evaluated from
    // left to right, function arguments in any order (GCC on x86-64 goes right to left).
    auto emitQuad = [&](const Index (&corner)[4]) {
        const auto [i0, i1, i2, i3] = corner;
        if (flipSide) {
            extracted.addTriangle(i0, i2, i1);
            extracted.addTriangle(i0, i3, i2);
        } else {
            extracted.addTriangle(i0, i1, i2);
            extracted.addTriangle(i0, i2, i3);
        }
    };

    for (uint32_t z = 1; z + 1 < nz; ++z) {
        for (uint32_t y = 1; y + 1 < ny; ++y) {
            for (uint32_t x = 1; x + 1 < nx; ++x) {
                if (!solid[gridIdx(x, y, z, nx, ny)]) continue;
                if (!solid[gridIdx(x + 1, y, z, nx, ny)]) {
                    emitQuad({getCorner(x + 1, y, z), getCorner(x + 1, y + 1, z),
                             getCorner(x + 1, y + 1, z + 1), getCorner(x + 1, y, z + 1)});
                }
                if (!solid[gridIdx(x - 1, y, z, nx, ny)]) {
                    emitQuad({getCorner(x, y, z), getCorner(x, y, z + 1),
                             getCorner(x, y + 1, z + 1), getCorner(x, y + 1, z)});
                }
                if (!solid[gridIdx(x, y + 1, z, nx, ny)]) {
                    emitQuad({getCorner(x, y + 1, z), getCorner(x, y + 1, z + 1),
                             getCorner(x + 1, y + 1, z + 1), getCorner(x + 1, y + 1, z)});
                }
                if (!solid[gridIdx(x, y - 1, z, nx, ny)]) {
                    emitQuad({getCorner(x, y, z), getCorner(x + 1, y, z),
                             getCorner(x + 1, y, z + 1), getCorner(x, y, z + 1)});
                }
                if (!solid[gridIdx(x, y, z + 1, nx, ny)]) {
                    emitQuad({getCorner(x, y, z + 1), getCorner(x + 1, y, z + 1),
                             getCorner(x + 1, y + 1, z + 1), getCorner(x, y + 1, z + 1)});
                }
                if (!solid[gridIdx(x, y, z - 1, nx, ny)]) {
                    emitQuad({getCorner(x, y, z), getCorner(x, y + 1, z),
                             getCorner(x + 1, y + 1, z), getCorner(x + 1, y, z)});
                }
            }
        }
    }

    res.trianglesExtracted = extracted.triangleCount();
    if (extracted.empty()) {
        res.seconds = platform::nowSeconds() - t0;
        return res;
    }

    auto assignMaterials = [&](Mesh& m) {
        if (!settings.preserveMaterials || input.materials.size() != input.triangleCount()) return;
        m.materials.resize(m.triangleCount(), 0);
        for (Index t = 0; t < m.triangleCount(); ++t) {
            Vec3 c = (m.positions[m.indices[t * 3]] + m.positions[m.indices[t * 3 + 1]] +
                      m.positions[m.indices[t * 3 + 2]]) *
                     Real(1.0 / 3.0);
            Index hitT = kInvalidIndex;
            Real u = 0, v = 0;
            query.closestPoint(c, hitT, u, v, std::numeric_limits<Real>::infinity());
            if (hitT != kInvalidIndex) m.materials[t] = input.materials[hitT];
        }
    };

    if (settings.geometricalAccuracy > Real(0) || settings.maxTriangleCount > 0) {
        SimplifySettings ss;
        ss.useTriangleRatio = false;
        ss.useTriangleCount = settings.maxTriangleCount > 0;
        ss.triangleCount = settings.maxTriangleCount;
        ss.useMaxDeviation = settings.geometricalAccuracy > Real(0);
        ss.maxDeviation = Real(0.5) * h * settings.geometricalAccuracy;
        ss.deviationMode = DeviationMode::QuadricEstimate;
        ss.stopCondition = StopCondition::Any;
        ss.recomputeNormals = true;
        simplify(extracted, output, ss);
    } else {
        output = std::move(extracted);
        computeNormals(output);
    }

    assignMaterials(output);
    res.trianglesAfterReduction = output.triangleCount();
    res.seconds = platform::nowSeconds() - t0;
    return res;
}

}  // namespace optima
