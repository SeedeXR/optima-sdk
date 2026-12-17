// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/bake.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <queue>
#include <unordered_map>
#include <vector>

#include "optima/platform.h"
#include "unwrap.h"

namespace optima {

std::pair<Real, Real> measureStretch(const Mesh& mesh) {
    const int uvIdx = mesh.findAttribute(attr::kUv);
    const Index tCount = mesh.triangleCount();
    if (uvIdx < 0 || mesh.corner[uvIdx].dim < 2 || tCount == 0) return {Real(0), Real(0)};

    const auto& uvAttr = mesh.corner[uvIdx];
    double total3d = 0.0, total2d = 0.0;
    for (Index t = 0; t < tCount; ++t) {
        const Vec3& p0 = mesh.positions[mesh.indices[t * 3]];
        const Vec3& p1 = mesh.positions[mesh.indices[t * 3 + 1]];
        const Vec3& p2 = mesh.positions[mesh.indices[t * 3 + 2]];
        total3d += double(triangleArea(p0, p1, p2));
        const Real* u0 = uvAttr.at(t, 0);
        const Real* u1 = uvAttr.at(t, 1);
        const Real* u2 = uvAttr.at(t, 2);
        total2d += double(triangleArea({u0[0], u0[1]}, {u1[0], u1[1]}, {u2[0], u2[1]}));
    }
    if (total3d <= 1e-20 || total2d <= 1e-20) {
        return {std::numeric_limits<Real>::infinity(), std::numeric_limits<Real>::infinity()};
    }
    const double globalScale = std::sqrt(total3d / total2d);

    double maxS = 0.0;
    double weightedSum = 0.0;
    double weightSum = 0.0;

    for (Index t = 0; t < tCount; ++t) {
        const Vec3& p0 = mesh.positions[mesh.indices[t * 3]];
        const Vec3& p1 = mesh.positions[mesh.indices[t * 3 + 1]];
        const Vec3& p2 = mesh.positions[mesh.indices[t * 3 + 2]];
        Vec3 e1 = p1 - p0;
        Vec3 e2 = p2 - p0;
        double len1 = double(length(e1));
        Vec3 rawN = cross(e1, e2);
        double area3d = 0.5 * double(length(rawN));
        if (len1 <= 1e-12 || area3d <= 1e-18) continue;

        Vec3 xAx = e1 / Real(len1);
        Vec3 n = rawN / Real(2.0 * area3d);
        Vec3 yAx = cross(n, xAx);
        double x2 = double(dot(e2, xAx));
        double y2 = double(dot(e2, yAx));
        if (std::fabs(y2) <= 1e-12) continue;

        const Real* u0 = uvAttr.at(t, 0);
        const Real* u1 = uvAttr.at(t, 1);
        const Real* u2 = uvAttr.at(t, 2);
        double du1 = (double(u1[0]) - double(u0[0])) * globalScale;
        double dv1 = (double(u1[1]) - double(u0[1])) * globalScale;
        double du2 = (double(u2[0]) - double(u0[0])) * globalScale;
        double dv2 = (double(u2[1]) - double(u0[1])) * globalScale;

        // 2x2 Jacobian J mapping local 3D triangle plane coords to normalized UV coords.
        double j00 = du1 / len1;
        double j10 = dv1 / len1;
        double j01 = (du2 - j00 * x2) / y2;
        double j11 = (dv2 - j10 * x2) / y2;

        double det = j00 * j11 - j01 * j10;
        double eSD = 0.0;
        if (det <= 1e-12) {
            eSD = std::numeric_limits<double>::infinity();
        } else {
            double frob2 = j00 * j00 + j01 * j01 + j10 * j10 + j11 * j11;
            double invFrob2 = frob2 / (det * det);
            eSD = std::max(0.0, 0.5 * (frob2 + invFrob2) - 2.0);
        }
        if (eSD > maxS) maxS = eSD;
        if (std::isfinite(eSD)) {
            weightedSum += eSD * area3d;
            weightSum += area3d;
        } else {
            weightedSum = std::numeric_limits<double>::infinity();
        }
    }

    double meanS = (weightSum > 0.0 && std::isfinite(weightedSum)) ? (weightedSum / weightSum) : maxS;
    return {Real(maxS), Real(meanS)};
}

namespace {

inline uint64_t undirKey(Index a, Index b) {
    if (a > b) std::swap(a, b);
    return (uint64_t(a) << 32) | uint64_t(b);
}

struct Chart {
    std::vector<Index> tris;
    std::vector<Vec2> cornerUv;  // 3 * tris.size(), local space starting at (0,0)
    Real w = Real(0), h = Real(0);
    // Packing result in pixel coordinates (before dividing by atlas width/height).
    int px = 0, py = 0;
    bool rotated = false;
};

struct Rect {
    int x, y, w, h;
};

constexpr size_t kShelves = 2048;

// MaxRects best-short-side-fit packer. Its time grows with the square of the number of charts, so thousands of
// them, as in a soup of separate triangles, go on shelves instead.
bool packRects(std::vector<Chart>& charts, const std::vector<size_t>& order, double scale, int atlasW, int atlasH,
               int gutter, bool allowRotation) {
    if (order.size() > kShelves) {
        int curX = 0, curY = 0, shelfH = 0;
        for (size_t idx : order) {
            Chart& ch = charts[idx];
            int rw = std::max(1, int(std::ceil(double(ch.w) * scale))) + gutter;
            int rh = std::max(1, int(std::ceil(double(ch.h) * scale))) + gutter;
            bool rot = false;
            if (allowRotation && rh > rw) {
                std::swap(rw, rh);
                rot = true;
            }
            if (rw > atlasW || rh > atlasH) return false;
            if (curX + rw > atlasW) {
                curX = 0;
                curY += shelfH;
                shelfH = 0;
            }
            if (curY + rh > atlasH) return false;
            ch.px = curX;
            ch.py = curY;
            ch.rotated = rot;
            curX += rw;
            shelfH = std::max(shelfH, rh);
        }
        return true;
    }

    std::vector<Rect> freeRects, pieces;
    freeRects.push_back({0, 0, atlasW, atlasH});

    for (size_t idx : order) {
        Chart& ch = charts[idx];
        int rw = std::max(1, int(std::ceil(double(ch.w) * scale))) + gutter;
        int rh = std::max(1, int(std::ceil(double(ch.h) * scale))) + gutter;

        int bestIdx = -1;
        int bestShort = std::numeric_limits<int>::max();
        int bestLong = std::numeric_limits<int>::max();
        bool bestRot = false;
        Rect bestPlaced{};

        for (size_t i = 0; i < freeRects.size(); ++i) {
            const Rect& fr = freeRects[i];
            if (rw <= fr.w && rh <= fr.h) {
                int sh = std::min(fr.w - rw, fr.h - rh);
                int lg = std::max(fr.w - rw, fr.h - rh);
                if (sh < bestShort || (sh == bestShort && lg < bestLong)) {
                    bestShort = sh;
                    bestLong = lg;
                    bestIdx = int(i);
                    bestRot = false;
                    bestPlaced = {fr.x, fr.y, rw, rh};
                }
            }
            if (allowRotation && rh <= fr.w && rw <= fr.h) {
                int sh = std::min(fr.w - rh, fr.h - rw);
                int lg = std::max(fr.w - rh, fr.h - rw);
                if (sh < bestShort || (sh == bestShort && lg < bestLong)) {
                    bestShort = sh;
                    bestLong = lg;
                    bestIdx = int(i);
                    bestRot = true;
                    bestPlaced = {fr.x, fr.y, rh, rw};
                }
            }
        }
        if (bestIdx < 0) return false;

        ch.px = bestPlaced.x;
        ch.py = bestPlaced.y;
        ch.rotated = bestRot;

        // Split all free rectangles it overlaps. What is left of one is part of it, so only these pieces can lie
        // inside another free rectangle, and only they are checked.
        pieces.clear();
        std::erase_if(freeRects, [&](const Rect& fr) {
            const Rect& p = bestPlaced;
            if (p.x >= fr.x + fr.w || p.x + p.w <= fr.x || p.y >= fr.y + fr.h || p.y + p.h <= fr.y) return false;
            if (p.x > fr.x) pieces.push_back({fr.x, fr.y, p.x - fr.x, fr.h});
            if (p.x + p.w < fr.x + fr.w) pieces.push_back({p.x + p.w, fr.y, fr.x + fr.w - (p.x + p.w), fr.h});
            if (p.y > fr.y) pieces.push_back({fr.x, fr.y, fr.w, p.y - fr.y});
            if (p.y + p.h < fr.y + fr.h) pieces.push_back({fr.x, p.y + p.h, fr.w, fr.y + fr.h - (p.y + p.h)});
            return true;
        });
        auto inside = [](const Rect& a, const Rect& b) {
            return a.x >= b.x && a.y >= b.y && a.x + a.w <= b.x + b.w && a.y + a.h <= b.y + b.h;
        };
        const size_t old = freeRects.size();
        for (size_t i = 0; i < pieces.size(); ++i) {
            bool needed = std::none_of(freeRects.begin(), freeRects.begin() + std::ptrdiff_t(old), [&](const Rect& r) { return inside(pieces[i], r); });
            for (size_t k = 0; k < pieces.size() && needed; ++k) {
                needed = k == i || !inside(pieces[i], pieces[k]) || (inside(pieces[k], pieces[i]) && i < k);
            }
            if (needed) freeRects.push_back(pieces[i]);
        }
    }
    return true;
}

/// The normal a chart is projected along: the area-weighted mean of its face normals.
Vec3 chartProjectionNormal(const Mesh& mesh, const std::vector<Index>& tris) {
    Vec3 meanN = Vec3::zero();
    for (Index t : tris) {
        const Vec3& p0 = mesh.positions[mesh.indices[t * 3]];
        const Vec3& p1 = mesh.positions[mesh.indices[t * 3 + 1]];
        const Vec3& p2 = mesh.positions[mesh.indices[t * 3 + 2]];
        meanN += triangleNormal(p0, p1, p2);
    }
    Vec3 n = normalize(meanN);
    if (dot(n, n) < Real(0.5)) n = {0, 0, 1};
    return n;
}

void projectChartPlanar(const Mesh& mesh, Chart& ch) {
    Vec3 n = chartProjectionNormal(mesh, ch.tris);
    Vec3 up = (std::fabs(n.z) < Real(0.9)) ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
    Vec3 uAx = normalize(cross(up, n));
    Vec3 vAx = cross(n, uAx);

    ch.cornerUv.resize(ch.tris.size() * 3);
    Real minU = std::numeric_limits<Real>::infinity(), minV = minU;
    Real maxU = -minU, maxV = -minU;
    for (size_t i = 0; i < ch.tris.size(); ++i) {
        Index t = ch.tris[i];
        for (int k = 0; k < 3; ++k) {
            const Vec3& p = mesh.positions[mesh.indices[t * 3 + k]];
            Real u = dot(p, uAx);
            Real v = dot(p, vAx);
            ch.cornerUv[i * 3 + k] = {u, v};
            minU = std::min(minU, u);
            minV = std::min(minV, v);
            maxU = std::max(maxU, u);
            maxV = std::max(maxV, v);
        }
    }
    for (Vec2& uv : ch.cornerUv) {
        uv.x -= minU;
        uv.y -= minV;
    }
    ch.w = std::max(maxU - minU, Real(1e-6));
    ch.h = std::max(maxV - minV, Real(1e-6));
}

}  // namespace

AtlasResult generateAtlas(Mesh& mesh, const AtlasSettings& settings) {
    const double t0 = platform::nowSeconds();
    AtlasResult res{};
    const Index tCount = mesh.triangleCount();
    if (tCount == 0) {
        res.seconds = platform::nowSeconds() - t0;
        return res;
    }

    const int existingUv = mesh.findAttribute(attr::kUv);
    const bool preserve =
        (settings.mode == ChartMode::PreserveIslands) && existingUv >= 0 && mesh.corner[existingUv].dim >= 2;
    const bool hasMat = settings.separateByMaterial && mesh.materials.size() == tCount;

    // Build triangle adjacency across shared edges.
    struct EdgeTri {
        Index tri;
        int cornerA, cornerB;
    };
    std::unordered_map<uint64_t, std::vector<EdgeTri>> edgeMap;
    edgeMap.reserve(size_t(tCount) * 3 / 2 + 1);
    for (Index t = 0; t < tCount; ++t) {
        for (int k = 0; k < 3; ++k) {
            Index a = mesh.indices[t * 3 + k];
            Index b = mesh.indices[t * 3 + (k + 1) % 3];
            int ca = k, cb = (k + 1) % 3;
            if (a > b) { std::swap(a, b); std::swap(ca, cb); }
            edgeMap[undirKey(a, b)].push_back({t, ca, cb});
        }
    }

    std::vector<Vec3> faceN(tCount);
    for (Index t = 0; t < tCount; ++t) {
        faceN[t] = normalize(triangleNormal(mesh.positions[mesh.indices[t * 3]],
                                            mesh.positions[mesh.indices[t * 3 + 1]],
                                            mesh.positions[mesh.indices[t * 3 + 2]]));
        if (dot(faceN[t], faceN[t]) < Real(0.5)) faceN[t] = {0, 0, 1};
    }

    std::vector<Chart> charts;
    std::vector<uint8_t> visited(tCount, 0);

    if (preserve) {
        const auto& uvAttr = mesh.corner[existingUv];
        std::vector<std::vector<Index>> adj(tCount);
        // Edges are visited through their triangles (triangle order, then corner order) rather
        // than by iterating the hash map: the neighbour order decides the BFS order and with
        // it the output triangle order, and both must depend on the mesh alone, never on the
        // hash table implementation of the C++ library.
        for (Index t = 0; t < tCount; ++t) {
            for (int k = 0; k < 3; ++k) {
                Index a = mesh.indices[t * 3 + k];
                Index b = mesh.indices[t * 3 + (k + 1) % 3];
                if (a > b) std::swap(a, b);
                const auto& refs = edgeMap.find(undirKey(a, b))->second;
                if (refs.size() != 2) continue;
                const EdgeTri& self = refs[0].tri == t ? refs[0] : refs[1];
                const EdgeTri& other = refs[0].tri == t ? refs[1] : refs[0];
                Index t2 = other.tri;
                if (hasMat && mesh.materials[t] != mesh.materials[t2]) continue;
                const Real* a1 = uvAttr.at(t, uint32_t(self.cornerA));
                const Real* b1 = uvAttr.at(t, uint32_t(self.cornerB));
                const Real* a2 = uvAttr.at(t2, uint32_t(other.cornerA));
                const Real* b2 = uvAttr.at(t2, uint32_t(other.cornerB));
                auto near2 = [](const Real* p, const Real* q) {
                    return std::fabs(p[0] - q[0]) < Real(1e-4) && std::fabs(p[1] - q[1]) < Real(1e-4);
                };
                if (near2(a1, a2) && near2(b1, b2)) adj[t].push_back(t2);
            }
        }

        for (Index seed = 0; seed < tCount; ++seed) {
            if (visited[seed]) continue;
            Chart ch;
            std::queue<Index> q;
            visited[seed] = 1;
            q.push(seed);
            while (!q.empty()) {
                Index t = q.front();
                q.pop();
                ch.tris.push_back(t);
                for (Index nb : adj[t]) {
                    if (!visited[nb]) {
                        visited[nb] = 1;
                        q.push(nb);
                    }
                }
            }
            ch.cornerUv.resize(ch.tris.size() * 3);
            Real minU = std::numeric_limits<Real>::infinity(), minV = minU;
            Real maxU = -minU, maxV = -minU;
            double area3d = 0.0, area2d = 0.0;
            for (size_t i = 0; i < ch.tris.size(); ++i) {
                Index t = ch.tris[i];
                area3d += double(triangleArea(mesh.positions[mesh.indices[t * 3]],
                                              mesh.positions[mesh.indices[t * 3 + 1]],
                                              mesh.positions[mesh.indices[t * 3 + 2]]));
                Vec2 p[3];
                for (int k = 0; k < 3; ++k) {
                    const Real* u = uvAttr.at(t, uint32_t(k));
                    p[k] = {u[0], u[1]};
                    ch.cornerUv[i * 3 + k] = p[k];
                    minU = std::min(minU, p[k].x); minV = std::min(minV, p[k].y);
                    maxU = std::max(maxU, p[k].x); maxV = std::max(maxV, p[k].y);
                }
                area2d += double(triangleArea(p[0], p[1], p[2]));
            }
            // Equalise texel density with 3D surface area when UV island has valid area.
            Real normScale = (area2d > 1e-12 && area3d > 1e-12) ? Real(std::sqrt(area3d / area2d)) : Real(1);
            for (Vec2& uv : ch.cornerUv) {
                uv.x = (uv.x - minU) * normScale;
                uv.y = (uv.y - minV) * normScale;
            }
            ch.w = std::max((maxU - minU) * normScale, Real(1e-6));
            ch.h = std::max((maxV - minV) * normScale, Real(1e-6));
            charts.push_back(std::move(ch));
        }
    } else {
        // Regenerate: normal-cone chart segmentation guaranteeing positive planar projection.
        std::vector<std::vector<Index>> adj(tCount);
        // Same deterministic edge visit as in the preserve branch: chart growth follows the
        // neighbour order, so it must not depend on hash-table iteration order.
        for (Index t = 0; t < tCount; ++t) {
            for (int k = 0; k < 3; ++k) {
                Index a = mesh.indices[t * 3 + k];
                Index b = mesh.indices[t * 3 + (k + 1) % 3];
                if (a > b) std::swap(a, b);
                const auto& refs = edgeMap.find(undirKey(a, b))->second;
                if (refs.size() != 2) continue;
                Index t2 = refs[0].tri == t ? refs[1].tri : refs[0].tri;
                if (hasMat && mesh.materials[t] != mesh.materials[t2]) continue;
                adj[t].push_back(t2);
            }
        }
        std::vector<uint8_t> inChart(tCount, 0);

        // Tighten normal cone if user requested low stretch.
        Real cosCone = Real(0.65);  // ~49 degrees
        if (settings.maxStretch > Real(0)) {
            // For planar projection at angle theta, symmetric Dirichlet stretch ~ 0.5*(cos + 1/cos)^2 - 2 = tan^2/(2*cos)?
            // More precisely: singular values (1, cos theta) -> E_SD = 0.5*(1/cos + cos)^2 - 2 = (1-cos)^2/(2*cos)?
            // Clamp cosCone tighter for smaller maxStretch.
            Real target = Real(1) / std::sqrt(Real(1) + std::max(settings.maxStretch, Real(0.05)));
            cosCone = std::clamp(target, Real(0.5), Real(0.98));
        }

        // A triangle without height has no normal worth the name, only rounding. It goes with its neighbours,
        // and starts a chart only when nothing else takes it.
        auto isFlat = [&](Index t) {
            const Vec3 a = mesh.positions[mesh.indices[t * 3]], b = mesh.positions[mesh.indices[t * 3 + 1]], c = mesh.positions[mesh.indices[t * 3 + 2]];
            return length(triangleNormal(a, b, c)) <= Real(1e-4) * std::max({dot(b - a, b - a), dot(c - b, c - b), dot(a - c, a - c)});
        };
        std::vector<Index> seeds(tCount);
        std::iota(seeds.begin(), seeds.end(), Index{0});
        std::stable_partition(seeds.begin(), seeds.end(), [&](Index t) { return !isFlat(t); });
        for (Index seed : seeds) {
            if (visited[seed]) continue;
            Chart ch;
            Vec3 chartN = faceN[seed];
            Vec3 sumN = chartN;
            std::queue<Index> q;
            visited[seed] = 1;
            q.push(seed);
            while (!q.empty()) {
                Index t = q.front();
                q.pop();
                ch.tris.push_back(t);
                for (Index nb : adj[t]) {
                    if (visited[nb]) continue;
                    if (isFlat(nb)) {
                        visited[nb] = 1;
                        q.push(nb);
                        continue;
                    }
                    if (dot(faceN[nb], chartN) < cosCone) continue;
                    Vec3 nextSum = sumN + faceN[nb];
                    Vec3 nextN = normalize(nextSum);
                    if (dot(faceN[seed], nextN) < cosCone) continue;
                    visited[nb] = 1;
                    sumN = nextSum;
                    chartN = nextN;
                    q.push(nb);
                }
            }
            // Growth tested each face against a running mean of face normals; the projection uses
            // the area-weighted normal of the final set instead. Keep only faces inside the cone
            // around that projection normal, repeating the test while the normal keeps moving, so
            // no face is projected from more than the cone angle away. A face at angle theta is
            // foreshortened by cos(theta), which bounds its stretch by S^2 / (2 (1 + S)) for the
            // requested maxStretch S. Ejected faces become seeds of their own charts.
            std::vector<Index> kept = ch.tris;
            while (true) {
                const Vec3 projectionN = chartProjectionNormal(mesh, kept);
                size_t write = 0;
                for (Index t : kept) {
                    if (isFlat(t) || dot(faceN[t], projectionN) >= cosCone) kept[write++] = t;
                }
                const size_t removed = kept.size() - write;
                kept.resize(write);
                if (removed == 0 || kept.empty()) break;
            }
            if (kept.empty()) kept.push_back(seed);
            for (Index t : kept) inChart[t] = 1;
            for (Index t : ch.tris) {
                if (!inChart[t]) visited[t] = 0;
            }
            for (Index t : kept) inChart[t] = 0;
            ch.tris = std::move(kept);
            projectChartPlanar(mesh, ch);
            charts.push_back(std::move(ch));
        }

        // A face ejected from a chart whose seed has a lower index is never revisited by the loop
        // above; give every such face a chart of its own so that all triangles receive UVs.
        for (Index t = 0; t < tCount; ++t) {
            if (visited[t]) continue;
            Chart ch;
            ch.tris.push_back(t);
            visited[t] = 1;
            projectChartPlanar(mesh, ch);
            charts.push_back(std::move(ch));
        }
    }

    if (!preserve) {
        std::vector<FlatChart> flat;
        for (Chart& c : charts) flat.push_back({std::move(c.tris), std::move(c.cornerUv)});
        charts.clear();
        for (FlatChart& f : refineCharts(mesh, std::move(flat), settings.maxStretch > Real(0) ? settings.maxStretch : Real(0.3), hasMat)) {
            Chart c;
            c.tris = std::move(f.triangles);
            c.cornerUv = std::move(f.uv);
            for (const Vec2& p : c.cornerUv) { c.w = std::max(c.w, p.x); c.h = std::max(c.h, p.y); }
            c.w = std::max(c.w, Real(1e-6));
            c.h = std::max(c.h, Real(1e-6));
            charts.push_back(std::move(c));
        }
    }

    // Order charts by decreasing bounding-box area / max side for tight packing. The final
    // index tie-break makes this a strict total order, so the sorted permutation is unique and
    // does not depend on which sorting algorithm (or C++ library) breaks ties.
    std::vector<size_t> order(charts.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        Real ma = std::max(charts[a].w, charts[a].h);
        Real mb = std::max(charts[b].w, charts[b].h);
        if (ma != mb) return ma > mb;
        Real areaA = charts[a].w * charts[a].h;
        Real areaB = charts[b].w * charts[b].h;
        if (areaA != areaB) return areaA > areaB;
        return a < b;
    });

