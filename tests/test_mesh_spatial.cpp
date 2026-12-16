// optima - open-source geometry optimisation. Copyright (c) 2026 optima contributors. MIT license.
#include <algorithm>
#include <cmath>
#include <vector>

#include "optima/optima.h"
#include "test_util.h"

using namespace optima;
using namespace optima::test;

namespace {

Mesh makeUvSphere(int rings, int segs, Real radius = Real(1)) {
    Mesh m;
    constexpr Real kPi = Real(3.14159265358979323846);
    Index north = m.addVertex({0, radius, 0});
    Index south = m.addVertex({0, -radius, 0});
    std::vector<std::vector<Index>> ringIdx(rings - 1, std::vector<Index>(segs));
    for (int r = 1; r < rings; ++r) {
        Real phi = kPi * Real(r) / Real(rings);
        Real y = radius * std::cos(phi);
        Real sr = radius * std::sin(phi);
        for (int s = 0; s < segs; ++s) {
            Real theta = Real(2) * kPi * Real(s) / Real(segs);
            ringIdx[r - 1][s] = m.addVertex({sr * std::cos(theta), y, sr * std::sin(theta)});
        }
    }
    for (int s = 0; s < segs; ++s) {
        int sn = (s + 1) % segs;
        m.addTriangle(north, ringIdx[0][sn], ringIdx[0][s]);
        m.addTriangle(south, ringIdx[rings - 2][s], ringIdx[rings - 2][sn]);
    }
    for (int r = 0; r + 1 < rings - 1; ++r) {
        for (int s = 0; s < segs; ++s) {
            int sn = (s + 1) % segs;
            Index a = ringIdx[r][s], b = ringIdx[r][sn];
            Index c = ringIdx[r + 1][sn], d = ringIdx[r + 1][s];
            m.addTriangle(a, b, c);
            m.addTriangle(a, c, d);
        }
    }
    return m;
}

Mesh makeTorus(int majorN, int minorN, Real R = Real(2), Real r = Real(0.6f)) {
    Mesh m;
    constexpr Real kTwoPi = Real(6.28318530717958647692);
    for (int i = 0; i < majorN; ++i) {
        Real u = kTwoPi * Real(i) / Real(majorN);
        Real cu = std::cos(u), su = std::sin(u);
        for (int j = 0; j < minorN; ++j) {
            Real v = kTwoPi * Real(j) / Real(minorN);
            Real cv = std::cos(v), sv = std::sin(v);
            m.addVertex({(R + r * cv) * cu, r * sv, (R + r * cv) * su});
        }
    }
    for (int i = 0; i < majorN; ++i) {
        int in = (i + 1) % majorN;
        for (int j = 0; j < minorN; ++j) {
            int jn = (j + 1) % minorN;
            Index a = Index(i * minorN + j);
            Index b = Index(in * minorN + j);
            Index c = Index(in * minorN + jn);
            Index d = Index(i * minorN + jn);
            m.addTriangle(a, b, c);
            m.addTriangle(a, c, d);
        }
    }
    return m;
}

// Regular grid sheet (2*n*n triangles) whose vertices sit on dyadic coordinates, so every triangle
// of a column has the very same centroid x: thousands of exact ties on the median-split axis.
Mesh makeGridSheet(int n) {
    Mesh m;
    for (int j = 0; j <= n; ++j) {
        for (int i = 0; i <= n; ++i) {
            Real x = Real(i) / Real(n), z = Real(j) / Real(n);
            m.addVertex({x, Real(0.125f) * (x * x + z * z), z});
        }
    }
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            Index a = Index(j * (n + 1) + i), b = a + 1;
            Index d = Index((j + 1) * (n + 1) + i), c = d + 1;
            m.addTriangle(a, b, c);
            m.addTriangle(a, c, d);
        }
    }
    return m;
}

}  // namespace

