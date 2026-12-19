// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/clusters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <utility>

#include "optima/platform.h"
#include "optima/simplify.h"

namespace optima {

namespace {

using Key = std::array<Real, 3>;
Key keyOf(Vec3 p) { return {p.x, p.y, p.z}; }

/// The triangles `tris` of `m` as a mesh of their own, with their attributes and materials. With `weld`, corners at the
/// same position share a vertex, so that clusters cut apart become one surface again.
Mesh extract(const Mesh& m, const std::vector<Index>& tris, bool weld) {
    Mesh out;
    std::vector<Index> used;  // the vertices of `tris`, sorted, and what each becomes: a small piece of a large mesh
    used.reserve(tris.size() * 3);
    for (Index t : tris) used.insert(used.end(), &m.indices[size_t(t) * 3], &m.indices[size_t(t) * 3] + 3);
    std::sort(used.begin(), used.end());
    used.erase(std::unique(used.begin(), used.end()), used.end());
    std::vector<Index> remap(used.size(), kInvalidIndex);
    std::map<Key, Index> at;
    for (const CornerAttribute& a : m.corner) out.corner.push_back({a.name, a.dim, {}});
    const bool materials = m.materials.size() == m.triangleCount();
    for (Index t : tris) {
        for (int k = 0; k < 3; ++k) {
            const Index v = m.indices[size_t(t) * 3 + size_t(k)];
            Index& to = remap[size_t(std::lower_bound(used.begin(), used.end(), v) - used.begin())];
            if (to == kInvalidIndex) {
                if (weld) {
                    const auto [it, fresh] = at.try_emplace(keyOf(m.positions[v]), out.vertexCount());
                    if (fresh) out.addVertex(m.positions[v]);
                    to = it->second;
                } else {
                    to = out.addVertex(m.positions[v]);
                }
            }
            out.indices.push_back(to);
        }
        if (materials) out.materials.push_back(m.materials[t]);
        for (size_t a = 0; a < m.corner.size(); ++a) {
            const CornerAttribute& from = m.corner[a];
            out.corner[a].data.insert(out.corner[a].data.end(), from.at(t, 0), from.at(t, 0) + 3 * from.dim);
        }
    }
    return out;
}

Index distinctVertices(const Mesh& m, const std::vector<Index>& tris) {
    std::vector<Index> v;
    v.reserve(tris.size() * 3);
    for (Index t : tris) v.insert(v.end(), &m.indices[size_t(t) * 3], &m.indices[size_t(t) * 3] + 3);
    std::sort(v.begin(), v.end());
    return Index(std::unique(v.begin(), v.end()) - v.begin());
}

/// `items` in runs of at most `limit` that also pass `fits`, by halving along the longest axis of their points; the
/// first half holds a whole multiple of the limit, so the runs come out nearly full. A full sort with ties by index, so
/// that every standard library splits alike.
template <class Fits>
void halve(std::vector<Index> items, const std::vector<Vec3>& at, uint32_t limit, const Fits& fits,
           std::vector<std::vector<Index>>& out) {
    if (items.size() <= limit && fits(items)) {
        out.push_back(std::move(items));
        return;
    }
    AABB box;
    for (Index i : items) box.expand(at[i]);
    const Vec3 size = box.size();
    const int axis = size.x >= size.y && size.x >= size.z ? 0 : (size.y >= size.z ? 1 : 2);
    std::sort(items.begin(), items.end(), [&](Index a, Index b) { return at[a][axis] != at[b][axis] ? at[a][axis] < at[b][axis] : a < b; });
    const size_t runs = (items.size() + limit - 1) / limit;
    size_t left = (runs + 1) / 2 * limit;
    if (left >= items.size()) left = items.size() / 2;
    halve(std::vector<Index>(items.begin(), items.begin() + std::ptrdiff_t(left)), at, limit, fits, out);
    halve(std::vector<Index>(items.begin() + std::ptrdiff_t(left), items.end()), at, limit, fits, out);
}

/// All triangles of `m` in clusters within both limits.
std::vector<std::vector<Index>> clustersOf(const Mesh& m, const ClusterSettings& s) {
    std::vector<Vec3> middle(m.triangleCount());
    for (Index t = 0; t < m.triangleCount(); ++t) {
        const Index* c = &m.indices[size_t(t) * 3];
        middle[t] = (m.positions[c[0]] + m.positions[c[1]] + m.positions[c[2]]) * Real(1.0 / 3.0);
    }
    std::vector<Index> all(m.triangleCount());
    std::iota(all.begin(), all.end(), Index(0));
    const uint32_t vertices = std::max<uint32_t>(s.maxVertices, 3);
    std::vector<std::vector<Index>> out;
    halve(std::move(all), middle, std::max<uint32_t>(s.maxTriangles, 1), [&](const std::vector<Index>& run) { return distinctVertices(m, run) <= vertices; }, out);
    return out;
}

struct Sphere {
    Vec3 center{};
    Real radius = 0;
};

Sphere sphereOf(const Mesh& m) {
    Sphere s{m.bounds().center(), 0};
    for (const Vec3& p : m.positions) s.radius = std::max(s.radius, length(p - s.center));
    return s;
}

/// A sphere around all of `spheres`, a little larger than needed so that rounding never leaves one sticking out.
Sphere enclose(const std::vector<Sphere>& spheres) {
    Sphere s = spheres.front();
    for (const Sphere& o : spheres) {
        const Real d = length(o.center - s.center);
        if (d + o.radius <= s.radius) continue;
        if (d + s.radius <= o.radius) {
            s = o;
            continue;
        }
        const Real r = (d + s.radius + o.radius) / 2;
        s.center = s.center + (o.center - s.center) * ((r - s.radius) / d);
        s.radius = r;
    }
    s.radius *= Real(1) + Real(1e-5);
    return s;
}

}  // namespace

bool buildClusterLod(const Mesh& input, const ClusterSettings& settings, ClusterLod& out, std::string& error) {
    out = {};
    if (input.empty()) {
        error = "there is nothing to make clusters of";
        return false;
    }
    std::vector<uint8_t> hasParent;
    auto emit = [&](const Mesh& part, uint32_t level, Real err, Sphere bounds) {
        Cluster c;
        c.firstTriangle = out.mesh.triangleCount();
        c.triangleCount = part.triangleCount();
        c.level = level;
        c.error = err;
        c.center = bounds.center;
        c.radius = bounds.radius;
        out.mesh.append(part);
        out.clusters.push_back(c);
        hasParent.push_back(0);
        return out.clusters.size() - 1;
    };
    struct Work {
        std::vector<Index> tris;  ///< in the level's mesh
        size_t cluster;           ///< in out.clusters
    };
    // Level 0: the model itself, in clusters.
    Mesh level = input;
    std::vector<Work> work;
    for (std::vector<Index>& run : clustersOf(input, settings)) {
        const Mesh part = extract(input, run, false);
        const size_t id = emit(part, 0, 0, sphereOf(part));
        work.push_back({std::move(run), id});
    }
    platform::ThreadPool pool(platform::hardwareThreads());
    const uint32_t baseGroup = std::max<uint32_t>(settings.groupSize, 2);
    uint32_t groupSize = baseGroup, depth = 1;
    while (work.size() > 1) {
        // Groups of neighbouring clusters, by halving their own middles: the clusters made together share one sphere,
        // and grouped by it they would meet again behind the same locked border.
        std::vector<Vec3> middles(work.size());
        for (size_t i = 0; i < work.size(); ++i) {
            AABB box;
            for (Index t : work[i].tris) {
                for (int k = 0; k < 3; ++k) box.expand(level.positions[level.indices[size_t(t) * 3 + size_t(k)]]);
            }
            middles[i] = box.center();
        }
        std::vector<Index> order(work.size());
        std::iota(order.begin(), order.end(), Index(0));
        std::vector<std::vector<Index>> groups;
        halve(std::move(order), middles, groupSize, [](const std::vector<Index>&) { return true; }, groups);
        // Positions in more than one group stay where they are: there a group meets its neighbours, whichever level of
        // them is drawn.
        std::map<Key, size_t> firstGroup;
        std::map<Key, uint8_t> border;
        for (size_t g = 0; g < groups.size(); ++g) {
            for (Index member : groups[g]) {
                for (Index t : work[member].tris) {
                    for (int k = 0; k < 3; ++k) {
                        const Key key = keyOf(level.positions[level.indices[size_t(t) * 3 + size_t(k)]]);
                        const auto [it, fresh] = firstGroup.try_emplace(key, g);
                        if (!fresh && it->second != g) border[key] = 1;
                    }
                }
            }
        }
        Mesh next;
        std::vector<Work> nextWork;
        bool shrank = false;
        auto carry = [&](std::vector<Index> tris, size_t cluster) {  // before the mesh they index goes onto `next`
            for (Index& t : tris) t += next.triangleCount();
            nextWork.push_back({std::move(tris), cluster});
        };
        // The groups are reduced at once, each into its own slot, and taken in their order.
        struct Reduced {
            Mesh mesh;
            Real moved = 0;
            std::vector<std::vector<Index>> parts;
        };
        std::vector<Reduced> reductions(groups.size());
        pool.parallelFor(groups.size(), 1, [&](uint64_t begin, uint64_t end) {
            for (uint64_t g = begin; g < end; ++g) {
                const std::vector<Index>& group = groups[g];
                if (group.size() < 2) continue;
                std::vector<Index> tris;
                for (Index member : group) tris.insert(tris.end(), work[member].tris.begin(), work[member].tris.end());
                const Mesh whole = extract(level, tris, true);
                VertexInfluence locks;
                locks.locks.resize(whole.vertexCount());
                for (Index v = 0; v < whole.vertexCount(); ++v) locks.locks[v] = border.count(keyOf(whole.positions[v])) ? 1 : 0;
                SimplifySettings half;
                half.triangleRatio = Real(0.5);
                half.keepCardArea = false;
                half.inParts = false;
                half.noFolds = true;
                half.useMaxDeviation = true;  // a limit that never stops it, so that it measures how far the surface moved
                half.maxDeviation = std::max(whole.bounds().diagonal(), Real(1e-30));
                Reduced& r = reductions[g];
                r.moved = simplify(whole, r.mesh, half, &locks).maxDeviation;
                for (size_t a = r.mesh.corner.size(); a-- > 0;) {  // the normals it computes for a model without them
                    if (input.findAttribute(r.mesh.corner[a].name.c_str()) < 0) r.mesh.corner.erase(r.mesh.corner.begin() + std::ptrdiff_t(a));
                }
                r.parts = clustersOf(r.mesh, settings);
            }
        });
        for (size_t g = 0; g < groups.size(); ++g) {
            const std::vector<Index>& group = groups[g];
            Reduced& r = reductions[g];
            if (r.parts.empty() || r.parts.size() >= group.size()) {  // no fewer clusters: its members wait for the next level
                for (Index member : group) {
                    const Mesh part = extract(level, work[member].tris, false);
                    std::vector<Index> all(part.triangleCount());
                    std::iota(all.begin(), all.end(), Index(0));
                    carry(std::move(all), work[member].cluster);
                    next.append(part);
                }
                continue;
            }
            shrank = true;
            Real worst = 0;
            std::vector<Sphere> spheres;
            for (Index member : group) {
                const Cluster& c = out.clusters[work[member].cluster];
                worst = std::max(worst, c.error);
                spheres.push_back({c.center, c.radius});
            }
            spheres.push_back(sphereOf(r.mesh));
            // One sphere and one error for the whole group, its members' parent and its new clusters alike, so that they
            // all decide the same way. The error grows by what this step moved the surface, and always grows.
            const Sphere around = enclose(spheres);
            const Real groupError = std::max(worst + r.moved, std::nextafter(worst, std::numeric_limits<Real>::infinity()));
            for (Index member : group) {
                Cluster& c = out.clusters[work[member].cluster];
                c.parentError = groupError;
                c.parentCenter = around.center;
                c.parentRadius = around.radius;
                hasParent[work[member].cluster] = 1;
            }
            for (std::vector<Index>& run : r.parts) {
                const size_t id = emit(extract(r.mesh, run, false), depth, groupError, around);
                carry(std::move(run), id);
            }
            next.append(r.mesh);
        }
        if (!shrank) {  // no group got smaller: larger groups, a few times, then the clusters left are the roots
            if (groupSize >= 2 * baseGroup) break;
            ++groupSize;
            continue;
        }
        groupSize = baseGroup;
        level = std::move(next);
        work = std::move(nextWork);
        ++depth;
    }
    for (size_t i = 0; i < out.clusters.size(); ++i) {
        if (!hasParent[i]) out.clusters[i].parentError = std::numeric_limits<Real>::infinity();
    }
    return true;
}

}  // namespace optima