    const int atlasW = int(std::max<uint32_t>(settings.width, 16));
    const int atlasH = int(std::max<uint32_t>(settings.height, 16));
    const int gutter = int(settings.gutter);

    // Compute upper bound on scale from total chart bounding-box area.
    double sumArea = 0.0;
    double maxDim = 1e-6;
    for (const Chart& ch : charts) {
        sumArea += double(ch.w) * double(ch.h);
        maxDim = std::max(maxDim, double(std::max(ch.w, ch.h)));
    }
    double usableW = std::max(1.0, double(atlasW - gutter));
    double usableH = std::max(1.0, double(atlasH - gutter));
    double hi = std::min(std::sqrt(double(atlasW) * double(atlasH) / std::max(sumArea, 1e-12)),
                         std::max(usableW, usableH) / maxDim);
    double lo = 0.0;

    // Ensure hi actually fails (expand if needed).
    while (packRects(charts, order, hi, atlasW, atlasH, gutter, settings.allowRotation)) {
        lo = hi;
        hi *= 1.5;
        if (!(hi > 0) || hi > 1e9) break;  // also when a size is infinite or not a number
    }

    // Binary search largest fitting uniform scale.
    for (int iter = 0; iter < 22; ++iter) {
        double mid = 0.5 * (lo + hi);
        if (packRects(charts, order, mid, atlasW, atlasH, gutter, settings.allowRotation)) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    // Final placement at best verified scale `lo`.
    res.fits = lo > 0.0;
    if (!res.fits) lo = 1e-4;
    packRects(charts, order, lo, atlasW, atlasH, gutter, settings.allowRotation);

    const int uvIdx = mesh.requireAttribute(attr::kUv, 2);
    auto& uvAttr = mesh.corner[uvIdx];
    const Real invW = Real(1) / Real(atlasW);
    const Real invH = Real(1) / Real(atlasH);
    const Real halfGutter = Real(0.5) * Real(gutter);

    double coveredArea = 0.0;
    for (const Chart& ch : charts) {
        for (size_t i = 0; i < ch.tris.size(); ++i) {
            Index t = ch.tris[i];
            Vec2 outUv[3];
            for (int k = 0; k < 3; ++k) {
                Vec2 lv = ch.cornerUv[i * 3 + k];
                Real ux = lv.x * Real(lo);
                Real uy = lv.y * Real(lo);
                if (ch.rotated) {
                    // 90-degree CCW rotation inside [0, h*lo] x [0, w*lo] preserves triangle orientation!
                    Real rx = ch.h * Real(lo) - uy;
                    Real ry = ux;
                    ux = rx;
                    uy = ry;
                }
                Real fu = (Real(ch.px) + halfGutter + ux) * invW;
                Real fv = (Real(ch.py) + halfGutter + uy) * invH;
                fu = std::clamp(fu, Real(0), Real(1));
                fv = std::clamp(fv, Real(0), Real(1));
                outUv[k] = {fu, fv};
                Real* dst = uvAttr.at(t, uint32_t(k));
                dst[0] = fu;
                dst[1] = fv;
            }
            coveredArea += double(triangleArea(outUv[0], outUv[1], outUv[2]));
        }
    }

    auto [maxSt, meanSt] = measureStretch(mesh);
    res.charts = static_cast<uint32_t>(charts.size());
    size_t mapped = 0;
    for (const Chart& ch : charts) mapped += ch.tris.size();
    res.mappedTriangles = Index(mapped);
    res.fillRatio = Real(std::clamp(coveredArea, 0.0, 1.0));
    res.maxStretch = maxSt;
    res.meanStretch = meanSt;
    res.seconds = platform::nowSeconds() - t0;
    return res;
}

}  // namespace optima
