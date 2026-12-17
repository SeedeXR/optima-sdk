// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
//
// Keeping a part of many small elements and enlarging them to the same total area follows Cook, Halstead, Planck
// and Ryu, "Stochastic Simplification of Aggregate Detail" (2007).
#include "cards.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <utility>

namespace optima {

namespace {

constexpr size_t kMostTriangles = 8;  // of one card: two crossed quads, both sides
constexpr size_t kFewestCards = 64;

struct UnionFind {
    std::vector<Index> parent;
    explicit UnionFind(Index n) : parent(n) { std::iota(parent.begin(), parent.end(), Index{0}); }
    Index find(Index x) {
        while (parent[x] != x) x = parent[x] = parent[parent[x]];
        return x;
    }
    void join(Index a, Index b) { parent[find(a)] = find(b); }
};

/// Place along a curve that fills space: cards that follow each other are near each other.
uint64_t alongCurve(Vec3 p, const AABB& box) {
    const Vec3 size = box.size();
    uint64_t code = 0;
    for (int k = 0; k < 3; ++k) {
        const double part = size[k] > Real(0) ? double(p[k] - box.mn[k]) / double(size[k]) : 0.0;
        const uint64_t x = uint64_t(std::clamp(part, 0.0, 1.0) * 1048575.0);
        for (int bit = 0; bit < 20; ++bit) code |= (x >> bit & 1) << (bit * 3 + k);
    }
    return code;
}

double areaOf(const Mesh& m, const std::vector<Index>& triangles) {
    double area = 0;
    for (Index t : triangles) area += double(triangleArea(m.positions[m.indices[size_t(t) * 3]], m.positions[m.indices[size_t(t) * 3 + 1]], m.positions[m.indices[size_t(t) * 3 + 2]]));
    return area;
}

}  // namespace

Mesh emptyLike(const Mesh& mesh) {
    Mesh m;
    for (const CornerAttribute& a : mesh.corner) {
        m.corner.emplace_back();
        m.corner.back().name = a.name;
        m.corner.back().dim = a.dim;
    }
    return m;
}

void copyTriangle(const Mesh& from, Index triangle, const Index (&vertices)[3], Mesh& to) {
    to.indices.insert(to.indices.end(), vertices, vertices + 3);
    if (from.materials.size() == from.triangleCount()) to.materials.push_back(from.materials[triangle]);
    for (size_t a = 0; a < from.corner.size(); ++a) {
        const size_t stride = size_t(3) * from.corner[a].dim;
        const Real* values = from.corner[a].data.data() + size_t(triangle) * stride;
        to.corner[a].data.insert(to.corner[a].data.end(), values, values + stride);
    }
}

CardSet findCards(const Mesh& mesh, const VertexInfluence* influence) {
    const Index vCount = mesh.vertexCount(), tCount = mesh.triangleCount();
    if (std::any_of(mesh.indices.begin(), mesh.indices.end(), [&](Index v) { return v >= vCount; }) ||
        std::any_of(mesh.corner.begin(), mesh.corner.end(), [&](const CornerAttribute& a) { return a.data.size() != size_t(tCount) * 3 * a.dim; })) {
        return {};
    }
    UnionFind parts(vCount);
    auto joinTriangles = [&] {
        for (Index t = 0; t < tCount; ++t) {
            parts.join(mesh.indices[size_t(t) * 3], mesh.indices[size_t(t) * 3 + 1]);
            parts.join(mesh.indices[size_t(t) * 3 + 1], mesh.indices[size_t(t) * 3 + 2]);
        }
    };
    joinTriangles();
    auto collect = [&] {
        std::vector<std::vector<Index>> small;
        std::vector<Index> count(vCount, 0), place(vCount, kInvalidIndex);
        for (Index t = 0; t < tCount; ++t) ++count[parts.find(mesh.indices[size_t(t) * 3])];
        for (Index t = 0; t < tCount; ++t) {
            const Index part = parts.find(mesh.indices[size_t(t) * 3]);
            if (count[part] > kMostTriangles) continue;
            if (place[part] == kInvalidIndex) {
                place[part] = Index(small.size());
                small.emplace_back();
            }
            small[place[part]].push_back(t);
        }
        return small;
    };
    std::vector<std::vector<Index>> small = collect();
    if (small.size() < kFewestCards) return {};

    // Files that repeat vertices look as if they fell apart. What shares a position belongs together.
    std::vector<Index> order(vCount);
    std::iota(order.begin(), order.end(), Index{0});
    auto before = [&](Index a, Index b) {
        const Vec3 p = mesh.positions[a], q = mesh.positions[b];
        return p.x != q.x ? p.x < q.x : (p.y != q.y ? p.y < q.y : (p.z != q.z ? p.z < q.z : a < b));
    };
    std::sort(order.begin(), order.end(), before);
    for (size_t i = 1; i < order.size(); ++i) {
        if (mesh.positions[order[i]] == mesh.positions[order[i - 1]]) parts.join(order[i], order[i - 1]);
    }
    small = collect();

    // Open, by position: a closed part is a solid thing, such as a bolt or a pebble. The back of a leaf does not close it.
    using Corner = std::array<Real, 3>;
    auto isOpen = [&](const std::vector<Index>& card) {
        std::map<std::pair<Corner, Corner>, int> edges;
        std::set<std::array<Corner, 3>> seen;
        for (Index t : card) {
            std::array<Corner, 3> corners;
            for (size_t k = 0; k < 3; ++k) {
                const Vec3 p = mesh.positions[mesh.indices[size_t(t) * 3 + k]];
                corners[k] = {p.x, p.y, p.z};
            }
            std::sort(corners.begin(), corners.end());
            if (!seen.insert(corners).second) continue;
            for (auto [a, b] : {std::pair{0, 1}, {1, 2}, {0, 2}}) ++edges[{corners[size_t(a)], corners[size_t(b)]}];
        }
        return std::any_of(edges.begin(), edges.end(), [](const auto& e) { return e.second == 1; });
    };
    // Whoever holds on to a vertex, or weighs it, means that one and not any other leaf.
    auto isHeld = [&](const std::vector<Index>& card) {
        if (!influence) return false;
        return std::any_of(card.begin(), card.end(), [&](Index t) {
            return std::any_of(&mesh.indices[size_t(t) * 3], &mesh.indices[size_t(t) * 3] + 3, [&](Index v) {
                return (influence->locks.size() == vCount && influence->locks[v]) || (influence->weights.size() == vCount && influence->weights[v] != Real(1));
            });
        });
    };
    std::vector<double> areas;
    auto keepOnly = [&](const auto& fits) {
        size_t stay = 0;
        for (size_t i = 0; i < small.size(); ++i) {
            if (!fits(i)) continue;
            if (stay != i) small[stay] = std::move(small[i]);
            ++stay;
        }
        small.resize(stay);
        return stay >= kFewestCards;
    };
    if (!keepOnly([&](size_t i) {
            return isOpen(small[i]) && !isHeld(small[i]) && std::all_of(small[i].begin(), small[i].end(), [&](Index t) { return areaOf(mesh, {t}) > 0; });
        })) {
        return {};
    }
    // A ground or a wall of two triangles is not a leaf.
    for (const auto& card : small) areas.push_back(areaOf(mesh, card));
    std::vector<double> sorted = areas;
    std::nth_element(sorted.begin(), sorted.begin() + std::ptrdiff_t(sorted.size() / 2), sorted.end());
    const double most = 64 * sorted[sorted.size() / 2];
    if (!keepOnly([&](size_t i) { return areas[i] <= most; })) return {};

    CardSet set;
    set.cards = std::move(small);
    std::vector<uint8_t> isCard(tCount, 0);
    for (const auto& card : set.cards) for (Index t : card) isCard[t] = 1;
    for (Index t = 0; t < tCount; ++t) {
        if (!isCard[t]) set.rest.push_back(t);
    }

    // The order in which they are kept: numbered along a curve through space and then by the reversed bits of that
    // number. However many are taken from the front, they are spread evenly, and fewer are always a part of more, so
    // that levels of detail do not jump.
    const AABB box = mesh.bounds();
    std::vector<std::pair<uint64_t, size_t>> rank(set.cards.size());
    for (size_t i = 0; i < set.cards.size(); ++i) rank[i] = {alongCurve(mesh.positions[mesh.indices[size_t(set.cards[i][0]) * 3]], box), i};
    std::sort(rank.begin(), rank.end());
    // Leaves point everywhere. Panes, tiles, planks, letters, hair and decals lie like their neighbours, and must keep their
    // size. Measured share of parallel neighbours: 0.13 to 0.45 for foliage, 0.64 to 1 for the others.
    // Windows of many houses turn often along the curve, but share the plane of a wall with one of the last eight: at least
    // 0.35 of them, and at most 0.25 of leaves. In doubt nothing is enlarged.
    size_t alike = 0, inPlane = 0;
    std::vector<std::pair<Vec3, Vec3>> planes;
    for (const auto& place : rank) {
        const std::vector<Index>& card = set.cards[place.second];
        const Index* c = &mesh.indices[size_t(card[0]) * 3];
        const Vec3 p = mesh.positions[c[0]], n = normalize(triangleNormal(p, mesh.positions[c[1]], mesh.positions[c[2]]));
        alike += !planes.empty() && std::fabs(dot(n, planes.back().second)) > Real(0.9);
        const Real near = Real(0.1 * std::sqrt(areaOf(mesh, card)));
        inPlane += std::any_of(planes.end() - std::ptrdiff_t(std::min<size_t>(planes.size(), 8)), planes.end(), [&](const auto& q) {
            return std::fabs(dot(n, q.second)) > Real(0.98) && std::fabs(dot(p - q.first, n)) < near;
        });
        planes.push_back({p, n});
    }
    if (alike * 2 > rank.size() || inPlane * 10 > rank.size() * 3) return {};
    for (size_t i = 0; i < rank.size(); ++i) {
        uint64_t reversed = 0;
        for (int bit = 0; bit < 32; ++bit) reversed |= uint64_t(i >> bit & 1) << (31 - bit);
        rank[i].first = reversed;
    }
    std::sort(rank.begin(), rank.end());
    std::vector<std::vector<Index>> ordered;
    ordered.reserve(rank.size());
    for (const auto& r : rank) ordered.push_back(std::move(set.cards[r.second]));
    set.cards = std::move(ordered);
    return set;
}

Index appendCards(const Mesh& input, const CardSet& set, Index triangles, Mesh& output, std::vector<Index>& origin) {
    const bool hasMaterials = input.materials.size() == input.triangleCount();
    struct Group { std::vector<const std::vector<Index>*> cards; double area = 0, kept = 0; };
    std::map<Index, Group> byMaterial;
    size_t used = 0, kept = 0;
    bool full = false;
    for (const auto& card : set.cards) {
        Group& group = byMaterial[hasMaterials ? input.materials[card[0]] : 0];
        const double area = areaOf(input, card);
        group.area += area;
        full = full || used + card.size() > triangles;
        if (full) continue;
        used += card.size();
        ++kept;
        group.kept += area;
        group.cards.push_back(&card);
    }
    Mesh added = emptyLike(input);
    for (const auto& entry : byMaterial) {
        const Group& group = entry.second;
        // Eight times as long at most: where hardly any are left, one leaf would become as large as the tree.
        const Real larger = group.kept > 0 ? Real(std::min(8.0, std::sqrt(group.area / group.kept))) : Real(1);
        for (const auto* card : group.cards) {
            std::map<Index, Index> number;
            Vec3 middle;
            for (Index t : *card) {
                for (size_t k = 0; k < 3; ++k) number.emplace(input.indices[size_t(t) * 3 + k], 0);
            }
            for (const auto& v : number) middle += input.positions[v.first] / Real(number.size());
            for (auto& v : number) {
                v.second = added.addVertex(middle + (input.positions[v.first] - middle) * larger);
                origin.push_back(v.first);
            }
            for (Index t : *card) {
                const Index* c = &input.indices[size_t(t) * 3];
                copyTriangle(input, t, {number[c[0]], number[c[1]], number[c[2]]}, added);
            }
        }
    }
    if (const int at = added.findAttribute(attr::kNormal); at >= 0 && added.corner[size_t(at)].dim == 3) {
        for (Index c = 0; c < added.indices.size(); ++c) {  // without a usable one: that of the face
            Real* n = added.corner[size_t(at)].at(c / 3, c % 3);
            const Vec3 given = normalize(Vec3{n[0], n[1], n[2]});
            if (dot(given, given) > Real(0.5)) continue;
            const Index* v = &added.indices[size_t(c / 3) * 3];
            const Vec3 face = normalize(triangleNormal(added.positions[v[0]], added.positions[v[1]], added.positions[v[2]]));
            std::copy_n(&face.x, 3, n);
        }
    }
    output.append(added);
    return Index(kept);
}

}  // namespace optima