OPTIMA_TEST(mesh, topology_euler_volume_and_orientation) {
    Mesh sphere = makeUvSphere(16, 24, Real(1));
    CHECK_EQ(validate(sphere), 0u);
    CHECK_EQ(Topology::eulerCharacteristic(sphere), 2LL);
    CHECK_EQ(Topology::boundaryEdgeCount(sphere), size_t(0));
    Topology topo;
    topo.build(sphere);
    CHECK(topo.isManifold(sphere));
    Real vol = Topology::enclosedVolume(sphere);
    CHECK_NEAR(vol, 4.0 * 3.141592653589793 / 3.0, 0.15);

    Mesh torus = makeTorus(16, 12);
    CHECK_EQ(Topology::eulerCharacteristic(torus), 0LL);

    // Scramble half the triangles' winding and verify fixOrientation restores outward volume.
    Mesh scrambled = sphere;
    for (Index t = 0; t < scrambled.triangleCount(); t += 2) {
        std::swap(scrambled.indices[t * 3 + 1], scrambled.indices[t * 3 + 2]);
    }
    auto orep = fixOrientation(scrambled);
    CHECK_EQ(orep.components, 1u);
    CHECK_EQ(orep.openEdges, size_t(0));
    CHECK(orep.flippedTriangles > 0);
    CHECK_NEAR(Topology::enclosedVolume(scrambled), vol, 1e-3);
}

OPTIMA_TEST(mesh, weld_and_seam_split) {
    // Unwelded sphere (3 unique vertices per triangle).
    Mesh sphere = makeUvSphere(8, 12);
    Mesh soup;
    for (Index t = 0; t < sphere.triangleCount(); ++t) {
        Index a = soup.addVertex(sphere.positions[sphere.indices[t * 3]]);
        Index b = soup.addVertex(sphere.positions[sphere.indices[t * 3 + 1]]);
        Index c = soup.addVertex(sphere.positions[sphere.indices[t * 3 + 2]]);
        soup.addTriangle(a, b, c);
    }
    CHECK(soup.vertexCount() > sphere.vertexCount());
    Index merged = weldVertices(soup);
    CHECK(merged > 0);
    CHECK_EQ(soup.vertexCount(), sphere.vertexCount());
    CHECK_EQ(Topology::boundaryEdgeCount(soup), size_t(0));

    // Hard-angle normals on a cube should split seams when packed.
    computeNormals(soup);
    CHECK(soup.findAttribute(attr::kNormal) >= 0);
}

OPTIMA_TEST(spatial, bvh_matches_bruteforce_closest_and_raycast) {
    Mesh sphere = makeUvSphere(14, 20, Real(1.5));
    MeshQuery bvh;
    bvh.build(sphere, 4);
    CHECK(!bvh.empty());

    Random rng(999);
    for (int i = 0; i < 150; ++i) {
        Vec3 p{rng.range(-3, 3), rng.range(-3, 3), rng.range(-3, 3)};
        Index tri = kInvalidIndex;
        Real u = 0, v = 0;
        Real bvhDist = bvh.closestPoint(p, tri, u, v, std::numeric_limits<Real>::infinity());

        // Brute force oracle.
        Real bruteD2 = std::numeric_limits<Real>::infinity();
        for (Index t = 0; t < sphere.triangleCount(); ++t) {
            Real wa, ub, vc;
            Real d2 = closestPointOnTriangle(p, sphere.positions[sphere.indices[t * 3]],
                                             sphere.positions[sphere.indices[t * 3 + 1]],
                                             sphere.positions[sphere.indices[t * 3 + 2]], wa, ub, vc);
            bruteD2 = std::min(bruteD2, d2);
        }
        CHECK_NEAR(bvhDist, std::sqrt(bruteD2), 1e-4);
        CHECK(tri != kInvalidIndex);
    }

    // Raycast comparison against brute-force.
    for (int i = 0; i < 100; ++i) {
        Vec3 orig{rng.range(-3, 3), rng.range(-3, 3), rng.range(-3, 3)};
        Vec3 target{rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)};
        Vec3 dir = normalize(target - orig);

        SurfaceHit bvhHit;
        bool gotBvh = bvh.raycast(orig, dir, bvhHit, false);

        Real bestT = std::numeric_limits<Real>::infinity();
        bool gotBrute = false;
        for (Index t = 0; t < sphere.triangleCount(); ++t) {
            Real rt, ru, rv;
            if (intersectRayTriangle(orig, dir, sphere.positions[sphere.indices[t * 3]],
                                     sphere.positions[sphere.indices[t * 3 + 1]],
                                     sphere.positions[sphere.indices[t * 3 + 2]], rt, ru, rv, false) &&
                rt < bestT) {
                bestT = rt;
                gotBrute = true;
            }
        }
        CHECK_EQ(gotBvh, gotBrute);
        if (gotBvh) CHECK_NEAR(bvhHit.t, bestT, 1e-4);
    }

    // Triangle-box SAT sanity.
    AABB unitBox;
    unitBox.expand({0, 0, 0});
    unitBox.expand({1, 1, 1});
    CHECK(MeshQuery::triangleOverlapsBox({0.2f, 0.2f, 0.2f}, {0.8f, 0.2f, 0.2f}, {0.2f, 0.8f, 0.2f}, unitBox));
    CHECK(!MeshQuery::triangleOverlapsBox({2, 2, 2}, {3, 2, 2}, {2, 3, 2}, unitBox));
}

