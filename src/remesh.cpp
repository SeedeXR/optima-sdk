// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/fpmath.h"
#include "optima/simplify.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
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

struct PositionHash {
    size_t operator()(const Vec3& p) const noexcept {
        const std::hash<Real> h;  // equal for 0 and -0, as operator== requires
        return (h(p.x) * 73856093u) ^ (h(p.y) * 19349663u) ^ (h(p.z) * 83492791u);
    }
};

constexpr Real kVoxelMargin = Real(0.01);

/// The voxels touched by a surface, in a grid with `pad` free voxels on every side.
struct VoxelShell {
    uint32_t nx = 0, ny = 0, nz = 0;
    Real h = Real(0);
    Real margin = Real(0);  ///< added around every voxel when testing for overlap
    Vec3 origin;
    std::vector<uint8_t> surface;
};

/// Calls `visit(x, y, z)` for the voxels whose box the triangle overlaps (separating-axis test)
/// until it returns false. `skip(id)` leaves out voxels that need no test.
template <class Skip, class Visit>
void forEachOverlappedVoxel(const VoxelShell& g, Vec3 a, Vec3 b, Vec3 c, Skip&& skip, Visit&& visit) {
    AABB tb;
    tb.expand(a);
    tb.expand(b);
    tb.expand(c);
    tb.mn -= Vec3(g.margin);
    tb.mx += Vec3(g.margin);
    const Real invH = Real(1) / g.h;
    const int x0 = std::clamp(int(std::floor((tb.mn.x - g.origin.x) * invH)), 1, int(g.nx) - 2);
    const int y0 = std::clamp(int(std::floor((tb.mn.y - g.origin.y) * invH)), 1, int(g.ny) - 2);
    const int z0 = std::clamp(int(std::floor((tb.mn.z - g.origin.z) * invH)), 1, int(g.nz) - 2);
    const int x1 = std::clamp(int(std::floor((tb.mx.x - g.origin.x) * invH)), 1, int(g.nx) - 2);
    const int y1 = std::clamp(int(std::floor((tb.mx.y - g.origin.y) * invH)), 1, int(g.ny) - 2);
    const int z1 = std::clamp(int(std::floor((tb.mx.z - g.origin.z) * invH)), 1, int(g.nz) - 2);
    for (int z = z0; z <= z1; ++z) {
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                if (skip(gridIdx(uint32_t(x), uint32_t(y), uint32_t(z), g.nx, g.ny))) continue;
                AABB vbox;
                vbox.mn = g.origin + Vec3{Real(x) * g.h, Real(y) * g.h, Real(z) * g.h};
                vbox.mx = vbox.mn + Vec3(g.h);
                vbox.mn -= Vec3(g.margin);
                vbox.mx += Vec3(g.margin);
                if (MeshQuery::triangleOverlapsBox(a, b, c, vbox) && !visit(uint32_t(x), uint32_t(y), uint32_t(z))) return;
            }
        }
    }
}

/// `margin` is a fraction of the voxel size. Without one, a flat face that falls exactly on a voxel
/// plane can be rounded out of the voxels on both sides and leave a hole in the shell.
VoxelShell voxelizeSurface(const Mesh& input, Real h, int pad, Real margin) {
    const AABB bounds = input.bounds();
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

    const uint32_t nx = std::max<uint32_t>(4, uint32_t(std::ceil(extent.x / h)) + uint32_t(2 * pad));
    const uint32_t ny = std::max<uint32_t>(4, uint32_t(std::ceil(extent.y / h)) + uint32_t(2 * pad));
    const uint32_t nz = std::max<uint32_t>(4, uint32_t(std::ceil(extent.z / h)) + uint32_t(2 * pad));
    const Vec3 origin = bounds.mn - Vec3(Real(pad) * h);

    VoxelShell g{nx, ny, nz, h, margin * h, origin, std::vector<uint8_t>(size_t(nx) * ny * nz, 0)};
    for (Index t = 0; t < input.triangleCount(); ++t) {
        forEachOverlappedVoxel(
            g, input.positions[input.indices[t * 3]], input.positions[input.indices[t * 3 + 1]],
            input.positions[input.indices[t * 3 + 2]], [&](size_t id) { return g.surface[id] != 0; },
            [&](uint32_t x, uint32_t y, uint32_t z) {
                g.surface[gridIdx(x, y, z, nx, ny)] = 1;
                return true;
            });
    }
    return g;
}

