// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/fpmath.h"
#include "optima/mesh.h"
#include "optima/spatial.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <queue>
#include <unordered_map>
#include <unordered_set>

namespace optima {

// ---------------------------------------------------------------- Mesh

int Mesh::findAttribute(const char* name) const {
    if (!name) return -1;
    for (size_t i = 0; i < corner.size(); ++i) {
        if (corner[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

int Mesh::requireAttribute(const char* name, uint32_t dim) {
    int idx = findAttribute(name);
    if (idx >= 0) {
        if (corner[idx].dim != dim) {
            corner[idx].dim = dim;
            corner[idx].data.assign(size_t(triangleCount()) * 3 * dim, Real(0));
        } else if (corner[idx].data.size() != size_t(triangleCount()) * 3 * dim) {
            corner[idx].resizeFor(triangleCount());
        }
        return idx;
    }
    CornerAttribute attr;
    attr.name = name ? name : "";
    attr.dim = dim;
    attr.resizeFor(triangleCount());
    corner.push_back(std::move(attr));
    return static_cast<int>(corner.size() - 1);
}

void Mesh::removeAttribute(const char* name) {
    int idx = findAttribute(name);
    if (idx >= 0) corner.erase(corner.begin() + idx);
}

Index Mesh::addTriangle(Index a, Index b, Index c, Index material) {
    const Index t = triangleCount();
    indices.push_back(a);
    indices.push_back(b);
    indices.push_back(c);
    if (!materials.empty() || material != 0) {
        if (materials.size() < t) materials.resize(t, 0);
        materials.push_back(material);
    }
    for (auto& attr : corner) {
        attr.data.resize(size_t(t + 1) * 3 * attr.dim, Real(0));
    }
    return t;
}

void Mesh::reserve(Index vertices, Index triangles) {
    positions.reserve(vertices);
    indices.reserve(size_t(triangles) * 3);
    if (!materials.empty()) materials.reserve(triangles);
    for (auto& attr : corner) attr.data.reserve(size_t(triangles) * 3 * attr.dim);
}

void Mesh::clear() {
    positions.clear();
    indices.clear();
    materials.clear();
    corner.clear();
}

bool Mesh::append(const Mesh& other) {
    if (other.empty() && other.positions.empty()) return true;
    const Index vBase = vertexCount();
    const Index tBase = triangleCount();
    const Index oTris = other.triangleCount();

    positions.insert(positions.end(), other.positions.begin(), other.positions.end());
    indices.reserve(indices.size() + other.indices.size());
    for (Index idx : other.indices) indices.push_back(idx + vBase);

    if (!materials.empty() || !other.materials.empty()) {
        if (materials.size() < tBase) materials.resize(tBase, 0);
        if (other.materials.size() == oTris) {
            materials.insert(materials.end(), other.materials.begin(), other.materials.end());
        } else {
            materials.resize(size_t(tBase) + oTris, 0);
        }
    }

    // Ensure every attribute in `other` exists here (incompatible dim fails).
    for (const auto& oa : other.corner) {
        int idx = findAttribute(oa.name.c_str());
        if (idx >= 0 && corner[idx].dim != oa.dim) return false;
    }
    const Index totalTris = tBase + oTris;
    for (auto& a : corner) {
        a.data.resize(size_t(totalTris) * 3 * a.dim, Real(0));
    }
    for (const auto& oa : other.corner) {
        int idx = findAttribute(oa.name.c_str());
        if (idx < 0) {
            CornerAttribute na;
            na.name = oa.name;
            na.dim = oa.dim;
            na.data.assign(size_t(totalTris) * 3 * oa.dim, Real(0));
            corner.push_back(std::move(na));
            idx = static_cast<int>(corner.size() - 1);
        }
        const size_t copyFloats = std::min(oa.data.size(), size_t(oTris) * 3 * oa.dim);
        if (copyFloats > 0) {
            std::memcpy(corner[idx].data.data() + size_t(tBase) * 3 * oa.dim, oa.data.data(),
                        copyFloats * sizeof(Real));
        }
    }
    return true;
}

Index Mesh::removeDegenerateTriangles() {
    const Index vCount = vertexCount();
    const Index tCount = triangleCount();
    Index writeT = 0;
    const bool hasMat = materials.size() == tCount;

    for (Index t = 0; t < tCount; ++t) {
        Index a = indices[t * 3];
        Index b = indices[t * 3 + 1];
        Index c = indices[t * 3 + 2];
        if (a >= vCount || b >= vCount || c >= vCount || a == b || b == c || c == a) continue;
        if (writeT != t) {
            indices[writeT * 3] = a;
            indices[writeT * 3 + 1] = b;
            indices[writeT * 3 + 2] = c;
            if (hasMat) materials[writeT] = materials[t];
            for (auto& attr : corner) {
                const size_t stride = size_t(3) * attr.dim;
                if (attr.data.size() >= size_t(t + 1) * stride) {
                    std::memcpy(attr.data.data() + size_t(writeT) * stride,
                                attr.data.data() + size_t(t) * stride, stride * sizeof(Real));
                }
            }
        }
        ++writeT;
    }

    const Index removed = tCount - writeT;
    indices.resize(size_t(writeT) * 3);
    if (hasMat) materials.resize(writeT);
    for (auto& attr : corner) attr.resizeFor(writeT);
    return removed;
}

Index Mesh::compact() {
    const Index vCount = vertexCount();
    std::vector<Index> remap(vCount, kInvalidIndex);
    std::vector<Vec3> newPos;
    newPos.reserve(vCount);

    for (Index& idx : indices) {
        if (idx >= vCount) continue;
        if (remap[idx] == kInvalidIndex) {
            remap[idx] = static_cast<Index>(newPos.size());
            newPos.push_back(positions[idx]);
        }
        idx = remap[idx];
    }
    positions = std::move(newPos);
    return vertexCount();
}

void Mesh::flipOrientation() {
    const Index tCount = triangleCount();
    for (Index t = 0; t < tCount; ++t) {
        std::swap(indices[t * 3 + 1], indices[t * 3 + 2]);
        for (auto& attr : corner) {
            const uint32_t d = attr.dim;
            if (attr.data.size() < size_t(t + 1) * 3 * d) continue;
            Real* p1 = attr.at(t, 1);
            Real* p2 = attr.at(t, 2);
            for (uint32_t j = 0; j < d; ++j) std::swap(p1[j], p2[j]);
        }
    }
    int nIdx = findAttribute(attr::kNormal);
    if (nIdx >= 0 && corner[nIdx].dim == 3) {
        for (Real& v : corner[nIdx].data) v = -v;
    }
}

AABB Mesh::bounds() const {
    AABB b;
    for (const Vec3& p : positions) b.expand(p);
    return b;
}

Real Mesh::surfaceArea() const {
    double area = 0.0;
    const Index tCount = triangleCount();
    for (Index t = 0; t < tCount; ++t) {
        Index a = indices[t * 3], b = indices[t * 3 + 1], c = indices[t * 3 + 2];
        if (a < positions.size() && b < positions.size() && c < positions.size()) {
            area += double(triangleArea(positions[a], positions[b], positions[c]));
        }
    }
    return Real(area);
}

void Mesh::ensureMaterials() {
    if (materials.size() != triangleCount()) materials.resize(triangleCount(), 0);
}

// ---------------------------------------------------------------- Topology

namespace {
inline uint64_t packDirected(Index a, Index b) { return (uint64_t(a) << 32) | uint64_t(b); }
inline uint64_t packUndirected(Index a, Index b) {
    if (a > b) std::swap(a, b);
    return (uint64_t(a) << 32) | uint64_t(b);
}
}  // namespace

void Topology::build(const Mesh& mesh) {
    const Index tCount = mesh.triangleCount();
    const Index hCount = tCount * 3;
    opposite.assign(hCount, kNone);
    vertexEdge.assign(mesh.vertexCount(), kNone);

    // Map directed edge (u -> v) to the first half-edge with that orientation;
    // mark duplicates as kNone so non-manifold edges don't form invalid pairings.
    std::unordered_map<uint64_t, Index> directed;
    directed.reserve(size_t(hCount) * 2);

    for (Index h = 0; h < hCount; ++h) {
        Index u = mesh.indices[prev(h)];
        Index v = mesh.indices[h];
        if (u < vertexEdge.size() && vertexEdge[u] == kNone) vertexEdge[u] = h;
        uint64_t key = packDirected(u, v);
        auto [it, inserted] = directed.emplace(key, h);
        if (!inserted) it->second = kNone;
    }

    for (Index h = 0; h < hCount; ++h) {
        Index u = mesh.indices[prev(h)];
        Index v = mesh.indices[h];
        auto it = directed.find(packDirected(v, u));
        if (it != directed.end() && it->second != kNone) {
            auto self = directed.find(packDirected(u, v));
            if (self != directed.end() && self->second == h) {
                opposite[h] = it->second;
            }
        }
    }
}

bool Topology::isManifold(const Mesh& mesh) const {
    const Index tCount = mesh.triangleCount();
    std::unordered_map<uint64_t, uint32_t> counts;
    counts.reserve(size_t(tCount) * 3 / 2 + 1);
    for (Index t = 0; t < tCount; ++t) {
        Index v[3] = {mesh.indices[t * 3], mesh.indices[t * 3 + 1], mesh.indices[t * 3 + 2]};
        for (int k = 0; k < 3; ++k) {
            uint64_t key = packUndirected(v[k], v[(k + 1) % 3]);
            if (++counts[key] > 2) return false;
        }
    }
    return true;
}

size_t Topology::boundaryEdgeCount(const Mesh& mesh) {
    const Index tCount = mesh.triangleCount();
    std::unordered_map<uint64_t, uint32_t> counts;
    counts.reserve(size_t(tCount) * 3 / 2 + 1);
    for (Index t = 0; t < tCount; ++t) {
        Index v[3] = {mesh.indices[t * 3], mesh.indices[t * 3 + 1], mesh.indices[t * 3 + 2]};
        for (int k = 0; k < 3; ++k) {
            ++counts[packUndirected(v[k], v[(k + 1) % 3])];
        }
    }
    size_t b = 0;
    for (const auto& kv : counts) {
        if (kv.second == 1) ++b;
    }
    return b;
}

long long Topology::eulerCharacteristic(const Mesh& mesh) {
    const Index tCount = mesh.triangleCount();
    std::unordered_set<Index> usedVerts;
    usedVerts.reserve(mesh.vertexCount());
    std::unordered_set<uint64_t> edges;
    edges.reserve(size_t(tCount) * 3 / 2 + 1);
    for (Index t = 0; t < tCount; ++t) {
        Index v[3] = {mesh.indices[t * 3], mesh.indices[t * 3 + 1], mesh.indices[t * 3 + 2]};
        for (int k = 0; k < 3; ++k) {
            usedVerts.insert(v[k]);
            edges.insert(packUndirected(v[k], v[(k + 1) % 3]));
        }
    }
    return static_cast<long long>(usedVerts.size()) - static_cast<long long>(edges.size()) +
           static_cast<long long>(tCount);
}

Real Topology::enclosedVolume(const Mesh& mesh) {
    if (mesh.empty() || boundaryEdgeCount(mesh) != 0) return Real(0);
    double vol6 = 0.0;
    const Index tCount = mesh.triangleCount();
    for (Index t = 0; t < tCount; ++t) {
        Index a = mesh.indices[t * 3], b = mesh.indices[t * 3 + 1], c = mesh.indices[t * 3 + 2];
        if (a >= mesh.positions.size() || b >= mesh.positions.size() || c >= mesh.positions.size()) continue;
        const Vec3& p0 = mesh.positions[a];
        const Vec3& p1 = mesh.positions[b];
        const Vec3& p2 = mesh.positions[c];
        double cx = double(p1.y) * p2.z - double(p1.z) * p2.y;
        double cy = double(p1.z) * p2.x - double(p1.x) * p2.z;
        double cz = double(p1.x) * p2.y - double(p1.y) * p2.x;
        vol6 += double(p0.x) * cx + double(p0.y) * cy + double(p0.z) * cz;
    }
    return Real(vol6 / 6.0);
}

// ---------------------------------------------------------------- repair

namespace {

struct CellKey {
    int64_t x, y, z;
    bool operator==(const CellKey& o) const { return x == o.x && y == o.y && z == o.z; }
};

struct CellHash {
    size_t operator()(const CellKey& k) const noexcept {
        uint64_t h = static_cast<uint64_t>(k.x) * 73856093ULL ^
                     static_cast<uint64_t>(k.y) * 19349663ULL ^
                     static_cast<uint64_t>(k.z) * 83492791ULL;
        h ^= h >> 33;
        h *= 0xff51afd7ed558ccdULL;
        return static_cast<size_t>(h ^ (h >> 33));
    }
};

}  // namespace

Index weldVertices(Mesh& mesh, const WeldSettings& settings) {
    const Index vCount = mesh.vertexCount();
    if (vCount == 0) return 0;

    Real eps = settings.distance;
    if (eps <= Real(0)) {
        Real diag = mesh.bounds().diagonal();
        eps = diag > Real(0) ? Real(1e-6) * diag : Real(1e-6);
    }
    const double eps2 = double(eps) * double(eps);
    const double invCell = 1.0 / double(eps);
    // Saturates: with a tiny explicit distance, a far-away point can lie beyond the 64-bit range.
    auto cellOf = [&](Real v) {
        return static_cast<int64_t>(std::min(std::max(std::floor(double(v) * invCell), -4e18), 4e18));
    };

    // Optional per-vertex material tag (kInvalidIndex if shared across multiple materials).
    std::vector<Index> vertMat;
    if (settings.onlyWithinMaterial && mesh.materials.size() == mesh.triangleCount()) {
        vertMat.assign(vCount, kInvalidIndex);
        constexpr Index kMixed = kInvalidIndex - 1;
        for (Index t = 0; t < mesh.triangleCount(); ++t) {
            Index m = mesh.materials[t];
            for (int k = 0; k < 3; ++k) {
                Index v = mesh.indices[t * 3 + k];
                if (v >= vCount) continue;
                if (vertMat[v] == kInvalidIndex) vertMat[v] = m;
                else if (vertMat[v] != m) vertMat[v] = kMixed;
            }
        }
    }

    std::unordered_map<CellKey, std::vector<Index>, CellHash> grid;
    grid.reserve(vCount);
    std::vector<Index> remap(vCount);
    std::vector<Vec3> reps;
    std::vector<Index> repMat;
    reps.reserve(vCount);

    Index merged = 0;
    for (Index i = 0; i < vCount; ++i) {
        const Vec3 p = mesh.positions[i];
        const int64_t cx = cellOf(p.x);
        const int64_t cy = cellOf(p.y);
        const int64_t cz = cellOf(p.z);

        Index found = kInvalidIndex;
        for (int dz = -1; dz <= 1 && found == kInvalidIndex; ++dz) {
            for (int dy = -1; dy <= 1 && found == kInvalidIndex; ++dy) {
                for (int dx = -1; dx <= 1 && found == kInvalidIndex; ++dx) {
                    auto it = grid.find(CellKey{cx + dx, cy + dy, cz + dz});
                    if (it == grid.end()) continue;
                    for (Index rep : it->second) {
                        if (!vertMat.empty() && repMat[rep] != vertMat[i]) continue;
                        Vec3 d = p - reps[rep];
                        double d2 = double(d.x) * d.x + double(d.y) * d.y + double(d.z) * d.z;
                        if (d2 <= eps2) {
                            found = rep;
                            break;
                        }
                    }
                }
            }
        }

        if (found != kInvalidIndex) {
            remap[i] = found;
            ++merged;
        } else {
            Index rep = static_cast<Index>(reps.size());
            reps.push_back(p);
            if (!vertMat.empty()) repMat.push_back(vertMat[i]);
            remap[i] = rep;
            grid[CellKey{cx, cy, cz}].push_back(rep);
        }
    }

    for (Index& idx : mesh.indices) {
        if (idx < vCount) idx = remap[idx];
    }
    mesh.positions = std::move(reps);
    mesh.removeDegenerateTriangles();
    return merged;
}

TJunctionReport removeTJunctions(Mesh& mesh, Real distance) {
    TJunctionReport report;
    const Index tCount = mesh.triangleCount();
    const Real samePlace = Real(1e-6) * mesh.bounds().diagonal();
    const Real d = distance > Real(0) ? distance : samePlace;

    std::unordered_map<uint64_t, uint32_t> uses;  // looked up, never iterated
    uses.reserve(size_t(tCount) * 3 / 2 + 1);
    auto usesOf = [&](Index a, Index b) {
        const auto it = uses.find(packUndirected(a, b));
        return it == uses.end() ? 0u : it->second;
    };
    for (Index h = 0; h < tCount * 3; ++h) ++uses[packUndirected(mesh.indices[h], mesh.indices[Topology::next(h)])];

    // Candidates are the vertices of open edges. Each becomes a triangle whose bounding box is the
    // vertex grown by `d`, so that the triangle BVH answers "which vertices are near this edge".
    std::vector<uint8_t> listed(mesh.vertexCount(), 0);
    std::vector<Index> candidates;
    Mesh boxes;
    for (Index h = 0; h < tCount * 3; ++h) {
        const Index a = mesh.indices[h], b = mesh.indices[Topology::next(h)];
        if (usesOf(a, b) != 1) continue;
        for (Index v : {a, b}) {
            if (listed[v]) continue;
            listed[v] = 1;
            const Vec3 p = mesh.positions[v];
            const Index first = boxes.addVertex(p - Vec3(d));
            boxes.addVertex(p + Vec3(d));
            boxes.addVertex(p + Vec3{d, -d, d});
            boxes.addTriangle(first, first + 1, first + 2);
            candidates.push_back(v);
        }
    }
    if (candidates.empty()) return report;
    MeshQuery near;
    near.build(boxes);

    // A corner of a new triangle: an existing vertex and where it lies in the original triangle.
    struct Corner {
        Index vertex;
        Real weight[3];
    };
    struct Hit {
        Real t;
        Index vertex;
    };
    Mesh out;
    out.positions = mesh.positions;
    for (const CornerAttribute& a : mesh.corner) out.corner.push_back({a.name, a.dim, {}});
    const bool hasMats = mesh.materials.size() == tCount && tCount > 0;

    for (Index t = 0; t < tCount; ++t) {
        const Index* v = &mesh.indices[size_t(t) * 3];
        const Vec3 normal = triangleNormal(mesh.positions[v[0]], mesh.positions[v[1]], mesh.positions[v[2]]);
        std::vector<std::array<Corner, 3>> pieces{{Corner{v[0], {1, 0, 0}}, Corner{v[1], {0, 1, 0}}, Corner{v[2], {0, 0, 1}}}};

        for (int k = 0; k < 3; ++k) {
            const Index a = v[k], b = v[(k + 1) % 3];
            if (usesOf(a, b) != 1) continue;
            const Vec3 pa = mesh.positions[a], ab = mesh.positions[b] - pa;
            const Real len = length(ab);
            if (len <= Real(2) * d) continue;
            std::vector<Hit> hits;
            near.forEachCandidate(pa, ab, [&](Index box) {
                const Index p = candidates[box];
                if (p == v[0] || p == v[1] || p == v[2]) return true;
                const Vec3 ap = mesh.positions[p] - pa;
                const Real s = dot(ap, ab) / len;
                if (s > d && len - s > d && length(ap - ab * (s / len)) <= d) hits.push_back({s / len, p});
                return true;
            });
            if (hits.empty()) continue;
            std::sort(hits.begin(), hits.end(), [](const Hit& x, const Hit& y) {
                return x.t != y.t ? x.t < y.t : x.vertex < y.vertex;
            });

            // Split the piece that still has the whole edge into a fan around its third corner.
            for (size_t i = 0; i < pieces.size(); ++i) {
                int e = 0;
                while (e < 3 && !(pieces[i][size_t(e)].vertex == a && pieces[i][size_t((e + 1) % 3)].vertex == b)) ++e;
                if (e == 3) continue;
                const Corner apex = pieces[i][size_t((e + 2) % 3)], end = pieces[i][size_t((e + 1) % 3)];
                std::vector<std::array<Corner, 3>> fan;
                Corner from = pieces[i][size_t(e)];
                bool ok = true;
                auto add = [&](const Corner& to) {
                    const Vec3 n = triangleNormal(mesh.positions[from.vertex], mesh.positions[to.vertex],
                                                  mesh.positions[apex.vertex]);
                    ok = ok && dot(n, normal) > Real(0) && usesOf(from.vertex, to.vertex) < 2 &&
                         (to.vertex == b || usesOf(to.vertex, apex.vertex) == 0);
                    fan.push_back({from, to, apex});
                    from = to;
                };
                for (const Hit& hit : hits) {
                    Corner c{hit.vertex, {0, 0, 0}};
                    c.weight[k] = Real(1) - hit.t;
                    c.weight[(k + 1) % 3] = hit.t;
                    // Two unwelded vertices at one place: the first is enough.
                    if (length(mesh.positions[hit.vertex] - mesh.positions[from.vertex]) > samePlace) add(c);
                }
                add(end);
                if (ok) {
                    uses[packUndirected(a, b)] = 0;
                    for (const auto& piece : fan) {
                        ++uses[packUndirected(piece[0].vertex, piece[1].vertex)];
                        if (piece[1].vertex != b) uses[packUndirected(piece[1].vertex, apex.vertex)] = 2;
                    }
                    pieces.erase(pieces.begin() + std::ptrdiff_t(i));
                    pieces.insert(pieces.begin() + std::ptrdiff_t(i), fan.begin(), fan.end());
                    ++report.splitEdges;
                } else {
                    ++report.skippedEdges;
                }
                break;
            }
        }

        for (const auto& piece : pieces) {
            if (hasMats) out.materials.push_back(mesh.materials[t]);
            for (const Corner& c : piece) out.indices.push_back(c.vertex);
            for (size_t ai = 0; ai < mesh.corner.size(); ++ai) {
                const CornerAttribute& src = mesh.corner[ai];
                for (const Corner& c : piece) {
                    const size_t at = out.corner[ai].data.size();
                    for (uint32_t j = 0; j < src.dim; ++j) {
                        Real x = Real(0);
                        for (uint32_t k = 0; k < 3; ++k) {
                            if (c.weight[k] == Real(1)) { x = src.at(t, k)[j]; break; }
                            x += c.weight[k] * src.at(t, k)[j];
                        }
                        out.corner[ai].data.push_back(x);
                    }
                    const bool original = c.vertex == v[0] || c.vertex == v[1] || c.vertex == v[2];
                    if (!original && src.name == attr::kNormal && src.dim == 3) {
                        Real* n = &out.corner[ai].data[at];
                        const Vec3 unit = normalize(Vec3{n[0], n[1], n[2]});
                        n[0] = unit.x; n[1] = unit.y; n[2] = unit.z;
                    }
                }
            }
        }
    }
    if (report.splitEdges > 0) mesh = std::move(out);
    return report;
}

Index splitVertexSeams(Mesh& mesh) {
    const Index tCount = mesh.triangleCount();
    if (tCount == 0 || mesh.corner.empty()) return mesh.vertexCount();

    size_t totalDim = 0;
    for (const auto& a : mesh.corner) totalDim += a.dim;
    if (totalDim == 0) return mesh.vertexCount();

    struct CornerSig {
        Index v;
        std::vector<uint32_t> bits;
        bool operator==(const CornerSig& o) const { return v == o.v && bits == o.bits; }
    };
    struct SigHash {
        size_t operator()(const CornerSig& s) const noexcept {
            uint64_t h = uint64_t(s.v) * 0x9e3779b97f4a7c15ULL;
            for (uint32_t b : s.bits) {
                h ^= b + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
            }
            return static_cast<size_t>(h);
        }
    };

    std::unordered_map<CornerSig, Index, SigHash> table;
    table.reserve(size_t(tCount) * 3);
    std::vector<Vec3> newPos;
    newPos.reserve(mesh.vertexCount());

    CornerSig sig;
    sig.bits.resize(totalDim);

    for (Index t = 0; t < tCount; ++t) {
        for (uint32_t k = 0; k < 3; ++k) {
            Index v = mesh.indices[t * 3 + k];
            sig.v = v;
            size_t off = 0;
            for (const auto& a : mesh.corner) {
                const Real* ptr = a.at(t, k);
                for (uint32_t j = 0; j < a.dim; ++j) {
                    // Quantize to ~1e-5 so floating noise does not over-split, normalize -0 to +0.
                    Real val = std::round(ptr[j] * Real(1e5)) * Real(1e-5);
                    if (val == Real(0)) val = Real(0);
                    uint32_t b = 0;
                    std::memcpy(&b, &val, sizeof(uint32_t));
                    sig.bits[off++] = b;
                }
            }
            auto [it, inserted] = table.emplace(sig, static_cast<Index>(newPos.size()));
            if (inserted) {
                newPos.push_back(v < mesh.positions.size() ? mesh.positions[v] : Vec3::zero());
            }
            mesh.indices[t * 3 + k] = it->second;
        }
    }
    mesh.positions = std::move(newPos);
    return mesh.vertexCount();
}

void computeNormals(Mesh& mesh, const NormalSettings& settings) {
    if (settings.keepExisting && mesh.findAttribute(attr::kNormal) >= 0) return;
    const Index tCount = mesh.triangleCount();
    const Index vCount = mesh.vertexCount();
    const int nIdx = mesh.requireAttribute(attr::kNormal, 3);
    if (tCount == 0 || vCount == 0) return;

    std::vector<Vec3> faceNorm(tCount);
    std::vector<Real> faceArea(tCount);
    std::vector<std::vector<std::pair<Index, uint32_t>>> vertTris(vCount);

    for (Index t = 0; t < tCount; ++t) {
        Index v0 = mesh.indices[t * 3], v1 = mesh.indices[t * 3 + 1], v2 = mesh.indices[t * 3 + 2];
        if (v0 >= vCount || v1 >= vCount || v2 >= vCount) continue;
        Vec3 n = triangleNormal(mesh.positions[v0], mesh.positions[v1], mesh.positions[v2]);
        Real len = length(n);
        faceArea[t] = Real(0.5) * len;
        faceNorm[t] = len > Real(1e-30) ? n / len : Vec3{0, 0, 1};
        vertTris[v0].push_back({t, 0});
        vertTris[v1].push_back({t, 1});
        vertTris[v2].push_back({t, 2});
    }

    const Real cosThresh =
        fp::cos(std::clamp(settings.hardAngleDegrees, Real(0), Real(180)) * Real(3.14159265358979323846 / 180.0));

    auto cornerAngle = [&](Index t, uint32_t k) -> Real {
        Index i0 = mesh.indices[t * 3 + k];
        Index i1 = mesh.indices[t * 3 + (k + 1) % 3];
        Index i2 = mesh.indices[t * 3 + (k + 2) % 3];
        Vec3 e1 = normalize(mesh.positions[i1] - mesh.positions[i0]);
        Vec3 e2 = normalize(mesh.positions[i2] - mesh.positions[i0]);
        return fp::acos(std::clamp(dot(e1, e2), Real(-1), Real(1)));
    };

    CornerAttribute& nAttr = mesh.corner[nIdx];
    for (Index v = 0; v < vCount; ++v) {
        const auto& inc = vertTris[v];
        for (const auto& [t, k] : inc) {
            const Vec3& fn = faceNorm[t];
            Vec3 acc = Vec3::zero();
            for (const auto& [t2, k2] : inc) {
                if (dot(fn, faceNorm[t2]) < cosThresh - Real(1e-6)) continue;
                Real w = Real(1);
                if (settings.weighting == NormalWeighting::Area) {
                    w = faceArea[t2];
                } else if (settings.weighting == NormalWeighting::Angle) {
                    w = cornerAngle(t2, k2);
                }
                acc += faceNorm[t2] * w;
            }
            Vec3 outN = normalize(acc);
            if (dot(outN, outN) < Real(1e-12)) outN = fn;
            Real* dst = nAttr.at(t, k);
            dst[0] = outN.x;
            dst[1] = outN.y;
            dst[2] = outN.z;
        }
    }
}

OrientationReport fixOrientation(Mesh& mesh) {
    OrientationReport rep{};
    const Index tCount = mesh.triangleCount();
    if (tCount == 0) return rep;

    // Build undirected edge -> list of (triangle, directed sign: +1 if a<b in triangle, -1 if a>b).
    struct EdgeRef {
        Index tri;
        int8_t dir;
    };
    std::unordered_map<uint64_t, std::vector<EdgeRef>> edgeMap;
    edgeMap.reserve(size_t(tCount) * 3 / 2 + 1);
    // Edge keys in first-insertion order (triangle order, then corner order): adjacency, and
    // with it the BFS that decides the flips, must not depend on hash-table iteration order.
    std::vector<uint64_t> edgeOrder;
    edgeOrder.reserve(size_t(tCount) * 3 / 2 + 1);

    for (Index t = 0; t < tCount; ++t) {
        Index v[3] = {mesh.indices[t * 3], mesh.indices[t * 3 + 1], mesh.indices[t * 3 + 2]};
        for (int k = 0; k < 3; ++k) {
            Index a = v[k], b = v[(k + 1) % 3];
            int8_t dir = (a < b) ? 1 : -1;
            auto [it, inserted] = edgeMap.try_emplace(packUndirected(a, b));
            if (inserted) edgeOrder.push_back(it->first);
            it->second.push_back({t, dir});
        }
    }

    struct Adj {
        Index neighbor;
        bool sameDir;  // true if neighbor currently traverses the shared edge in the SAME direction (conflict)
    };
    std::vector<std::vector<Adj>> adj(tCount);
    std::vector<uint8_t> hasOpen(tCount, 0);

    for (uint64_t key : edgeOrder) {
        const auto& refs = edgeMap.find(key)->second;
        if (refs.size() == 1) {
            ++rep.openEdges;
            hasOpen[refs[0].tri] = 1;
        } else if (refs.size() == 2) {
            bool conflict = (refs[0].dir == refs[1].dir);
            adj[refs[0].tri].push_back({refs[1].tri, conflict});
            adj[refs[1].tri].push_back({refs[0].tri, conflict});
        }
    }

    auto flipTri = [&](Index t) {
        std::swap(mesh.indices[t * 3 + 1], mesh.indices[t * 3 + 2]);
        for (auto& attr : mesh.corner) {
            const uint32_t d = attr.dim;
            if (attr.data.size() < size_t(t + 1) * 3 * d) continue;
            Real* p1 = attr.at(t, 1);
            Real* p2 = attr.at(t, 2);
            for (uint32_t j = 0; j < d; ++j) std::swap(p1[j], p2[j]);
        }
    };

    std::vector<uint8_t> visited(tCount, 0);
    std::vector<uint8_t> flipped(tCount, 0);
    std::vector<Index> comp;
    std::queue<Index> q;

    for (Index seed = 0; seed < tCount; ++seed) {
        if (visited[seed]) continue;
        ++rep.components;
        comp.clear();
        visited[seed] = 1;
        flipped[seed] = 0;
        q.push(seed);
        bool closed = true;

        while (!q.empty()) {
            Index t = q.front();
            q.pop();
            comp.push_back(t);
            if (hasOpen[t]) closed = false;
            for (const Adj& a : adj[t]) {
                if (visited[a.neighbor]) continue;
                visited[a.neighbor] = 1;
                flipped[a.neighbor] = flipped[t] ^ (a.sameDir ? 1u : 0u);
                q.push(a.neighbor);
            }
        }

        // Apply relative flips first.
        for (Index t : comp) {
            if (flipped[t]) flipTri(t);
        }

        // If closed, orient outward (positive signed volume).
        if (closed) {
            double vol6 = 0.0;
            for (Index t : comp) {
                const Vec3& p0 = mesh.positions[mesh.indices[t * 3]];
                const Vec3& p1 = mesh.positions[mesh.indices[t * 3 + 1]];
                const Vec3& p2 = mesh.positions[mesh.indices[t * 3 + 2]];
                double cx = double(p1.y) * p2.z - double(p1.z) * p2.y;
                double cy = double(p1.z) * p2.x - double(p1.x) * p2.z;
                double cz = double(p1.x) * p2.y - double(p1.y) * p2.x;
                vol6 += double(p0.x) * cx + double(p0.y) * cy + double(p0.z) * cz;
            }
            if (vol6 < 0.0) {
                for (Index t : comp) {
                    flipTri(t);
                    flipped[t] ^= 1u;
                }
            }
        }

        for (Index t : comp) {
            if (flipped[t]) ++rep.flippedTriangles;
        }
    }

    return rep;
}

uint32_t validate(const Mesh& mesh, const ValidationOptions& options) {
    uint32_t mask = 0;
    const Index vCount = mesh.vertexCount();
    const Index tCount = mesh.triangleCount();

    if (mesh.indices.size() % 3 != 0) mask |= static_cast<uint32_t>(ValidationIssue::DegenerateIndex);

    for (const Vec3& p : mesh.positions) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            mask |= static_cast<uint32_t>(ValidationIssue::NonFinitePosition);
            break;
        }
    }

    Real diag = mesh.bounds().diagonal();
    Real areaEps = options.zeroAreaEpsilon * (diag > Real(0) ? diag * diag : Real(1));

    for (Index t = 0; t < tCount; ++t) {
        Index a = mesh.indices[t * 3];
        Index b = mesh.indices[t * 3 + 1];
        Index c = mesh.indices[t * 3 + 2];
        if (a >= vCount || b >= vCount || c >= vCount) {
            mask |= static_cast<uint32_t>(ValidationIssue::IndexOutOfRange);
            continue;
        }
        if (a == b || b == c || c == a) {
            mask |= static_cast<uint32_t>(ValidationIssue::DegenerateIndex);
            continue;
        }
        if (options.checkZeroArea && triangleArea(mesh.positions[a], mesh.positions[b], mesh.positions[c]) <= areaEps) {
            mask |= static_cast<uint32_t>(ValidationIssue::ZeroAreaTriangle);
        }
    }

    if (!mesh.materials.empty() && mesh.materials.size() != tCount) {
        mask |= static_cast<uint32_t>(ValidationIssue::MaterialSizeMismatch);
    }
    for (const auto& attr : mesh.corner) {
        if (attr.data.size() != size_t(tCount) * 3 * attr.dim) {
            mask |= static_cast<uint32_t>(ValidationIssue::AttributeSizeMismatch);
            break;
        }
    }
    return mask;
}

const char* validationIssueName(ValidationIssue issue) {
    switch (issue) {
        case ValidationIssue::None: return "None";
        case ValidationIssue::IndexOutOfRange: return "IndexOutOfRange";
        case ValidationIssue::DegenerateIndex: return "DegenerateIndex";
        case ValidationIssue::ZeroAreaTriangle: return "ZeroAreaTriangle";
        case ValidationIssue::AttributeSizeMismatch: return "AttributeSizeMismatch";
        case ValidationIssue::MaterialSizeMismatch: return "MaterialSizeMismatch";
        case ValidationIssue::NonFinitePosition: return "NonFinitePosition";
    }
    return "Unknown";
}

}  // namespace optima