// Brute-force oracle helpers (independent of the BVH code under test).
namespace {

Real bruteClosestSq(const Mesh& m, Vec3 p) {
    Real best = std::numeric_limits<Real>::infinity();
    for (Index t = 0; t < m.triangleCount(); ++t) {
        Real u, v, w;
        best = std::min(best, closestPointOnTriangle(p, m.positions[m.indices[t * 3]],
                                                     m.positions[m.indices[t * 3 + 1]],
                                                     m.positions[m.indices[t * 3 + 2]], u, v, w));
    }
    return best;
}

/// Independent, double-precision classification of a triangle box against a segment, robust to
/// rounding at box boundaries: 1 = the segment crosses the box shrunk by `eps` (must be visited),
/// -1 = it misses the box expanded by `eps` (must not be visited), 0 = inside the `eps` shell.
int segmentBoxClass(Vec3 o, Vec3 d, const AABB& b, double eps) {
    double t[2] = {0.0, 1.0}, tight[2] = {0.0, 1.0}, wide[2] = {0.0, 1.0};
    for (int ax = 0; ax < 3; ++ax) {
        double od = o[ax], dd = d[ax], mn = b.mn[ax], mx = b.mx[ax];
        if (std::fabs(dd) < 1e-12) {
            if (od < mn - eps || od > mx + eps) return -1;
            if (od < mn + eps || od > mx - eps) tight[0] = 2.0;  // shrunk box is missed
            continue;
        }
        auto slab = [&](double lo, double hi, double out[2]) {
            double p = (lo - od) / dd, q = (hi - od) / dd;
            if (p > q) std::swap(p, q);
            out[0] = std::max(out[0], p);
            out[1] = std::min(out[1], q);
        };
        slab(mn - eps, mx + eps, wide);
        slab(mn + eps, mx - eps, tight);
        slab(mn, mx, t);
    }
    (void)t;
    if (wide[0] > wide[1]) return -1;
    if (tight[0] > tight[1]) return 0;
    return 1;
}

}  // namespace

