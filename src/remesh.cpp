// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/fpmath.h"
#include "optima/simplify.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <tuple>
#include <numeric>
#include <queue>
#include <unordered_map>
#include <vector>

#include "optima/platform.h"
#include "optima/spatial.h"
#include "raster.h"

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

/// Whether two triangles come closer than `gap`, by separating axes in double precision: the two normals, the nine
/// cross products of edges and, for triangles in one plane, the six edge normals within it.
bool trianglesMeet(Vec3 a0, Vec3 a1, Vec3 a2, Vec3 b0, Vec3 b1, Vec3 b2, double gap) {
    using D = std::array<double, 3>;
    auto d = [](Vec3 p) { return D{double(p.x), double(p.y), double(p.z)}; };
    auto sub = [](D p, D q) { return D{p[0] - q[0], p[1] - q[1], p[2] - q[2]}; };
    auto cross = [](D p, D q) { return D{p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0]}; };
    auto dot = [](D p, D q) { return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]; };
    const D A[3] = {d(a0), d(a1), d(a2)}, Bv[3] = {d(b0), d(b1), d(b2)};
    const D ea[3] = {sub(A[1], A[0]), sub(A[2], A[1]), sub(A[0], A[2])}, eb[3] = {sub(Bv[1], Bv[0]), sub(Bv[2], Bv[1]), sub(Bv[0], Bv[2])};
    const D na = cross(ea[0], ea[1]), nb = cross(eb[0], eb[1]);
    auto separates = [&](D axis) {
        const double length = std::sqrt(dot(axis, axis));
        if (!(length > 1e-300)) return false;
        double loA = 1e300, hiA = -1e300, loB = 1e300, hiB = -1e300;
        for (int k = 0; k < 3; ++k) {
            const double pa = dot(A[k], axis) / length, pb = dot(Bv[k], axis) / length;
            loA = std::min(loA, pa), hiA = std::max(hiA, pa), loB = std::min(loB, pb), hiB = std::max(hiB, pb);
        }
        return loA > hiB + gap || loB > hiA + gap;
    };
    if (separates(na) || separates(nb)) return false;
    for (const D& p : ea) {
        for (const D& q : eb) {
            if (separates(cross(p, q))) return false;
        }
    }
    for (int k = 0; k < 3; ++k) {
        if (separates(cross(na, ea[k])) || separates(cross(nb, eb[k]))) return false;
    }
    return true;
}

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
/// plane can be rounded out of the voxels on both sides and leave a hole in the shell. With `like`, the grid is that one.
VoxelShell voxelizeSurface(const Mesh& input, Real h, int pad, Real margin, const VoxelShell* like = nullptr) {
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

    VoxelShell g{nx, ny, nz, h, margin * h, origin, {}};
    if (like) g = {like->nx, like->ny, like->nz, like->h, like->margin, like->origin, {}};
    g.surface.assign(size_t(g.nx) * g.ny * g.nz, 0);
    for (Index t = 0; t < input.triangleCount(); ++t) {
        forEachOverlappedVoxel(
            g, input.positions[input.indices[t * 3]], input.positions[input.indices[t * 3 + 1]],
            input.positions[input.indices[t * 3 + 2]], [&](size_t id) { return g.surface[id] != 0; },
            [&](uint32_t x, uint32_t y, uint32_t z) {
                g.surface[gridIdx(x, y, z, g.nx, g.ny)] = 1;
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

uint64_t edgeKey(Index a, Index b) { return uint64_t(std::min(a, b)) << 32 | std::max(a, b); }
Index nextCorner(Index c) { return c % 3 == 2 ? c - 2 : c + 1; }

/// The voxel at a point, but never one at the rim of the grid. Far from the origin, points can be rounded out of it.
std::array<uint32_t, 3> voxelAt(const VoxelShell& g, Vec3 p) {
    auto cell = [&](Real at, uint32_t n) { return at >= Real(1) ? (at < Real(n - 2) ? uint32_t(at) : n - 2) : 1u; };
    const Vec3 at = (p - g.origin) / g.h;
    return {cell(at.x, g.nx), cell(at.y, g.ny), cell(at.z, g.nz)};
}

/// Parts that enclose nothing and stand alone, such as cloth, leaves and flags: 1 for each of their triangles, or nothing
/// at all. Voxels would give them a front and a back that lie on each other and cut each other. In doubt a part is none:
/// the voxels fill holes and join what is close.
std::vector<uint8_t> findSheets(const Mesh& welded, const VoxelShell& shell, const std::vector<uint8_t>& solid) {
    const Index tCount = welded.triangleCount();
    // Parts hang together through edges. A house whose corners are vertices of the ground is not one part with it.
    std::vector<Index> part(tCount);
    std::iota(part.begin(), part.end(), Index{0});
    auto partOf = [&](Index t) {
        while (part[t] != t) t = part[t] = part[part[t]];
        return t;
    };
    std::unordered_map<uint64_t, Index> firstAt;  // a triangle of each edge
    firstAt.reserve(size_t(tCount) * 2);
    // An edge may have one triangle or two that run along it in opposite directions.
    std::unordered_map<uint64_t, uint8_t> sides;
    sides.reserve(size_t(tCount) * 2);
    for (Index c = 0; c < welded.indices.size(); ++c) {
        const Index a = welded.indices[c], b = welded.indices[nextCorner(c)];
        part[partOf(c / 3)] = partOf(firstAt.emplace(edgeKey(a, b), c / 3).first->second);
        uint8_t& side = sides[edgeKey(a, b)];
        const uint8_t mine = a < b ? 1 : 2;
        side = side & mine ? uint8_t(4) : uint8_t(side | mine);  // 4 and more: something else
    }
    struct Part { double area = 0, touching = 0, sealed = 0; bool open = false, manifold = true; };
    std::vector<Part> parts(tCount);
    auto at = [&](uint32_t x, uint32_t y, uint32_t z) { return gridIdx(x, y, z, shell.nx, shell.ny); };
    auto nextToInside = [&](Vec3 p) {
        const auto [x, y, z] = voxelAt(shell, p);
        for (uint32_t k = z - 1; k <= z + 1; ++k) {
            for (uint32_t j = y - 1; j <= y + 1; ++j) {
                for (uint32_t i = x - 1; i <= x + 1; ++i) if (solid[at(i, j, k)] && !shell.surface[at(i, j, k)]) return true;
            }
        }
        return false;
    };
    // Which part is in each voxel; several parts count as another one for all of them.
    constexpr Index kSeveral = kInvalidIndex - 1;
    std::vector<Index> inVoxel(shell.surface.size(), kInvalidIndex);
    auto forEachVoxel = [&](Index t, const auto& fn) {
        const Index* c = &welded.indices[size_t(t) * 3];
        forEachOverlappedVoxel(shell, welded.positions[c[0]], welded.positions[c[1]], welded.positions[c[2]], [](size_t) { return false; },
                               [&](uint32_t x, uint32_t y, uint32_t z) { fn(inVoxel[at(x, y, z)]); return true; });
    };
    for (Index t = 0; t < tCount; ++t) {
        const Index me = partOf(t);
        forEachVoxel(t, [&](Index& who) { who = who == kInvalidIndex || who == me ? me : kSeveral; });
    }
    std::vector<Vec3> outward(welded.vertexCount());  // at the border, away from the part
    for (Index t = 0; t < tCount; ++t) {
        const Index* c = &welded.indices[size_t(t) * 3];
        const Vec3 p[3] = {welded.positions[c[0]], welded.positions[c[1]], welded.positions[c[2]]};
        const Index me = partOf(t);
        Part& mine = parts[me];
        const double area = double(triangleArea(p[0], p[1], p[2]));
        mine.area += area;
        size_t all = 0, shared = 0;
        forEachVoxel(t, [&](Index who) { ++all; shared += who != me; });
        if (2 * shared > all || nextToInside((p[0] + p[1] + p[2]) * Real(1.0 / 3.0))) mine.touching += area;
        const Vec3 normal = normalize(cross(p[1] - p[0], p[2] - p[0]));
        for (size_t k = 0; k < 3; ++k) {
            const Index a = c[k], b = c[(k + 1) % 3];
            const uint8_t side = sides[edgeKey(a, b)];
            mine.manifold = mine.manifold && side <= 3;
            if (side >= 3) continue;
            mine.open = true;
            const Vec3 out = cross(p[(k + 1) % 3] - p[k], normal);
            outward[a] += out;
            outward[b] += out;
        }
    }
    // Two voxels beyond the border there should be nothing. Where the sealing filled something in, it closed a gap. The
    // direction is that of both ends together, as the teeth of a ragged border point at each other.
    for (Index c = 0; c < welded.indices.size(); ++c) {
        const Index a = welded.indices[c], b = welded.indices[nextCorner(c)];
        if (sides[edgeKey(a, b)] >= 3) continue;
        const Vec3 from = welded.positions[a], edge = welded.positions[b] - from, beyond = normalize(outward[a] + outward[b]) * (Real(2) * shell.h);
        const int steps = std::clamp(int(length(edge) / shell.h), 1, 4096);
        for (int i = 0; i < steps; ++i) {
            const auto [x, y, z] = voxelAt(shell, from + edge * ((Real(i) + Real(0.5)) / Real(steps)) + beyond);
            if (solid[at(x, y, z)]) parts[partOf(c / 3)].sealed += double(length(edge)) / steps;
        }
    }
    // A fifth may touch something: a flag its pole, a cape its shoulders. Below eight by eight voxels, parts are better
    // off in the voxels, which join what is small.
    const double h = double(shell.h);
    std::vector<uint8_t> isSheet(tCount, 0);
    bool any = false;
    for (Index t = 0; t < tCount; ++t) {
        const Part& mine = parts[partOf(t)];
        isSheet[t] = mine.open && mine.manifold && mine.area >= 64 * h * h && mine.touching <= 0.2 * mine.area && mine.sealed <= 2 * h;
        any = any || isSheet[t];
    }
    return any ? isSheet : std::vector<uint8_t>{};
}

/// Closes a sheet with a back of its own, joined along the border. Every edge then has two triangles, and the two
/// sides are `apart` from the sheet each, so that welding does not join them.
void addBack(Mesh& sheet, Real apart) {
    std::unordered_map<uint64_t, int> uses;
    for (Index c = 0; c < sheet.indices.size(); ++c) ++uses[edgeKey(sheet.indices[c], sheet.indices[nextCorner(c)])];
    std::vector<uint8_t> onBorder(sheet.vertexCount(), 0);
    for (Index c = 0; c < sheet.indices.size(); ++c) {
        const Index a = sheet.indices[c], b = sheet.indices[nextCorner(c)];
        if (uses[edgeKey(a, b)] == 1) onBorder[a] = onBorder[b] = 1;
    }
    // An inner edge from border to border would belong to front and back: it gets a vertex in the middle.
    const bool hasMaterials = sheet.materials.size() == sheet.triangleCount();
    std::unordered_map<uint64_t, Index> middle;
    Mesh front;
    front.positions = sheet.positions;
    for (Index t = 0; t < sheet.triangleCount(); ++t) {
        std::vector<Index> outline;  // the corners, and the new vertices between them
        for (size_t k = 0; k < 3; ++k) {
            const Index a = sheet.indices[size_t(t) * 3 + k], b = sheet.indices[size_t(t) * 3 + (k + 1) % 3];
            outline.push_back(a);
            if (!onBorder[a] || !onBorder[b] || uses[edgeKey(a, b)] == 1) continue;
            const auto [at, fresh] = middle.emplace(edgeKey(a, b), front.vertexCount());
            if (fresh) front.addVertex((sheet.positions[a] + sheet.positions[b]) * Real(0.5));
            outline.push_back(at->second);
        }
        // From a new vertex, if there is one, a fan has no triangle on a line.
        size_t from = 0;
        while (from + 1 < outline.size() && outline[from] < sheet.vertexCount()) ++from;
        for (size_t k = 1; k + 1 < outline.size(); ++k) {
            front.indices.insert(front.indices.end(), {outline[from % outline.size()], outline[(from + k) % outline.size()], outline[(from + k + 1) % outline.size()]});
            if (hasMaterials) front.materials.push_back(sheet.materials[t]);
        }
    }
    const Index old = sheet.vertexCount(), count = front.vertexCount(), tCount = front.triangleCount();
    std::vector<Vec3> normal(count);
    for (Index t = 0; t < tCount; ++t) {
        const Index* c = &front.indices[size_t(t) * 3];
        const Vec3 n = cross(front.positions[c[1]] - front.positions[c[0]], front.positions[c[2]] - front.positions[c[0]]);
        for (int k = 0; k < 3; ++k) normal[c[k]] += n;
    }
    std::vector<Index> behind(count);
    for (Index v = 0; v < count; ++v) {
        behind[v] = v;
        if (v < old && onBorder[v]) continue;
        const Vec3 p = front.positions[v], step = normalize(normal[v]) * apart;
        front.positions[v] = p + step;
        behind[v] = front.addVertex(p - step);
    }
    for (Index t = 0; t < tCount; ++t) {
        const Index c[3] = {front.indices[size_t(t) * 3], front.indices[size_t(t) * 3 + 1], front.indices[size_t(t) * 3 + 2]};
        front.indices.insert(front.indices.end(), {behind[c[0]], behind[c[2]], behind[c[1]]});
    }
    const std::vector<Index> materials = front.materials;
    front.materials.insert(front.materials.end(), materials.begin(), materials.end());
    sheet = std::move(front);
}

/// The voxels of a model of which some parts were taken out.
struct Whole {
    const VoxelShell& shell;
    const std::vector<uint8_t>& solid;
};

/// Remeshes. For the rest of a model it returns false, with an empty output, when the missing parts had closed a body.
bool remeshIf(const Mesh& input, Mesh& output, const RemeshSettings& settings, const Whole* whole, RemeshResult& res) {
    const double t0 = platform::nowSeconds();
    res = {};
    output.clear();
    if (input.empty()) return true;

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
    const VoxelShell shell = voxelizeSurface(input, h, pad, kVoxelMargin, whole ? &whole->shell : nullptr);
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

    if (whole) {  // what was inside and touches this surface has to stay inside, but for a few voxels in corners
        size_t lost = 0;
        for (uint32_t z = 1; z + 1 < nz; ++z) {
            for (uint32_t y = 1; y + 1 < ny; ++y) {
                for (uint32_t x = 1; x + 1 < nx; ++x) {
                    const size_t i = gridIdx(x, y, z, nx, ny), row = nx, layer = size_t(nx) * ny;
                    if (solid[i] || !whole->solid[i] || whole->shell.surface[i]) continue;
                    lost += surface[i - 1] || surface[i + 1] || surface[i - row] || surface[i + row] || surface[i - layer] || surface[i + layer];
                }
            }
        }
        if (lost > 64) return false;
    }

    // Far enough for the precision of the coordinates and for the default weld distance.
    const Real reach = std::max({std::fabs(bounds.mn.x), std::fabs(bounds.mn.y), std::fabs(bounds.mn.z),
                                 std::fabs(bounds.mx.x), std::fabs(bounds.mx.y), std::fabs(bounds.mx.z)});
    const Real apart = std::min(Real(0.2) * h, std::max({Real(0.02) * h, Real(1e-6) * reach, Real(4e-6) * diag}));
    auto deviation = [&](Real accuracy) { return Real(settings.maxTriangleCount > 0 ? 0.5 : 0.15) * h * accuracy; };  // shape first, unless a number is asked for

    // Parts that enclose nothing are reduced as they are and get a back of their own. The rest goes on without them.
    if (settings.side == RemeshSide::Outside) {
        Mesh welded;
        welded.positions = input.positions;
        welded.indices = input.indices;
        if (settings.preserveMaterials && input.materials.size() == input.triangleCount()) welded.materials = input.materials;
        weldVertices(welded);
        if (const std::vector<uint8_t> isSheet = findSheets(welded, shell, solid); !isSheet.empty()) {
            auto take = [&](uint8_t which) {
                Mesh m;
                std::vector<Index> number(welded.vertexCount(), kInvalidIndex);
                for (Index t = 0; t < welded.triangleCount(); ++t) {
                    if (isSheet[t] != which) continue;
                    for (size_t k = 0; k < 3; ++k) {
                        const Index v = welded.indices[size_t(t) * 3 + k];
                        if (number[v] == kInvalidIndex) number[v] = m.addVertex(welded.positions[v]);
                        m.indices.push_back(number[v]);
                    }
                    if (!welded.materials.empty()) m.materials.push_back(welded.materials[t]);
                }
                return m;
            };
            const Mesh sheets = take(1), rest = take(0);
            RemeshSettings others = settings;
            if (settings.maxTriangleCount > 0) {  // shared out by area, of which a sheet has twice as much
                const double area = double(rest.surfaceArea());
                others.maxTriangleCount = std::max(4u, uint32_t(double(settings.maxTriangleCount) * area / (area + 2 * double(sheets.surfaceArea()))));
            }
            // A sheet can close a body, as the ground does with a house that has no floor. Then it stays with it.
            const Whole all{shell, solid};
            RemeshResult inner;
            if (remeshIf(rest, output, others, &all, inner)) {
                SimplifySettings ss;
                ss.useTriangleRatio = false;
                ss.useMaxDeviation = settings.geometricalAccuracy > Real(0) || settings.maxTriangleCount == 0;
                ss.maxDeviation = deviation(settings.geometricalAccuracy > Real(0) ? settings.geometricalAccuracy : Real(1));
                ss.deviationMode = DeviationMode::Exact;
                ss.stopCondition = StopCondition::Any;
                ss.useTriangleCount = settings.maxTriangleCount > 0;
                ss.triangleCount = settings.maxTriangleCount > output.triangleCount() + 2 ? (settings.maxTriangleCount - output.triangleCount()) / 2 : 1;
                Mesh reduced;
                simplify(sheets, reduced, ss);
                reduced.corner.clear();
                addBack(reduced, apart / 2);
                computeNormals(reduced);
                if (output.empty()) output = std::move(reduced);
                else output.append(reduced);
                res.trianglesExtracted = inner.trianglesExtracted + sheets.triangleCount();
                res.trianglesAfterReduction = output.triangleCount();
                res.seconds = platform::nowSeconds() - t0;
                return true;
            }
        }
    }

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
        return true;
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
        ss.maxDeviation = deviation(settings.geometricalAccuracy);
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
    return true;
}

}  // namespace

RemeshResult remesh(const Mesh& input, Mesh& output, const RemeshSettings& settings) {
    RemeshResult res;
    remeshIf(input, output, settings, nullptr, res);
    return res;
}

namespace {
/// For each vertex the first one at the same position.
std::vector<Index> firstAtPosition(const Mesh& mesh) {
    std::vector<Index> first(mesh.vertexCount());
    std::unordered_map<Vec3, Index, PositionHash> firstAt;
    firstAt.reserve(first.size());
    for (Index v = 0; v < first.size(); ++v) first[v] = firstAt.emplace(mesh.positions[v], v).first->second;
    return first;
}
/// The part of each triangle, given `place` from firstAtPosition: triangles that share a position are in one part,
/// numbered by a vertex of it.
std::vector<Index> partsOf(const Mesh& mesh, std::vector<Index> part) {
    auto root = [&](Index v) {
        while (part[v] != v) v = part[v] = part[part[v]];
        return v;
    };
    const Index count = mesh.triangleCount();
    for (Index t = 0; t < count; ++t) {
        const Index a = root(mesh.indices[size_t(t) * 3]);
        part[root(mesh.indices[size_t(t) * 3 + 1])] = a;
        part[root(mesh.indices[size_t(t) * 3 + 2])] = root(a);
    }
    std::vector<Index> of(count);
    for (Index t = 0; t < count; ++t) of[t] = root(mesh.indices[size_t(t) * 3]);
    return of;
}
}  // namespace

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
    const std::vector<Index> partOf = partsOf(mesh, firstAtPosition(mesh));

    std::vector<uint8_t> reachable(mesh.vertexCount(), 0);  // per part
    for (Index t = 0; t < tCount; ++t) {
        const Index* v = &local.indices[size_t(t) * 3];
        uint8_t& seen = reachable[partOf[t]];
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
        if (!reachable[partOf[t]]) v[1] = v[2] = v[0];  // marks it for removal below
    }
    const Index removed = mesh.removeDegenerateTriangles();
    if (removed > 0) mesh.compact();
    return degenerate + removed;
}

Index removeHiddenTriangles(Mesh& mesh, const VisibilitySettings& settings) {
    const Index degenerate = mesh.removeDegenerateTriangles();
    if (mesh.empty()) return degenerate;
    const Index count = mesh.triangleCount();
    auto is = [&](const std::vector<uint8_t>& list, Index t) { return t < mesh.materials.size() && mesh.materials[t] < list.size() && list[mesh.materials[t]]; };
    Mesh walls;  // what hides something, from behind only: two-sided triangles are there twice
    std::vector<Index> wallOf;
    walls.positions = mesh.positions;
    for (Index t = 0; t < count; ++t) {
        const Index* v = &mesh.indices[size_t(t) * 3];
        if (is(settings.seeThrough, t)) continue;
        walls.addTriangle(v[0], v[1], v[2]);
        wallOf.push_back(t);
        if (is(settings.twoSided, t)) {
            walls.addTriangle(v[0], v[2], v[1]);
            wallOf.push_back(t);
        }
    }
    MeshQuery query;
    query.build(walls);
    const OcclusionQuery blocked(query);

    const Real step = stepPast(mesh), spacing = mesh.bounds().diagonal() / Real(256);
    const Vec3 middle = mesh.bounds().center();
    const Real radius = mesh.bounds().diagonal() * Real(0.5001);
    const uint32_t rays = std::max<uint32_t>(settings.rays, 1);
    auto corner = [&](Index t, int k) { return mesh.positions[mesh.indices[size_t(t) * 3 + size_t(k)]]; };
    auto pointCount = [&](Index t) { return std::max<uint32_t>(3, uint32_t(length(cross(corner(t, 1) - corner(t, 0), corner(t, 2) - corner(t, 0))) / (2 * spacing * spacing))); };
    // Evenly spread points of triangle `t`, each with its own turn for the directions tried from it.
    auto pointOf = [&](Index t, uint32_t i, double& turn) {
        double u = 0.5 + (i + 1) * 0.7548776662466927, v = 0.5 + (i + 1) * 0.5698402909980532;
        turn = (i + 1) * 0.6180339887498949 + t * 0.4142135623730951;
        u -= std::floor(u);
        v -= std::floor(v);
        turn -= std::floor(turn);
        if (u + v > 1) {
            u = 1 - u;
            v = 1 - v;
        }
        return corner(t, 0) + (corner(t, 1) - corner(t, 0)) * Real(u) + (corner(t, 2) - corner(t, 0)) * Real(v);
    };
    // Whether the way from `p` on a triangle with normal `n` to `to`, outside the model, is free.
    auto reaches = [&](Vec3 p, Vec3 n, Vec3 to) {
        const Vec3 from = p + n * (dot(to - p, n) < Real(0) ? -step : step);
        return !blocked.occluded(from, to - from, 1, true);
    };
    // Where a viewer sees each visible triangle from: there, or near it, its neighbours may be seen too.
    std::vector<uint8_t> visible(count, 0);
    std::vector<Vec3> viewer(count), seenFrom(count);  // where each visible triangle is seen from, and the point seen
    // Whether one of `n` rays from `p` on triangle `t`, turned by `turn`, gets out on either side; where to, in viewer[t].
    auto getsOut = [&](Index t, Vec3 p, double turn, uint32_t n) {
        const Vec3 normal = normalize(triangleNormal(corner(t, 0), corner(t, 1), corner(t, 2))), side = normalize(corner(t, 1) - corner(t, 0)), other = cross(normal, side);
        for (uint32_t j = 0; j < n; ++j) {
            const Real up = Real((j + turn) / n), out = std::sqrt(1 - up * up), angle = Real(j) * Real(2.39996322972865332223) + Real(6.28318530717958647692 * turn);
            const Vec3 along = side * (out * fp::cos(angle)) + other * (out * fp::sin(angle));
            for (Real way : {Real(1), Real(-1)}) {
                const Vec3 to = p + (along + normal * (way * up)) * (4 * radius);
                if (reaches(p, normal * way, to)) return viewer[t] = to, seenFrom[t] = p, true;
            }
        }
        return false;
    };
    auto seen = [&](Index t) {
        for (uint32_t i = 0, points = pointCount(t); i < points; ++i) {
            double turn;
            const Vec3 p = pointOf(t, i, turn);
            if (getsOut(t, p, turn, rays)) return true;
        }
        return false;
    };

    // Triangles that share a position, in order.
    const std::vector<Index> place = firstAtPosition(mesh);
    std::vector<Index> start(place.size() + 1, 0), around(mesh.indices.size());
    for (size_t i = 0; i < mesh.indices.size(); ++i) ++start[place[mesh.indices[i]] + 1];
    for (size_t v = 0; v < place.size(); ++v) start[v + 1] += start[v];
    std::vector<Index> filled(start.begin(), start.end() - 1);
    for (size_t i = 0; i < mesh.indices.size(); ++i) around[filled[place[mesh.indices[i]]]++] = Index(i / 3);
    // From the triangles just found visible to their neighbours, until no more are: seen from the same viewer, or from
    // one a little beside it, so that the way follows a pipe or the edge of a window.
    platform::ThreadPool pool(platform::hardwareThreads());
    // Whether `t` reaches a viewer at `to` or a little beside it, from up to eight of its points; where, in viewer[t].
    auto towards = [&](Index t, Vec3 to) {
        const Vec3 n = normalize(triangleNormal(corner(t, 0), corner(t, 1), corner(t, 2)));
        for (uint32_t i = 0, points = std::min<uint32_t>(pointCount(t), 8); i < points; ++i) {
            double turn;
            const Vec3 p = pointOf(t, i, turn), d = normalize(to - p), x = normalize(cross(std::fabs(d.z) < Real(0.9) ? Vec3{0, 0, 1} : Vec3{1, 0, 0}, d)), y = cross(d, x);
            for (int j = 0; j < 9; ++j) {
                const Real tilt = j == 0 ? Real(0) : j < 5 ? Real(0.02) : Real(0.1), angle = Real(1.5707963267948966) * Real(j) + Real(6.28318530717958647692 * turn);
                const Vec3 at = j == 0 ? to : p + (d + (x * fp::cos(angle) + y * fp::sin(angle)) * tilt) * (4 * radius);
                if (reaches(p, n, at)) return viewer[t] = at, seenFrom[t] = p, true;
            }
        }
        return false;
    };
    auto spread = [&](std::vector<Index> found) {
        while (!found.empty()) {
            std::vector<Index> next;
            for (Index f : found) {
                for (int k = 0; k < 3; ++k) {
                    const Index v = place[mesh.indices[size_t(f) * 3 + size_t(k)]];
                    for (Index i = start[v]; i < start[v + 1]; ++i) if (!visible[around[i]]) next.push_back(around[i]);
                }
            }
            std::sort(next.begin(), next.end());
            next.erase(std::unique(next.begin(), next.end()), next.end());
            std::vector<uint8_t> now(next.size(), 0);
            pool.parallelFor(next.size(), 16, [&](uint64_t begin, uint64_t end) {
                for (uint64_t c = begin; c < end; ++c) {
                    const Index t = next[c];
                    int tried = 0;  // a fan of thousands around one point would take thousands each
                    for (int k = 0; k < 3 && !now[c]; ++k) {
                        const Index v = place[mesh.indices[size_t(t) * 3 + size_t(k)]];
                        for (Index a = start[v]; a < start[v + 1] && !now[c] && tried < 16; ++a) {
                            if (!visible[around[a]]) continue;
                            ++tried;
                            now[c] = towards(t, viewer[around[a]]);
                        }
                    }
                }
            });
            found.clear();
            for (size_t c = 0; c < next.size(); ++c) {
                if (now[c]) {
                    visible[next[c]] = 1;
                    found.push_back(next[c]);
                }
            }
        }
    };

    // First what lines from outside meet, which is quick, then rays from the others, which do not get out mostly.
    const uint64_t lines = std::min<uint64_t>(uint64_t(count) * 1000, 16000000);
    auto line = [&](uint64_t i, Vec3& d) {  // where line `i` starts, and its direction
        double q[4] = {0.8566748838545029, 0.7338918566271260, 0.6287067210378087, 0.5385972572236101};  // evenly spread in 4 dimensions
        for (double& k : q) k = 0.5 + double(i + 1) * k - std::floor(0.5 + double(i + 1) * k);
        const Real z = Real(1 - 2 * q[0]), r = std::sqrt(1 - z * z), f = Real(6.283185307179586 * q[1]);
        d = {r * fp::cos(f), r * fp::sin(f), z};
        const Vec3 x = normalize(cross(std::fabs(z) < Real(0.9) ? Vec3{0, 0, 1} : Vec3{1, 0, 0}, d)), y = cross(d, x);
        const Real w = radius * Real(std::sqrt(q[2])), h = Real(6.283185307179586 * q[3]);
        return middle - d * (2 * radius) + x * (w * fp::cos(h)) + y * (w * fp::sin(h));
    };
    std::vector<Index> met(lines, kInvalidIndex);
    pool.parallelFor(lines, 1024, [&](uint64_t begin, uint64_t end) {
        for (uint64_t i = begin; i < end; ++i) {
            Vec3 d;
            const Vec3 from = line(i, d);
            SurfaceHit hit;
            if (query.raycast(from, d, hit, true)) met[i] = wallOf[hit.triangle];
        }
    });
    std::vector<Index> found;
    for (uint64_t i = 0; i < lines; ++i) {
        if (met[i] != kInvalidIndex && !visible[met[i]]) {
            Vec3 d;
            visible[met[i]] = 1;
            viewer[met[i]] = line(i, d);
            SurfaceHit hit;  // the point the line met, again: kept for each line it would take too much memory
            seenFrom[met[i]] = query.raycast(viewer[met[i]], d, hit, true) ? viewer[met[i]] + d * hit.t : (corner(met[i], 0) + corner(met[i], 1) + corner(met[i], 2)) * Real(1.0 / 3.0);
            found.push_back(met[i]);
        }
    }
    spread(found);
    std::vector<uint8_t> now(count, 0);
    pool.parallelFor(count, 16, [&](uint64_t begin, uint64_t end) {
        for (uint64_t t = begin; t < end; ++t) now[t] = !visible[t] && seen(Index(t));
    });
    found.clear();
    for (Index t = 0; t < count; ++t) {
        if (now[t]) {
            visible[t] = 1;
            found.push_back(t);
        }
    }
    spread(found);
    // What spreading cannot reach, as small things behind a slit or the far faces of one: up to 64 unseen triangles of
    // each part try the viewers of the four nearest visible triangles of other parts that were seen from the side they
    // are on, and what they find spreads; again while that finds more. One try looks at no more than 4,096 of them, so a
    // dense wall seen from its other side is not looked through cell by cell.
    const std::vector<Index> partOf = partsOf(mesh, place);
    const AABB box = mesh.bounds();
    const Real cellSize = std::max(box.diagonal() / Real(64), Real(1e-9));
    auto cellOf = [&](Vec3 p, int d) { return int64_t(std::floor(double((p[d] - box.mn[d]) / cellSize))); };
    auto keyOf = [](int64_t x, int64_t y, int64_t z) { return (x + 1048576) * 4398046511104LL + (y + 1048576) * 2097152 + (z + 1048576); };
    auto middleOf = [&](Index t) { return (corner(t, 0) + corner(t, 1) + corner(t, 2)) * Real(1.0 / 3.0); };
    // Whether `t` sees out through where the way from `q` to its viewer `to` passes: after `to` itself, through where
    // that way leaves the bounding box, where an opening in a face of the box lies, then through points along it, as one
    // of them may lie in an opening further in; where, in viewer[t].
    auto exitOf = [&](Vec3 q, Vec3 to) {  // the share of the way from q to `to` at which it leaves the bounding box
        Real exit = 1;
        for (int d = 0; d < 3; ++d) {
            const Real step = to[d] - q[d];
            if (step != 0) exit = std::min(exit, ((step > 0 ? box.mx[d] : box.mn[d]) - q[d]) / step);
        }
        return exit;
    };
    auto through = [&](Index t, Vec3 q, Vec3 to) {
        const Vec3 n = normalize(triangleNormal(corner(t, 0), corner(t, 1), corner(t, 2)));
        const Real exit = exitOf(q, to);
        for (uint32_t i = 0, points = std::min<uint32_t>(pointCount(t), 8); i < points; ++i) {
            double turn;
            const Vec3 p = pointOf(t, i, turn);
            for (Real f : {Real(0), std::max(exit, Real(0)), Real(0.05), Real(0.1), Real(0.2), Real(0.35), Real(0.5)}) {
                const Vec3 via = q + (to - q) * f, at = f == Real(0) ? to : p + normalize(via - p) * (4 * radius);
                if (length(via - p) > Real(0) && reaches(p, n, at)) return viewer[t] = at, seenFrom[t] = p, true;
            }
        }
        return false;
    };
    for (int round = 0; round < 4; ++round) {
        struct Shown {
            int64_t key;  ///< the cell of its middle
            Index t;
            Vec3 middle, normal;
            bool viewerAbove;  ///< whether its viewer is on the side its normal points to
        };
        std::vector<Shown> cells;
        for (Index t = 0; t < count; ++t) {
            if (!visible[t]) continue;
            const Vec3 m = middleOf(t), n = triangleNormal(corner(t, 0), corner(t, 1), corner(t, 2));
            cells.push_back({keyOf(cellOf(m, 0), cellOf(m, 1), cellOf(m, 2)), t, m, n, dot(viewer[t] - m, n) > 0});
        }
        if (cells.empty()) break;
        std::sort(cells.begin(), cells.end(), [](const Shown& a, const Shown& b) { return a.key != b.key ? a.key < b.key : a.t < b.t; });
        // The openings: where the lines of sight of parts seen from inside pass closest to the model, which is the rim of
        // the hole they are seen through, if they pass within 2% of the diagonal. The 16 cells most of them pass through,
        // of up to 4,096 lines.
        const Real graze = box.diagonal() * Real(0.02);
        std::vector<Index> inside;
        for (Index t = 0; t < count; ++t) {
            if (visible[t] && length(viewer[t] - seenFrom[t]) * exitOf(seenFrom[t], viewer[t]) >= graze) inside.push_back(t);
        }
        const size_t stride = std::max<size_t>(1, (inside.size() + 4095) / 4096), lines = (inside.size() + stride - 1) / stride;
        std::vector<Vec3> rim(lines);
        std::vector<Real> closest(lines, graze);
        pool.parallelFor(lines, 16, [&](uint64_t begin, uint64_t end) {
            for (uint64_t c = begin; c < end; ++c) {
                const Index t = inside[c * stride];
                const Vec3 q = seenFrom[t], out = q + (viewer[t] - q) * exitOf(q, viewer[t]);
                auto away = [&](Real f) {  // how far the point at share f of the way lies from the model, at most `graze`
                    Index tri = kInvalidIndex;
                    Real u = 0, v = 0;
                    const Real d = query.closestPoint(q + (out - q) * f, tri, u, v, graze);
                    return tri == kInvalidIndex ? graze : std::min(d, graze);
                };
                const Real start = graze / std::max(length(out - q), graze);  // past the first stretch from its own surface
                int best = -1;
                Real nearest = graze;
                for (int i = 0; i <= 48; ++i) {  // along the way inside the box
                    const Real d = away(start + (Real(1) - start) * Real(i) / 48);
                    if (d < nearest) nearest = d, best = i;
                }
                if (best < 0) continue;
                Real lo = start + (Real(1) - start) * Real(std::max(best - 1, 0)) / 48, hi = start + (Real(1) - start) * Real(std::min(best + 1, 48)) / 48;
                for (int k = 0; k < 24; ++k) {  // to the closest point, as the distance falls to the rim and rises past it
                    const Real a = lo + (hi - lo) / 3, b = hi - (hi - lo) / 3;
                    const bool left = away(a) <= away(b);
                    (left ? hi : lo) = left ? b : a;
                }
                const Real f = away((lo + hi) / 2) <= nearest ? (lo + hi) / 2 : start + (Real(1) - start) * Real(best) / 48;
                rim[c] = q + (out - q) * f;
                closest[c] = std::min(nearest, away(f));
            }
        });
        // Each part votes once for a cell, so that one large part seen from outside cannot outvote a hole; of cells with
        // as many votes, those passed closest first, as the rim of a hole is grazed narrowly.
        struct Opening {
            std::set<Index> parts;
            Real closest;
            Vec3 at;
        };
        std::map<int64_t, Opening> passing;
        for (size_t c = 0; c < lines; ++c) {
            if (!(closest[c] < graze)) continue;
            Opening& o = passing.try_emplace(keyOf(cellOf(rim[c], 0), cellOf(rim[c], 1), cellOf(rim[c], 2)), Opening{{}, closest[c], rim[c]}).first->second;
            o.parts.insert(partOf[inside[c * stride]]);
            if (closest[c] < o.closest) o.closest = closest[c], o.at = rim[c];
        }
        std::vector<std::tuple<size_t, Real, int64_t>> busiest;  // fewer votes, then farther, then by cell: sorted last
        for (const auto& [key, o] : passing) busiest.push_back({std::numeric_limits<size_t>::max() - o.parts.size(), o.closest, key});
        std::sort(busiest.begin(), busiest.end());
        std::vector<Vec3> openings;
        for (size_t i = 0; i < busiest.size() && i < 16; ++i) openings.push_back(passing[std::get<2>(busiest[i])].at);
        std::vector<Index> tries, rank(place.size(), 0), unseen(place.size(), 0);
        for (Index t = 0; t < count; ++t) unseen[partOf[t]] += !visible[t];
        for (Index t = 0; t < count; ++t) {
            if (!visible[t] && rank[partOf[t]]++ % ((unseen[partOf[t]] + 63) / 64) == 0) tries.push_back(t);
        }
        std::fill(now.begin(), now.end(), 0);
        pool.parallelFor(tries.size(), 16, [&](uint64_t begin, uint64_t end) {
            for (uint64_t c = begin; c < end; ++c) {
                const Index t = tries[c];
                const Vec3 m = middleOf(t);
                const int64_t x = cellOf(m, 0), y = cellOf(m, 1), z = cellOf(m, 2);
                std::vector<std::pair<Real, Index>> near;  // visible triangles of other parts, by distance
                uint32_t looked = 0;
                for (int64_t r = 0; r <= 8 && near.size() < 4 && looked < 4096; ++r) {  // shells, out to an eighth of the model
                    for (int64_t i = x - r; i <= x + r; ++i) {
                        for (int64_t j = y - r; j <= y + r; ++j) {
                            for (int64_t k = z - r; k <= z + r; ++k) {
                                if (std::max({std::llabs(i - x), std::llabs(j - y), std::llabs(k - z)}) != r) continue;
                                const int64_t key = keyOf(i, j, k);
                                auto it = std::lower_bound(cells.begin(), cells.end(), key, [](const Shown& a, int64_t k) { return a.key < k; });
                                for (; it != cells.end() && it->key == key && looked < 4096; ++it) {  // of another part, seen from t's side
                                    looked += partOf[it->t] != partOf[t];
                                    if (partOf[it->t] != partOf[t] && it->viewerAbove == (dot(m - it->middle, it->normal) > 0)) near.push_back({length(it->middle - m), it->t});
                                }
                            }
                        }
                    }
                }
                std::sort(near.begin(), near.end());
                for (size_t k = 0; k < near.size() && k < 4 && !now[t]; ++k) now[t] = through(t, seenFrom[near[k].second], viewer[near[k].second]);
                const Vec3 n = normalize(triangleNormal(corner(t, 0), corner(t, 1), corner(t, 2)));
                for (size_t k = 0; k < openings.size() && !now[t]; ++k) {  // then straight through the openings
                    for (uint32_t i = 0, points = std::min<uint32_t>(pointCount(t), 8); i < points && !now[t]; ++i) {
                        double turn;
                        const Vec3 p = pointOf(t, i, turn);
                        if (length(openings[k] - p) == Real(0)) continue;
                        const Vec3 at = p + normalize(openings[k] - p) * (4 * radius);
                        if (reaches(p, n, at)) now[t] = 1, viewer[t] = at, seenFrom[t] = p;
                    }
                }
            }
        });
        found.clear();
        for (Index t : tries) {
            if (now[t]) {
                visible[t] = 1;
                found.push_back(t);
            }
        }
        if (found.empty()) break;
        spread(found);
    }

    // And the ring around them, for what the rays still missed.
    std::vector<uint8_t> touched(place.size(), 0);
    for (size_t i = 0; i < mesh.indices.size(); ++i) touched[place[mesh.indices[i]]] |= visible[i / 3];
    for (size_t i = 0; i < mesh.indices.size(); ++i) visible[i / 3] |= touched[place[mesh.indices[i]]];
    // Last, the corners of what is left, a little inside: a leaf that crosses a trunk may show only its tip, which no spread
    // point lies on. Its rays are spread evenly, so a quarter or an eighth of the sky that the tip sees always holds some
    // of 16 of them each way. Nothing spreads from these, so what the rest found stays as it is.
    pool.parallelFor(count, 16, [&](uint64_t begin, uint64_t end) {
        for (Index t = Index(begin); t < end; ++t) {
            const Vec3 middleOf = (corner(t, 0) + corner(t, 1) + corner(t, 2)) * Real(1.0 / 3.0);
            for (int k = 0; k < 3 && !visible[t]; ++k) {
                const Vec3 c = corner(t, k), in = middleOf - c;  // at least ten steps in, so that the step out along the normal does not cross a wall the corner touches
                visible[t] = getsOut(t, c + in * std::min(Real(0.5), std::max(Real(1e-2), 10 * step / std::max(length(in), step))), double(k) / 3, std::clamp<uint32_t>(rays / 4, 8, 16));
            }
        }
    });
    for (Index t = 0; t < count; ++t) {
        if (!visible[t]) mesh.indices[size_t(t) * 3 + 1] = mesh.indices[size_t(t) * 3 + 2] = mesh.indices[size_t(t) * 3];  // marks it for removal below
    }
    const Index removed = mesh.removeDegenerateTriangles();
    if (removed > 0) mesh.compact();
    return degenerate + removed;
}

OccluderResult makeOccluder(const Mesh& input, Mesh& output, const OccluderSettings& settings) {
    OccluderResult result;
    output.clear();
    if (input.empty()) return result;
    // Relative to the corner of the bounding box: far from the origin, floats are too coarse for voxels.
    const AABB bounds = input.bounds();
    Mesh local;
    local.indices = input.indices;
    local.positions.reserve(input.vertexCount());
    for (const Vec3& p : input.positions) local.positions.push_back(p - bounds.mn);
    const Real diag = std::max(bounds.diagonal(), Real(1e-6));
    const VoxelShell shell = voxelizeSurface(local, diag / Real(std::max<uint32_t>(settings.resolution, 8)), 2, kVoxelMargin);
    const uint32_t nx = shell.nx, ny = shell.ny, nz = shell.nz;
    const std::vector<uint8_t> outside = floodOutside(shell.surface, nx, ny, nz);
    std::vector<uint8_t> inner(outside.size());  // inside and touching no triangle
    for (size_t i = 0; i < inner.size(); ++i) inner[i] = !outside[i] && !shell.surface[i];
    // Less a layer: voxels whose 26 neighbours are all in, so that no corner of their faces reaches a voxel outside.
    auto shrink = [&](const std::vector<uint8_t>& from) {
        std::vector<uint8_t> to(from.size(), 0);
        for (uint32_t z = 1; z + 1 < nz; ++z) {
            for (uint32_t y = 1; y + 1 < ny; ++y) {
                for (uint32_t x = 1; x + 1 < nx; ++x) {
                    bool all = true;
                    for (uint32_t k = z - 1; k <= z + 1 && all; ++k)
                        for (uint32_t j = y - 1; j <= y + 1 && all; ++j)
                            for (uint32_t i = x - 1; i <= x + 1 && all; ++i) all = from[gridIdx(i, j, k, nx, ny)];
                    to[gridIdx(x, y, z, nx, ny)] = all;
                }
            }
        }
        return to;
    };
    // The faces of a core, corners shared, pointing out.
    auto facesOf = [&](const std::vector<uint8_t>& core) {
    Mesh faces;
    std::unordered_map<size_t, Index> cornerAt;
    auto corner = [&](uint32_t x, uint32_t y, uint32_t z) {
        const auto [at, added] = cornerAt.try_emplace(gridIdx(x, y, z, nx + 1, ny + 1), faces.vertexCount());
        if (added) faces.addVertex(shell.origin + Vec3{Real(x) * shell.h, Real(y) * shell.h, Real(z) * shell.h});
        return at->second;
    };
    for (uint32_t z = 1; z + 1 < nz; ++z) {
        for (uint32_t y = 1; y + 1 < ny; ++y) {
            for (uint32_t x = 1; x + 1 < nx; ++x) {
                if (!core[gridIdx(x, y, z, nx, ny)]) continue;
                for (int axis = 0; axis < 3; ++axis) {
                    for (int side : {0, 1}) {
                        uint32_t n[3] = {x, y, z};
                        n[axis] = side ? n[axis] + 1 : n[axis] - 1;
                        if (core[gridIdx(n[0], n[1], n[2], nx, ny)]) continue;
                        // The square at x[axis] + side, spanned by the two other axes, turned so that it faces away.
                        const int u = (axis + 1) % 3, v = (axis + 2) % 3;
                        Index q[4];
                        for (int k = 0; k < 4; ++k) {
                            uint32_t c[3] = {x, y, z};
                            c[axis] += uint32_t(side);
                            c[u] += uint32_t(k == 1 || k == 2);
                            c[v] += uint32_t(k >= 2);
                            q[k] = corner(c[0], c[1], c[2]);
                        }
                        if (side) {
                            faces.addTriangle(q[0], q[1], q[2]);
                            faces.addTriangle(q[0], q[2], q[3]);
                        } else {
                            faces.addTriangle(q[0], q[2], q[1]);
                            faces.addTriangle(q[0], q[3], q[2]);
                        }
                    }
                }
            }
        }
    }
    return faces;
    };
    std::vector<uint8_t> core = shrink(inner);
    const Mesh first = facesOf(core);
    if (first.empty()) return result;
    // The triangles of the model in each voxel they touch, for the exact test below.
    std::unordered_map<size_t, std::vector<Index>> near;
    for (Index t = 0; t < local.triangleCount(); ++t) {
        forEachOverlappedVoxel(
            shell, local.positions[local.indices[size_t(t) * 3]], local.positions[local.indices[size_t(t) * 3 + 1]], local.positions[local.indices[size_t(t) * 3 + 2]],
            [](size_t) { return false; }, [&](uint32_t x, uint32_t y, uint32_t z) { near[gridIdx(x, y, z, nx, ny)].push_back(t); return true; });
    }
    const double touching = 1e-6 * double(diag);
    // Inside when no triangle reaches a voxel outside or crosses a triangle of the model, closer than `touching` counting
    // as crossing, and each piece has a vertex in a voxel that is wholly inside: a closed piece that crosses no surface
    // and has one point inside is inside.
    auto inside = [&](const Mesh& m) {
        for (Index t = 0; t < m.triangleCount(); ++t) {
            const Vec3 a = m.positions[m.indices[size_t(t) * 3]], b = m.positions[m.indices[size_t(t) * 3 + 1]], c = m.positions[m.indices[size_t(t) * 3 + 2]];
            bool ok = true;
            forEachOverlappedVoxel(shell, a, b, c, [](size_t) { return false; }, [&](uint32_t x, uint32_t y, uint32_t z) {
                const size_t id = gridIdx(x, y, z, nx, ny);
                if (outside[id]) return ok = false;
                if (inner[id]) return true;
                for (Index u : near[id]) {
                    const Index* v = &local.indices[size_t(u) * 3];
                    if (trianglesMeet(a, b, c, local.positions[v[0]], local.positions[v[1]], local.positions[v[2]], touching)) return ok = false;
                }
                return true;
            });
            if (!ok) return false;
        }
        std::vector<Index> piece(m.vertexCount());
        std::iota(piece.begin(), piece.end(), Index(0));
        auto root = [&](Index v) {
            while (piece[v] != v) v = piece[v] = piece[piece[v]];
            return v;
        };
        for (size_t i = 0; i < m.indices.size(); i += 3) {
            piece[root(m.indices[i + 1])] = root(m.indices[i]);
            piece[root(m.indices[i + 2])] = root(m.indices[i]);
        }
        std::vector<uint8_t> anchored(m.vertexCount(), 0);
        for (Index v = 0; v < m.vertexCount(); ++v) {
            const std::array<uint32_t, 3> at = voxelAt(shell, m.positions[v]);
            if (inner[gridIdx(at[0], at[1], at[2], nx, ny)]) anchored[root(v)] = 1;
        }
        for (Index v : m.indices) {
            if (!anchored[root(v)]) return false;
        }
        return true;
    };
    auto reduce = [&](const Mesh& faces, Real budget, bool toGoal = true) {
        SimplifySettings ss;
        ss.useTriangleRatio = false;
        ss.useTriangleCount = toGoal;
        ss.triangleCount = std::max<uint32_t>(settings.triangles, 4);
        ss.useMaxDeviation = budget > 0;
        ss.maxDeviation = budget * shell.h;
        Mesh reduced;
        simplify(faces, reduced, ss);
        return reduced;
    };
    // As it will be stored: far from the origin, adding the corner back rounds by up to a voxel. The check is of that.
    auto stored = [&](Mesh m) {
        for (Vec3& p : m.positions) p = (p + bounds.mn) - bounds.mn;
        return m;
    };
    auto accept = [&](const Mesh& candidate) {
        if (candidate.empty()) return false;
        Mesh m = stored(candidate);
        if (!inside(m)) return false;
        output = std::move(m);
        return true;
    };
    // What loses nothing, if it is within the goal: a box needs 12 triangles, not 256.
    const Mesh exact = reduce(first, Real(1e-4), false);
    bool done = exact.triangleCount() <= settings.triangles && accept(exact);
    // The goal: where it does not fit, a layer less gives room, up to four.
    Mesh faces = first;
    for (int extra = 0; extra < 4 && !faces.empty() && !done; ++extra) {
        done = accept(reduce(faces, -1));
        if (!done) faces = facesOf(core = shrink(core));
    }
    // Then more triangles: as few as stay inside, down to the faces themselves; none if not even those do, after rounding.
    for (const Real budget : {Real(0.9), Real(0.45), Real(0.2)}) {
        if (!done) done = accept(reduce(first, budget));
    }
    if (!done && !accept(first)) return result;
    for (Vec3& p : output.positions) p += bounds.mn;
    // Of the voxels not outside: also for models whose parts are open where they meet, as eyes in their sockets.
    const double volume = double(std::count(outside.begin(), outside.end(), uint8_t(0))) * double(shell.h) * double(shell.h) * double(shell.h);
    result.volumeShare = volume > 0 ? double(Topology::enclosedVolume(output)) / volume : 0;
    return result;
}

}  // namespace optima