/// Free voxels that can be reached from the corner (0, 0, 0) through faces.
std::vector<uint8_t> floodOutside(const std::vector<uint8_t>& barrier, uint32_t nx, uint32_t ny, uint32_t nz) {
    std::vector<uint8_t> outside(barrier.size(), 0);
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
    return outside;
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

    const int pad = (settings.holeFilling == HoleFilling::High)     ? 6
                    : (settings.holeFilling == HoleFilling::Medium) ? 5
                    : (settings.holeFilling == HoleFilling::Low)    ? 4
                                                                    : 3;

    // 1. Conservative surface voxelisation.
    const VoxelShell shell = voxelizeSurface(input, h, pad, kVoxelMargin);
    h = shell.h;
    const uint32_t nx = shell.nx, ny = shell.ny, nz = shell.nz;
    const Vec3 origin = shell.origin;
    const std::vector<uint8_t>& surface = shell.surface;
    const size_t totalVoxels = surface.size();
    res.gridSize[0] = nx;
    res.gridSize[1] = ny;
    res.gridSize[2] = nz;
    res.voxelSize = h;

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
    const std::vector<uint8_t> outside = floodOutside(barrier, nx, ny, nz);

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

    // Solid voxels that touch only along an edge or at a corner must not share vertices there, or the
    // edge gets four triangles. Around a grid corner, every group of solid voxels connected through faces
    // gets a vertex of its own, so nothing is filled and no opening closes. A group is a bit mask over
    // the eight voxels around the corner: bit 0 is the one before it on all axes, bits 1, 2, 4 step +x, +y, +z.
    auto groupAt = [&](uint32_t cx, uint32_t cy, uint32_t cz, size_t voxel, uint32_t& around) -> uint32_t {
        uint32_t group = 0;
        around = 0;
        for (uint32_t bit = 0; bit < 8; ++bit) {
            const size_t id = gridIdx(cx - 1 + (bit & 1), cy - 1 + ((bit >> 1) & 1), cz - 1 + (bit >> 2), nx, ny);
            if (solid[id]) around |= 1u << bit;
            if (id == voxel) group = 1u << bit;
        }
        for (uint32_t before = 0; before != group;) {
            before = group;
            group |= ((group & 0x55) << 1) | ((group & 0xAA) >> 1) | ((group & 0x33) << 2) | ((group & 0xCC) >> 2) |
                     ((group & 0x0F) << 4) | ((group & 0xF0) >> 4);
            group &= around;
        }
        return group;
    };
    // One case is left: a pair that touches along an edge and is connected around both of its ends. Only
    // there a voxel is filled, and the edges around it are looked at again.
    const size_t step[3] = {1, nx, size_t(nx) * ny};
    std::vector<size_t> filled;
    auto separateOrFill = [&](size_t at, int axis) {
        const size_t p = step[(axis + 1) % 3], q = step[(axis + 2) % 3];
        if (solid[at] != solid[at + p + q] || solid[at + p] != solid[at + q] || solid[at] == solid[at + p]) return;
        const size_t one = solid[at] ? at : at + p, other = solid[at] ? at + p + q : at + q;
        uint32_t c[3] = {uint32_t(at % nx) + 1, uint32_t((at / nx) % ny) + 1, uint32_t(at / step[2]) + 1};
        for (int end = 0; end < 2; ++end) {
            uint32_t around = 0;
            uint32_t end3[3] = {c[0], c[1], c[2]};
            end3[axis] -= uint32_t(end);
            if (groupAt(end3[0], end3[1], end3[2], one, around) != groupAt(end3[0], end3[1], end3[2], other, around)) return;
        }
        const size_t fill = solid[at] ? at + p : at;
        solid[fill] = 1;
        filled.push_back(fill);
    };
    for (uint32_t z = 1; z + 2 < nz; ++z) {
        for (uint32_t y = 1; y + 2 < ny; ++y) {
            for (uint32_t x = 1; x + 2 < nx; ++x) {
                for (int axis = 0; axis < 3; ++axis) separateOrFill(gridIdx(x, y, z, nx, ny), axis);
            }
        }
    }
    while (!filled.empty()) {
        const size_t v = filled.back();
        filled.pop_back();
        for (int axis = 0; axis < 3; ++axis) {
            const size_t p = step[(axis + 1) % 3], q = step[(axis + 2) % 3];
            // Also the edges that only meet the voxel at one of its corners: the fill may have joined two
            // groups there.
            for (size_t layer : {v - step[axis], v, v + step[axis]}) {
                for (size_t at : {layer, layer - p, layer - q, layer - p - q}) separateOrFill(at, axis);
            }
        }
    }

    // 4. Feature-sensitive dual-grid surface extraction projected onto input BVH.
    MeshQuery query;
    query.build(input);

    Mesh extracted;
    const uint32_t vx = nx + 1, vy = ny + 1;
    std::unordered_map<size_t, Index> cornerVert;
    cornerVert.reserve(totalVoxels / 8 + 64);

    // Far enough for the precision of the coordinates and for the default weld distance.
    const Real reach = std::max({std::fabs(bounds.mn.x), std::fabs(bounds.mn.y), std::fabs(bounds.mn.z),
                                 std::fabs(bounds.mx.x), std::fabs(bounds.mx.y), std::fabs(bounds.mx.z)});
    const Real apart = std::min(Real(0.2) * h, std::max({Real(0.02) * h, Real(1e-6) * reach, Real(4e-6) * diag}));
    size_t owner = 0;  // the solid voxel whose faces are being written
    auto getCorner = [&](uint32_t cx, uint32_t cy, uint32_t cz) -> Index {
        uint32_t around = 0;
        const uint32_t group = groupAt(cx, cy, cz, owner, around);
        size_t key = ((size_t(cz) * vy + size_t(cy)) * vx + size_t(cx)) << 8 | group;
        auto it = cornerVert.find(key);
        if (it != cornerVert.end()) return it->second;

        Vec3 gp = origin + Vec3{Real(cx) * h, Real(cy) * h, Real(cz) * h};
        Index hitTri = kInvalidIndex;
        Real u = 0, v = 0;
        // Every voxel that touches the surface is solid, so a corner lies up to a voxel and its diagonal outside. It goes
        // nearly all the way: the last hundredth keeps corners apart that meet at one point of the surface, as where two
        // blocks touch. Where a hole was closed, nothing is near enough.
        Vec3 pos = gp;
        if (query.closestPoint(gp, hitTri, u, v, h * Real(2)) < h * Real(2) && hitTri != kInvalidIndex) {
            const Index* c = &input.indices[size_t(hitTri) * 3];
            const Vec3 nearest = input.positions[c[0]] * (Real(1) - u - v) + input.positions[c[1]] * u + input.positions[c[2]] * v;
            pos = gp + (nearest - gp) * (Real(1) - Real(0.5) * apart / h);
        }
        if (group != around) {  // a little towards its own side, so that welding does not join the parts again
            Vec3 side;
            for (uint32_t bit = 0; bit < 8; ++bit) {
                if (group >> bit & 1) side += Vec3{bit & 1 ? Real(1) : Real(-1), bit & 2 ? Real(1) : Real(-1), bit & 4 ? Real(1) : Real(-1)};
            }
            pos += normalize(side) * apart;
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
                owner = gridIdx(x, y, z, nx, ny);
                if (!solid[owner]) continue;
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
        // Shape goes first, unless a number of triangles is asked for.
        ss.maxDeviation = Real(settings.maxTriangleCount > 0 ? 0.5 : 0.15) * h * settings.geometricalAccuracy;
        ss.deviationMode = DeviationMode::Exact;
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

Index removeInteriorTriangles(Mesh& mesh, uint32_t resolution) {
    const Index degenerate = mesh.removeDegenerateTriangles();  // they would tie separate parts together
    if (mesh.empty()) return degenerate;
    // Relative to the corner of the bounding box: far from the origin, floats are too coarse for voxels.
    const AABB bounds = mesh.bounds();
    Mesh local;
    local.indices = mesh.indices;
    local.positions.reserve(mesh.vertexCount());
    for (const Vec3& p : mesh.positions) local.positions.push_back(p - bounds.mn);
    const Real diag = std::max(bounds.diagonal(), Real(1e-6));
    const VoxelShell shell = voxelizeSurface(local, diag / Real(std::max<uint32_t>(resolution, 8)), 2, kVoxelMargin);
    const std::vector<uint8_t> outside = floodOutside(shell.surface, shell.nx, shell.ny, shell.nz);

    auto touchesOutside = [&](uint32_t x, uint32_t y, uint32_t z) {
        for (uint32_t k = z - 1; k <= z + 1; ++k)
            for (uint32_t j = y - 1; j <= y + 1; ++j)
                for (uint32_t i = x - 1; i <= x + 1; ++i)
                    if (outside[gridIdx(i, j, k, shell.nx, shell.ny)]) return true;
        return false;
    };
    // Distance cannot tell the bottom of a narrow pit from an enclosed space, so the decision is made
    // for whole parts: triangles that share a position stay together when any of them is reachable.
    // Positions, not indices, because seams and unwelded files repeat vertices.
    const Index tCount = mesh.triangleCount();
    std::vector<Index> part(mesh.vertexCount());
    auto partOf = [&](Index v) {
        while (part[v] != v) v = part[v] = part[part[v]];
        return v;
    };
    std::unordered_map<Vec3, Index, PositionHash> firstAt;
    firstAt.reserve(part.size());
    for (Index v = 0; v < part.size(); ++v) part[v] = firstAt.emplace(mesh.positions[v], v).first->second;
    for (Index t = 0; t < tCount; ++t) {
        const Index a = partOf(mesh.indices[t * 3]);
        part[partOf(mesh.indices[t * 3 + 1])] = a;
        part[partOf(mesh.indices[t * 3 + 2])] = partOf(a);
    }

    std::vector<uint8_t> reachable(part.size(), 0);  // per part, stored at its representative
    for (Index t = 0; t < tCount; ++t) {
        const Index* v = &local.indices[size_t(t) * 3];
        uint8_t& seen = reachable[partOf(v[0])];
        if (seen) continue;
        bool tested = false;
        forEachOverlappedVoxel(
            shell, local.positions[v[0]], local.positions[v[1]], local.positions[v[2]], [](size_t) { return false; },
            [&](uint32_t x, uint32_t y, uint32_t z) {
                tested = true;
                return !(seen = touchesOutside(x, y, z));
            });
        if (!tested) seen = 1;
    }
    for (Index t = 0; t < tCount; ++t) {
        Index* v = &mesh.indices[size_t(t) * 3];
        if (!reachable[partOf(v[0])]) v[1] = v[2] = v[0];  // marks it for removal below
    }
    const Index removed = mesh.removeDegenerateTriangles();
    if (removed > 0) mesh.compact();
    return degenerate + removed;
}

}  // namespace optima