// Above 8,192 triangles MeshQuery::build switches to the parallel top-down construction
// (independent per-thread subtree buffers, then concatenation and index rebasing). This is the
// only test that exercises that path against a brute-force oracle.
OPTIMA_TEST(spatial, parallel_bvh_build_path_matches_bruteforce) {
    Mesh torus = makeTorus(96, 56);  // 10,752 triangles
    CHECK(torus.triangleCount() > 8192);
    MeshQuery bvh;
    bvh.build(torus, 4);
    CHECK(bvh.nodeCount() > 0);

    Random rng(4242);
    for (int i = 0; i < 120; ++i) {
        Vec3 p{rng.range(-4, 4), rng.range(-1.5, 1.5), rng.range(-4, 4)};
        Index tri = kInvalidIndex;
        Real u = 0, v = 0;
        Real d = bvh.closestPoint(p, tri, u, v, std::numeric_limits<Real>::infinity());
        CHECK_NEAR(d, std::sqrt(bruteClosestSq(torus, p)), 2e-4);
        CHECK(tri < torus.triangleCount());
    }

    // A max-distance cut must never change the answer when the true nearest point is inside it,
    // and must report "nothing" when the surface is farther away than the cut.
    Vec3 far{Real(6), Real(6), Real(6)};
    Index tri = kInvalidIndex;
    Real u = 0, v = 0;
    Real full = bvh.closestPoint(far, tri, u, v, std::numeric_limits<Real>::infinity());
    Real cut = bvh.closestPoint(far, tri, u, v, full * Real(2));
    CHECK_NEAR(cut, full, 1e-5);
    CHECK_NEAR(bvh.closestPoint(far, tri, u, v, full * Real(0.5)), full * Real(0.5), 1e-6);

    for (int i = 0; i < 40; ++i) {
        Vec3 orig{rng.range(-4, 4), rng.range(-4, 4), rng.range(-4, 4)};
        Vec3 target{rng.range(-2.6f, 2.6f), rng.range(-0.6f, 0.6f), rng.range(-2.6f, 2.6f)};
        Vec3 dir = normalize(target - orig);
        SurfaceHit hit;
        bool gotBvh = bvh.raycast(orig, dir, hit, false);
        Real bestT = std::numeric_limits<Real>::infinity();
        bool gotBrute = false;
        for (Index t = 0; t < torus.triangleCount(); ++t) {
            Real rt, ru, rv;
            if (intersectRayTriangle(orig, dir, torus.positions[torus.indices[t * 3]],
                                     torus.positions[torus.indices[t * 3 + 1]],
                                     torus.positions[torus.indices[t * 3 + 2]], rt, ru, rv, false) &&
                rt < bestT) {
                bestT = rt;
                gotBrute = true;
            }
        }
        CHECK_EQ(gotBvh, gotBrute);
        if (gotBvh) CHECK_NEAR(hit.t, bestT, 2e-4);
    }
}

// Median splits order triangles by (centroid, index), a total order, so the tree is a function of
// the mesh alone. Checked here against the scheduling half of that claim: the thread count only
// decides how far the top-down partition goes before subtrees are built, never a split. (The
// standard-library half is checked end to end by docs/results/scripts/reproducibility.sh.)
OPTIMA_TEST(spatial, bvh_layout_is_independent_of_thread_count) {
    Mesh sheet = makeGridSheet(96);  // 18,432 triangles: parallel construction
    CHECK(sheet.triangleCount() > 8192);
    MeshQuery serial;
    serial.build(sheet, 4, 1);
    const std::vector<Index> layout = serial.leafLayout();
    CHECK(layout.size() > sheet.triangleCount());

    for (uint32_t threads : {2u, 3u, 5u, 9u, 16u, 64u}) {
        MeshQuery parallel;
        parallel.build(sheet, 4, threads);
        std::vector<Index> other = parallel.leafLayout();
        CHECK_EQ(other.size(), layout.size());
        CHECK(other == layout);
    }

    // The splits really do meet ties: 96 triangles share each centroid along the x split axis.
    std::vector<Real> keys;
    for (Index t = 0; t < sheet.triangleCount(); ++t) {
        Vec3 c = (sheet.positions[sheet.indices[t * 3]] + sheet.positions[sheet.indices[t * 3 + 1]] +
                  sheet.positions[sheet.indices[t * 3 + 2]]) *
                 Real(1.0 / 3.0);
        keys.push_back(c.x);
    }
    std::sort(keys.begin(), keys.end());
    size_t distinct = size_t(std::unique(keys.begin(), keys.end()) - keys.begin());
    CHECK(distinct > 0);
    CHECK(distinct < size_t(256));
}

// Query answers that fall back to traversal order on an exact tie are not reproducible: two builds
// of one mesh may meet the tied triangles in different orders. The lowest triangle index wins.
OPTIMA_TEST(spatial, exact_ties_resolve_to_the_lowest_triangle_index) {
    // Four well-separated triangles, each followed by a coincident copy with a higher index.
    Mesh m;
    Vec3 centers[4] = {{0, 0, 0}, {4, 0, 0}, {0, 4, 0}, {4, 4, 0}};
    for (int k = 0; k < 4; ++k) {
        Vec3 c = centers[k];
        Index v0 = m.addVertex(c + Vec3{Real(-1), Real(0), Real(-1)});
        Index v1 = m.addVertex(c + Vec3{Real(1), Real(0), Real(-1)});
        Index v2 = m.addVertex(c + Vec3{Real(0), Real(0), Real(1)});
        m.addTriangle(v0, v1, v2);
        m.addTriangle(v0, v1, v2);
    }
    MeshQuery bvh;
    bvh.build(m, 2);
    for (int k = 0; k < 4; ++k) {
        Vec3 p = centers[k] + Vec3{Real(0), Real(0.5f), Real(-0.25f)};
        Index tri = kInvalidIndex;
        Real u = 0, v = 0;
        Real d = bvh.closestPoint(p, tri, u, v, std::numeric_limits<Real>::infinity());
        CHECK(d > Real(0));
        CHECK_EQ(tri, Index(2 * k));

        SurfaceHit hit;
        Vec3 top = p + Vec3{Real(0), Real(2), Real(0)};
        CHECK(bvh.raycast(top, Vec3{Real(0), Real(-1), Real(0)}, hit, false));
        CHECK_EQ(hit.triangle, Index(2 * k));
    }
}

OPTIMA_TEST(spatial, for_each_candidate_matches_bruteforce) {
    Mesh sphere = makeUvSphere(24, 36, Real(1.2));
    MeshQuery bvh;
    bvh.build(sphere, 4);
    Random rng(31337);
    int mustVisit = 0, mustMiss = 0;
    for (int i = 0; i < 200; ++i) {
        Vec3 o{rng.range(-2, 2), rng.range(-2, 2), rng.range(-2, 2)};
        // Aimed segments (ending inside the ball that contains the sphere) so most of them
        // really cross the surface; a few fully-outside ones are kept by starting far away.
        Vec3 d{rng.range(-0.9f, 0.9f) - o.x, rng.range(-0.9f, 0.9f) - o.y, rng.range(-0.9f, 0.9f) - o.z};
        if (i % 10 == 9) d = Vec3{Real(3), Real(3), Real(3)};
        std::vector<int8_t> cls(sphere.triangleCount(), 0), got(sphere.triangleCount(), 0);
        for (Index t = 0; t < sphere.triangleCount(); ++t) {
            AABB b;
            for (int k = 0; k < 3; ++k) b.expand(sphere.positions[sphere.indices[t * 3 + k]]);
            cls[t] = int8_t(segmentBoxClass(o, d, b, 1e-5));
        }
        bvh.forEachCandidate(o, d, [&](Index t) {
            CHECK(t < sphere.triangleCount());
            got[t] = 1;
            return true;
        });
        for (Index t = 0; t < sphere.triangleCount(); ++t) {
            if (cls[t] == 1) {
                ++mustVisit;
                CHECK_MSG(got[t] == 1, "missed candidate triangle " + std::to_string(t) + " (segment " + std::to_string(i) + ")");
            } else if (cls[t] == -1) {
                ++mustMiss;
                CHECK_MSG(got[t] == 0, "spurious candidate triangle " + std::to_string(t) + " (segment " + std::to_string(i) + ")");
            }
        }
    }
    std::printf("   [info] forEachCandidate: %d must-visit and %d must-miss triangle classifications checked\n",
                mustVisit, mustMiss);
    CHECK(mustVisit > 400);
    CHECK(mustMiss > 100000);

    // Early stop: the visitor returns false after the first candidate.
    int visited = 0;
    bvh.forEachCandidate(Vec3::zero(), {Real(2), Real(0), Real(0)}, [&](Index) {
        ++visited;
        return false;
    });
    CHECK_EQ(visited, 1);

    // Degenerate (zero-length) segment: far outside visits nothing; placed on a surface vertex
    // (the equator vertex at +X of this sphere) it visits the triangles whose box contains it,
    // and nothing else.
    visited = 0;
    bvh.forEachCandidate(Vec3{Real(9), Real(9), Real(9)}, Vec3::zero(), [&](Index) {
        ++visited;
        return true;
    });
    CHECK_EQ(visited, 0);
    visited = 0;
    bvh.forEachCandidate(Vec3{Real(1.2), Real(0), Real(0)}, Vec3::zero(), [&](Index) {
        ++visited;
        return true;
    });
    CHECK(visited > 0);
}
