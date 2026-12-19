// optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <functional>
#include <limits>
#include <set>
#include <numeric>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "optima/optima.h"
#include "test_util.h"

using namespace optima;
using namespace optima::test;

namespace {

Mesh makeDenseSphere(int rings, int segs, Real radius = Real(1)) {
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
    computeNormals(m);
    int ui = m.requireAttribute(attr::kUv, 2);
    int ci = m.requireAttribute(attr::kColor, 4);
    for (Index t = 0; t < m.triangleCount(); ++t) {
        for (uint32_t k = 0; k < 3; ++k) {
            Vec3 p = normalize(m.positions[m.indices[t * 3 + k]]);
            Real* uv = m.corner[ui].at(t, k);
            uv[0] = Real(0.5) + std::atan2(p.z, p.x) / (Real(2) * kPi);
            uv[1] = Real(0.5) - std::asin(std::clamp(p.y, Real(-1), Real(1))) / kPi;
            Real* col = m.corner[ci].at(t, k);
            col[0] = p.x * Real(0.5) + Real(0.5);
            col[1] = p.y * Real(0.5) + Real(0.5);
            col[2] = p.z * Real(0.5) + Real(0.5);
            col[3] = Real(1);
        }
    }
    return m;
}

}  // namespace

OPTIMA_TEST(pipeline, simplify_ratio_deviation_locks_and_symmetry) {
    Mesh sphere = makeDenseSphere(20, 32, Real(1));
    MeshQuery origQ;
    origQ.build(sphere);

    // 1. Ratio target (50%)
    SimplifySettings s1;
    s1.useTriangleRatio = true;
    s1.triangleRatio = Real(0.25);
    Mesh out1;
    auto r1 = simplify(sphere, out1, s1);
    CHECK_EQ(validate(out1), 0u);
    // No degenerate output: every triangle has positive area and a sane quality
    // (4*sqrt(3)*area / sum of squared edge lengths; 1 = equilateral).
    {
        Real worstQ = Real(1), minArea = std::numeric_limits<Real>::infinity();
        for (Index t = 0; t < out1.triangleCount(); ++t) {
            Vec3 a = out1.positions[out1.indices[t * 3]];
            Vec3 b = out1.positions[out1.indices[t * 3 + 1]];
            Vec3 c = out1.positions[out1.indices[t * 3 + 2]];
            Real area = triangleArea(a, b, c);
            Real l2 = distance(a, b) * distance(a, b) + distance(b, c) * distance(b, c) + distance(c, a) * distance(c, a);
            worstQ = std::min(worstQ, Real(6.92820323) * area / l2);
            minArea = std::min(minArea, area);
        }
        std::printf("   [info] ratio 0.25: min triangle area %.3e, worst quality %.4f, sampled Hausdorff %.4f\n",
                    double(minArea), double(worstQ), double(sampledHausdorff(out1, origQ)));
        CHECK(minArea > Real(0));
        CHECK(worstQ > Real(1e-3));
    }
    CHECK(r1.trianglesAfter <= r1.trianglesBefore / 3);
    CHECK(r1.collapses > 0);
    CHECK_EQ(r1.origin.size(), size_t(out1.vertexCount()));
    Real haus = sampledHausdorff(out1, origQ);
    CHECK(haus < Real(0.08));

    // 2. Exact deviation target stops cleanly within budget
    SimplifySettings s2;
    s2.useTriangleRatio = false;
    s2.useMaxDeviation = true;
    s2.maxDeviation = Real(0.01);
    s2.deviationMode = DeviationMode::Exact;
    Mesh out2;
    auto r2 = simplify(sphere, out2, s2);
    CHECK_EQ(validate(out2), 0u);
    CHECK(r2.trianglesAfter < r2.trianglesBefore);
    CHECK(r2.maxDeviation <= Real(0.0101));
    // maxDeviation bounds the measured points (collapse targets and centroids), not every point of
    // the surface: record how the true sampled distance compares, and bound it.
    Real h2 = sampledHausdorff(out2, origQ);
    std::printf("   [info] exact maxDeviation=0.01: reported %.4f, sampled Hausdorff %.4f, %u -> %u tris\n",
                double(r2.maxDeviation), double(h2), r2.trianglesBefore, r2.trianglesAfter);
    CHECK(h2 <= Real(0.04));

    // 3. Vertex locks are respected
    VertexInfluence infl;
    infl.locks.assign(sphere.vertexCount(), 0);
    infl.locks[0] = 1;  // lock north pole
    infl.locks[1] = 1;  // lock south pole
    SimplifySettings s3;
    s3.useTriangleRatio = true;
    s3.triangleRatio = Real(0.3);
    Mesh out3;
    auto r3 = simplify(sphere, out3, s3, &infl);
    bool foundNorth = false, foundSouth = false;
    for (Index v = 0; v < out3.vertexCount(); ++v) {
        if (r3.origin[v] == 0) { foundNorth = true; CHECK_NEAR(out3.positions[v].y, 1.0, 1e-5); }
        if (r3.origin[v] == 1) { foundSouth = true; CHECK_NEAR(out3.positions[v].y, -1.0, 1e-5); }
    }
    CHECK(foundNorth && foundSouth);

    // 4. Symmetry mode preserves X-symmetry
    SimplifySettings s4;
    s4.useTriangleRatio = true;
    s4.triangleRatio = Real(0.4);
    s4.symmetry.keep = true;
    s4.symmetry.autoDetect = true;
    Mesh out4;
    simplify(sphere, out4, s4);
    CHECK_EQ(validate(out4), 0u);
    CHECK(out4.triangleCount() < sphere.triangleCount());
}

OPTIMA_TEST(pipeline, remesh_watertight_manifold) {
    Mesh sphere = makeDenseSphere(16, 24, Real(1));
    // Punch a small hole by removing 2 triangles to verify hole-filling remesher closes it.
    sphere.indices.resize(sphere.indices.size() - 6);
    for (auto& a : sphere.corner) a.resizeFor(sphere.triangleCount());
    CHECK(Topology::boundaryEdgeCount(sphere) > 0);

    RemeshSettings rs;
    rs.onScreenSize = 28;
    rs.holeFilling = HoleFilling::Medium;
    rs.geometricalAccuracy = Real(0.75);
    Mesh remeshed;
    auto rr = remesh(sphere, remeshed, rs);
    CHECK(rr.trianglesExtracted > 0);
    CHECK(rr.trianglesAfterReduction > 0);
    CHECK_EQ(validate(remeshed), 0u);
    CHECK_EQ(Topology::boundaryEdgeCount(remeshed), size_t(0));
    CHECK(Topology::enclosedVolume(remeshed) > Real(2.0));
}

// The new surface must lie on the old one, not around it: every voxel the surface touches is solid, and for long
// what came out was a quarter of a voxel too large everywhere.
OPTIMA_TEST(pipeline, remeshing_does_not_inflate) {
    Mesh lumpy = makeDenseSphere(64, 96, Real(1));
    for (Vec3& p : lumpy.positions) p = p * Real(1 + 0.15 * fp::sin(5.0 * p.x) * fp::sin(6.0 * p.y + 1) * fp::sin(4.0 * p.z));
    for (const Mesh& m : {makeDenseSphere(64, 96, Real(1)), lumpy}) {
        MeshQuery query;
        query.build(m);
        RemeshSettings rs;
        rs.onScreenSize = 80;
        Mesh out;
        const RemeshResult r = remesh(m, out, rs);
        double mean = 0;
        for (Index t = 0; t < out.triangleCount(); ++t) {
            const Index* c = &out.indices[size_t(t) * 3];
            mean += double(query.distanceToPoint((out.positions[c[0]] + out.positions[c[1]] + out.positions[c[2]]) * Real(1.0 / 3))) / out.triangleCount();
        }
        mean /= double(r.voxelSize);
        const double volume = double(Topology::enclosedVolume(out)) / double(Topology::enclosedVolume(m)) - 1;
        std::printf("   [info] remeshed: %u triangles, mean distance %.3f voxels, volume %+.2f%%\n", out.triangleCount(), mean, volume * 100);
        CHECK(mean < 0.1);
        CHECK(std::fabs(volume) < 0.01);
        CHECK(out.triangleCount() < 2200);
        CHECK_EQ(Topology::boundaryEdgeCount(out), size_t(0));
    }
}

OPTIMA_TEST(pipeline, atlas_mapping_and_bakers) {
    Mesh high = makeDenseSphere(16, 24, Real(1));
    Mesh low;
    SimplifySettings ss;
    ss.useTriangleRatio = true;
    ss.triangleRatio = Real(0.25);
    simplify(high, low, ss);

    AtlasSettings as;
    as.width = 128;
    as.height = 128;
    as.gutter = 2;
    as.mode = ChartMode::Regenerate;
    auto ar = generateAtlas(low, as);
    CHECK(ar.charts > 0);
    CHECK(ar.fillRatio > Real(0.15));
    CHECK(std::isfinite(ar.maxStretch));
    CHECK(ar.meanStretch < Real(2.0));

    MeshQuery highQ;
    highQ.build(high);
    MappingImage map(128, 128);
    buildMappingImage(low, high, highQ, {}, map);
    CHECK(map.mappedCount() > 1000);

    BakeSettings bs;
    bs.dilation = 2;
    bs.fill = FillMode::Interpolate;

    // 1. Tangent-space normal map
    Image normalMap;
    CHECK(bakeNormals(high, low, map, bs, normalMap));
    CHECK_EQ(normalMap.width, 128u);
    CHECK_EQ(normalMap.channels, 4u);
    // Check average blue channel > 0.7 (normals mostly point along +Z in tangent space).
    double blueSum = 0.0;
    for (uint32_t y = 0; y < 128; ++y) {
        for (uint32_t x = 0; x < 128; ++x) {
            Real px[4];
            normalMap.texelClamped(int(x), int(y), px);
            blueSum += px[2];
        }
    }
    CHECK(blueSum / (128.0 * 128.0) > 0.75);

    // 2. Ambient occlusion (convex sphere has ~1.0 AO everywhere)
    Image aoMap;
    CHECK(bakeAmbientOcclusion(high, highQ, map, 16, Real(0.5), bs, aoMap));
    double aoSum = 0.0;
    for (uint32_t y = 0; y < 128; ++y)
        for (uint32_t x = 0; x < 128; ++x) {
            Real px[4];
            aoMap.texelClamped(int(x), int(y), px);
            aoSum += px[0];
        }
    CHECK(aoSum / (128.0 * 128.0) > 0.85);

    // 3. Vertex colors & color texture bake
    Image vcolMap;
    CHECK(bakeVertexColors(high, map, bs, vcolMap));
    CHECK_EQ(vcolMap.width, 128u);

    Image srcTex(32, 32, 4, Image::SampleType::UInt8);
    for (uint32_t y = 0; y < 32; ++y)
        for (uint32_t x = 0; x < 32; ++x) {
            Real px[4] = {Real(0.8), Real(0.2), Real(0.4), Real(1)};
            srcTex.setTexel(int(x), int(y), px);
        }
    Image colMap;
    CHECK(bakeColor(high, srcTex, map, bs, colMap));
    CHECK_EQ(colMap.width, 128u);
}

// A regenerated chart is projected along the area-weighted normal of the faces it keeps, and every
// kept face has to lie inside the cone around exactly that normal. Testing faces against a running
// mean and keeping them up to 75 degrees away let a face end up almost perpendicular to its
// projection (stretch above 10 on a simplified test mesh). Every triangle must also end up in a
// chart, including any face ejected from a chart whose seed index is below its own.
OPTIMA_TEST(pipeline, atlas_regenerate_bounds_stretch_and_covers_every_triangle) {
    Mesh sphere = makeDenseSphere(32, 64, Real(1));
    Mesh bumpy = sphere;
    for (Vec3& p : bumpy.positions) {
        const Real r = Real(1) + Real(0.12) * std::sin(Real(9) * p.x) * std::cos(Real(7) * p.y) * std::sin(Real(8) * p.z);
        p = p * r;
    }

    AtlasSettings as;
    as.width = 256;
    as.height = 256;
    as.gutter = 2;
    as.mode = ChartMode::Regenerate;

    for (int variant = 0; variant < 4; ++variant) {
        Mesh source = (variant % 2 == 0) ? sphere : bumpy;
        if (variant >= 2) {
            Mesh low;
            SimplifySettings ss;
            ss.useTriangleRatio = true;
            ss.triangleRatio = Real(0.25);
            simplify(source, low, ss);
            source = low;
        }
        Mesh loose = source;
        const AtlasResult r = generateAtlas(loose, as);
        CHECK_EQ(r.mappedTriangles, loose.triangleCount());
        CHECK(r.charts > 0);
        CHECK(r.fillRatio > Real(0.15));
        std::printf("   [info] atlas variant %d: %u tris, %u charts, fill %.3f, max stretch %.3f\n", variant,
                    loose.triangleCount(), r.charts, double(r.fillRatio), double(r.maxStretch));
        CHECK(r.maxStretch < Real(0.5));

        // A requested stretch bound tightens the cone: never fewer charts, never more stretch.
        AtlasSettings tight = as;
        tight.maxStretch = Real(0.05);
        Mesh mesh2 = source;
        const AtlasResult r2 = generateAtlas(mesh2, tight);
        CHECK_EQ(r2.mappedTriangles, mesh2.triangleCount());
        CHECK(r2.charts >= r.charts);
        CHECK(r2.maxStretch <= r.maxStretch + Real(1e-4));
    }
}

OPTIMA_TEST(pipeline, lod_chain_and_thread_pool) {
    Mesh sphere = makeDenseSphere(16, 24, Real(1));
    SimplifySettings base;
    std::vector<LodLevel> levels = {{Real(0.5), 0, 0, 0}, {Real(0.25), 0, 0, 0}, {Real(0.1), 0, 0, 0}};
    auto chain = buildLodChain(sphere, base, levels);
    CHECK_EQ(chain.size(), size_t(3));
    CHECK(chain[0].info.trianglesAfter > chain[1].info.trianglesAfter);
    CHECK(chain[1].info.trianglesAfter > chain[2].info.trianglesAfter);

    // ThreadPool correctness & exception propagation.
    platform::ThreadPool pool(4);
    std::atomic<uint64_t> sum{0};
    pool.parallelFor(10000, 64, [&](uint64_t b, uint64_t e) {
        uint64_t local = 0;
        for (uint64_t i = b; i < e; ++i) local += i;
        sum.fetch_add(local, std::memory_order_relaxed);
    });
    CHECK_EQ(sum.load(), uint64_t(10000ULL * 9999ULL / 2ULL));

    bool caught = false;
    try {
        pool.parallelRegions(8, [](uint32_t i) {
            if (i == 5) throw std::runtime_error("expected worker error");
        });
    } catch (const std::runtime_error&) {
        caught = true;
    }
    CHECK(caught);

    // Platform JSON report parses back as valid JSON.
    std::string pjson = platformJson();
    Json pj;
    std::string err;
    CHECK(parseJson(pjson.c_str(), pjson.size(), pj, err));
    CHECK(pj.isObject());
}

// Which way green points decides whether bumps look raised or sunken in other tools.
OPTIMA_TEST(pipeline, normal_map_green_points_up_in_the_image) {
    // A unit square facing +Z whose image top is +Y, and a source whose normals lean towards +Y.
    Mesh low;
    low.positions = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}};
    low.addTriangle(0, 1, 2);
    low.addTriangle(0, 2, 3);
    Mesh high = low;
    const int ui = low.requireAttribute(attr::kUv, 2);
    const int ni = high.requireAttribute(attr::kNormal, 3);
    for (Index c = 0; c < 6; ++c) {
        const Vec3 p = low.positions[low.indices[c]];
        low.corner[ui].at(c / 3, c % 3)[0] = p.x;
        low.corner[ui].at(c / 3, c % 3)[1] = Real(1) - p.y;
        Real* n = high.corner[ni].at(c / 3, c % 3);
        n[0] = 0; n[1] = Real(0.6); n[2] = Real(0.8);
    }
    MeshQuery q;
    q.build(high);
    MappingImage map(16, 16);
    buildMappingImage(low, high, q, {}, map);
    for (bool flip : {false, true}) {
        BakeSettings bs;
        bs.flipGreen = flip;
        Image img;
        CHECK(bakeNormals(high, low, map, bs, img));
        Real px[4];
        img.texelClamped(8, 8, px);
        CHECK_NEAR(px[0], 0.5, 0.01);
        CHECK_NEAR(px[1], flip ? 0.2 : 0.8, 0.01);
        CHECK_NEAR(px[2], 0.9, 0.01);
    }
}

namespace {
/// A closed sphere with bumps and fine ripples: 4 * rings * (rings - 1) triangles.
Mesh detailedSphere(Index rings) {
    const Index segments = 2 * rings;
    Mesh m;
    m.addVertex({0, 0, 1});
    for (Index r = 1; r < rings; ++r) {
        for (Index s = 0; s < segments; ++s) {
            const double th = 3.14159265358979 * r / rings, ph = 2 * 3.14159265358979 * s / segments;
            const double d = 1 + 0.03 * fp::sin(23 * th) * fp::cos(19 * ph) + 0.01 * fp::sin(61 * th + 47 * ph);
            m.addVertex({Real(d * fp::sin(th) * fp::cos(ph)), Real(d * fp::sin(th) * fp::sin(ph)), Real(d * fp::cos(th))});
        }
    }
    const Index last = m.addVertex({0, 0, -1});
    auto at = [&](Index r, Index s) { return 1 + (r - 1) * segments + s % segments; };
    for (Index s = 0; s < segments; ++s) {
        m.addTriangle(0, at(1, s), at(1, s + 1));
        for (Index r = 1; r + 1 < rings; ++r) {
            m.addTriangle(at(r, s), at(r + 1, s), at(r + 1, s + 1));
            m.addTriangle(at(r, s), at(r + 1, s + 1), at(r, s + 1));
        }
        m.addTriangle(last, at(rings - 1, s + 1), at(rings - 1, s));
    }
    return m;
}
}  // namespace

// Edge ids are recycled. A vertex that still listed the old id of a removed edge used to act on the
// unrelated edge that had taken it over: vertices that are not neighbours were merged, and the queue
// lost valid edges until it ran dry far above the target. Both show on a detailed closed surface.
OPTIMA_TEST(pipeline, simplify_reaches_low_targets_and_keeps_the_topology) {
    const Mesh m = detailedSphere(112);
    CHECK_EQ(Topology::eulerCharacteristic(m), 2);
    for (Real ratio : {Real(0.25), Real(0.05), Real(0.01)}) {
        SimplifySettings ss;
        ss.triangleRatio = ratio;
        Mesh out;
        const auto r = simplify(m, out, ss);
        std::printf("   [info] %u tris, ratio %.2f: %u tris, Euler %lld\n", r.trianglesBefore, double(ratio),
                    r.trianglesAfter, Topology::eulerCharacteristic(out));
        CHECK(r.trianglesAfter <= ss.triangleTarget(m));
        CHECK_EQ(Topology::eulerCharacteristic(out), 2);
        CHECK_EQ(Topology::boundaryEdgeCount(out), size_t(0));
    }
}

namespace {
Mesh boxMesh(Real half, bool lid) {
    Mesh m;
    for (int i = 0; i < 8; ++i) m.addVertex({i & 1 ? half : -half, i & 2 ? half : -half, i & 4 ? half : -half});
    const Index q[6][4] = {{0, 2, 3, 1}, {0, 1, 5, 4}, {1, 3, 7, 5}, {3, 2, 6, 7}, {2, 0, 4, 6}, {4, 5, 7, 6}};
    for (int f = 0; f < (lid ? 6 : 5); ++f) {
        m.addTriangle(q[f][0], q[f][1], q[f][2]);
        m.addTriangle(q[f][0], q[f][2], q[f][3]);
    }
    return m;
}
}  // namespace

OPTIMA_TEST(pipeline, interior_removal_takes_only_what_cannot_be_reached) {
    const Mesh inner = boxMesh(Real(0.4), true);
    for (bool lid : {true, false}) {
        Mesh m = boxMesh(1, lid);
        CHECK(m.append(inner));
        const Index removed = removeInteriorTriangles(m, 64);
        CHECK_EQ(removed, lid ? 12u : 0u);
        CHECK_EQ(m.triangleCount(), lid ? 12u : 22u);
        CHECK_EQ(m.vertexCount(), lid ? 8u : 16u);
        if (lid) CHECK_NEAR(m.surfaceArea(), 24.0, 1e-4);
    }
    // Two overlapping boxes: the parts inside each other belong to triangles that also show outside.
    Mesh overlap = boxMesh(1, true);
    Mesh moved = boxMesh(1, true);
    for (Vec3& p : moved.positions) p += Vec3{Real(0.7), Real(0.6), Real(0.5)};
    CHECK(overlap.append(moved));
    CHECK_EQ(removeInteriorTriangles(overlap, 64), 0u);
}

OPTIMA_TEST(pipeline, remesh_keeps_boxes_solid) {
    Random rng(5);
    for (int i = 0; i < 24; ++i) {
        const Vec3 half{rng.range(Real(0.3), 2), rng.range(Real(0.3), 2), rng.range(Real(0.3), 2)};
        Mesh m = boxMesh(1, true), out;
        for (Vec3& p : m.positions) p = Vec3{p.x * half.x, p.y * half.y, p.z * half.z};
        RemeshSettings rs;
        rs.onScreenSize = 40;
        rs.holeFilling = HoleFilling(i % 4);
        remesh(m, out, rs);
        const double ratio = Topology::enclosedVolume(out) / (8.0 * half.x * half.y * half.z);
        CHECK_MSG(ratio > 0.8 && ratio < 1.2, "box " + std::to_string(i) + ": " + std::to_string(ratio));
    }
}

namespace {
/// A square of `n` x `n` quads in the plane z with "uv" over the whole image and "uv1" turned by a quarter, V downwards.
Mesh texturedSquare(int n, Real z, bool facingUp) {
    Mesh m;
    const int uv = m.requireAttribute(attr::kUv, 2), uv1 = m.requireAttribute(attr::kUv1, 2);
    for (int y = 0; y <= n; ++y) for (int x = 0; x <= n; ++x) m.addVertex({Real(x) / Real(n), Real(y) / Real(n), z});
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const Index a = Index(y * (n + 1) + x), b = a + 1, c = b + Index(n) + 1, d = a + Index(n) + 1;
            for (const std::array<Index, 3>& t : {std::array<Index, 3>{a, b, c}, {a, c, d}}) {
                const Index id = m.addTriangle(t[0], facingUp ? t[1] : t[2], facingUp ? t[2] : t[1]);
                for (Index k = 0; k < 3; ++k) {
                    const Vec3 at = m.positions[m.indices[id * 3 + k]];
                    Real *p = m.corner[size_t(uv)].at(id, k), *q = m.corner[size_t(uv1)].at(id, k);
                    p[0] = at.x;
                    p[1] = 1 - at.y;
                    q[0] = at.y;
                    q[1] = at.x;
                }
            }
        }
    }
    computeNormals(m);
    return m;
}

GltfAppearance::Image picture(uint32_t size, const std::function<std::array<Real, 4>(Real, Real)>& colourAt) {
    Image image(size, size, 4);
    for (uint32_t y = 0; y < size; ++y) {
        for (uint32_t x = 0; x < size; ++x) image.setTexel(int(x), int(y), colourAt((Real(x) + Real(0.5)) / Real(size), (Real(y) + Real(0.5)) / Real(size)).data());
    }
    GltfAppearance::Image kept;
    kept.properties = Json::object();
    std::vector<uint8_t> bytes;
    CHECK(saveImage(image, ImageFormat::PNG, {}, bytes, nullptr));
    kept.bytes = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
    return kept;
}

GltfAppearance lookFrom(const std::string& document, std::vector<GltfAppearance::Image> images) {
    Json root;
    std::string error;
    CHECK_MSG(parseJson(document.data(), document.size(), root, error), error);
    GltfAppearance look;
    look.materials = *root.find("materials");
    look.textures = root.find("textures") ? *root.find("textures") : Json::array();
    look.samplers = root.find("samplers") ? *root.find("samplers") : Json::array();
    look.images = std::move(images);
    return look;
}

/// The image of the combined materials that `reference` names, or an empty one.
Image combinedImage(const MeshLoadInfo& result, const Json* reference) {
    Image image;
    if (!reference) return image;
    const Json& texture = result.appearance->textures.items[size_t(reference->getNumber("index", 0))];
    const auto& bytes = *result.appearance->images[size_t(texture.getNumber("source", 0))].bytes;
    CHECK(loadImage(bytes.data(), bytes.size(), image, {}, nullptr));
    return image;
}

MeshLoadInfo combine(const Mesh& source, const GltfAppearance& look, Mesh& processed, uint32_t size) {
    MeshQuery query;
    query.build(source);
    MappingImage map(size, size);
    buildMappingImage(processed, source, query, {}, map);
    MeshLoadInfo result;
    std::string error;
    CHECK_MSG(bakeMaterials(source, look, query, map, {}, processed, result, error), error);
    return result;
}
}  // namespace

// What a viewer sees is the first triangle whose front a ray from outside meets, or either side of a two-sided one.
OPTIMA_TEST(pipeline, hidden_removal_changes_nothing_that_can_be_seen) {
    auto ball = [](int n, Vec3 at, Real radius) {
        Mesh m;
        for (int y = 0; y <= n; ++y) {
            for (int x = 0; x < 2 * n; ++x) {
                const Real a = Real(3.14159265) * Real(x) / Real(n), b = Real(3.14159265) * Real(y) / Real(n);
                m.addVertex(at + Vec3{fp::sin(b) * fp::cos(a), fp::sin(b) * fp::sin(a), fp::cos(b)} * radius);
            }
        }
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < 2 * n; ++x) {
                const Index a = Index(y * 2 * n + x), b = Index(y * 2 * n + (x + 1) % (2 * n)), c = a + Index(2 * n), d = b + Index(2 * n);
                if (y > 0) m.addTriangle(a, c, b);
                if (y < n - 1) m.addTriangle(b, c, d);
            }
        }
        return m;
    };
    // Balls that reach into each other, a small one inside, and a plate that cuts through.
    Mesh m = ball(24, {0, 0, 0}, 1);
    CHECK(m.append(ball(24, {Real(0.9), Real(0.2), 0}, Real(0.8))));
    CHECK(m.append(ball(8, {Real(0.1), 0, 0}, Real(0.3))));
    const Index outer = m.triangleCount() - 2 * 2 * 8 * 7;
    Mesh plate = texturedSquare(20, Real(0.1), true);
    plate.corner.clear();
    CHECK(m.append(plate));
    Mesh less = m;
    const Index removed = removeHiddenTriangles(less);
    CHECK_EQ(less.triangleCount() + removed, m.triangleCount());
    CHECK_MSG(removed > 224 + outer / 8, std::to_string(removed));  // all of the small ball, and what is inside of the others
    MeshQuery before, after;
    before.build(m);
    after.build(less);
    Random rng(3);
    int met = 0, changed = 0;
    for (int i = 0; i < 200000; ++i) {
        const Vec3 from = normalize(Vec3{rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)}) * 5, to{rng.range(-1, 2), rng.range(-1, 1), rng.range(-1, 1)};
        SurfaceHit a, b;
        const bool was = before.raycast(from, to - from, a, true), is = after.raycast(from, to - from, b, true);
        met += was;
        changed += was != is || (was && a.t != b.t);
    }
    CHECK(met > 50000);
    CHECK_EQ(changed, 0);
}

// A closed box with a slit of a hundredth of its height, finely divided walls inside and things standing about: what
// shows through the slit to a viewer close by stays.
OPTIMA_TEST(pipeline, hidden_removal_keeps_what_shows_through_a_slit) {
    Mesh m;
    const Real gap = Real(0.01), depth = Real(0.04);  // a tunnel, as through a wall
    for (const auto& [low, high] : {std::pair<Real, Real>{-1, -gap / 2}, {gap / 2, 1}}) {  // the front wall in two parts, thin boxes
        Mesh part = boxMesh(Real(0.5), true);
        for (Vec3& p : part.positions) p = {p.x * 2, -1 + (p.y + Real(0.5)) * depth, low + (p.z + Real(0.5)) * (high - low)};
        CHECK(m.append(part));
    }
    for (int side = 0; side < 5; ++side) {  // the other walls, seen from inside, each 60 x 60 quads
        Mesh wall = texturedSquare(60, 0, true);
        wall.corner.clear();
        for (Vec3& p : wall.positions) {
            const Vec3 q{p.x * 2 - 1, p.y * 2 - 1, Real(-1)};
            p = side == 0 ? Vec3{q.x, -q.z, q.y} : side == 1 ? Vec3{q.z, q.x, q.y} : side == 2 ? Vec3{-q.z, -q.x, q.y} : side == 3 ? Vec3{q.x, q.y, q.z} : Vec3{-q.x, q.y, -q.z};
        }
        CHECK(m.append(wall));
    }
    Random rng(11);
    for (int i = 0; i < 12; ++i) {
        Mesh thing = detailedSphere(16);
        const Vec3 at{rng.range(Real(-0.7), Real(0.7)), rng.range(Real(-0.6), Real(0.7)), rng.range(Real(-0.7), Real(0.7))};
        for (Vec3& p : thing.positions) p = at + p * Real(0.15);
        CHECK(m.append(thing));
    }
    Mesh less = m;
    const Index removed = removeHiddenTriangles(less);
    CHECK(removed > 0);
    MeshQuery before, after;
    before.build(m);
    after.build(less);
    int through = 0, changed = 0;
    for (int e = 0; e < 25; ++e) {
        const Vec3 eye{Real(e % 5 - 2) * Real(0.4), Real(-1.2), Real(e / 5 - 2) * Real(0.01)};
        for (int i = 0; i < 200; ++i) {
            for (int j = 0; j < 200; ++j) {  // toward points on the plane of the slit, and on
                const Vec3 at{Real(j) / 100 - 1, Real(-1) + depth, (Real(i) / 100 - 1) * gap};
                SurfaceHit a, b;
                if (!before.raycast(eye, at - eye, a, true) || a.t < Real(1.1)) continue;  // not through
                ++through;
                changed += !after.raycast(eye, at - eye, b, true) || a.t != b.t;
            }
        }
    }
    CHECK(through > 100000);
    CHECK_EQ(changed, 0);
}

// Small separate parts behind a slit: nothing joins them to what is seen, so they need a viewer of their own.
OPTIMA_TEST(pipeline, hidden_removal_keeps_small_parts_seen_through_a_slit) {
    Mesh m;
    const Real gap = Real(0.01), depth = Real(0.04);  // a tunnel, as through a wall
    for (const auto& [low, high] : {std::pair<Real, Real>{-1, -gap / 2}, {gap / 2, 1}}) {  // the front wall in two parts, thin boxes
        Mesh part = boxMesh(Real(0.5), true);
        for (Vec3& p : part.positions) p = {p.x * 2, -1 + (p.y + Real(0.5)) * depth, low + (p.z + Real(0.5)) * (high - low)};
        CHECK(m.append(part));
    }
    for (int side = 0; side < 5; ++side) {  // the other walls, seen from inside, each 60 x 60 quads
        Mesh wall = texturedSquare(60, 0, true);
        wall.corner.clear();
        for (Vec3& p : wall.positions) {
            const Vec3 q{p.x * 2 - 1, p.y * 2 - 1, Real(-1)};
            p = side == 0 ? Vec3{q.x, -q.z, q.y} : side == 1 ? Vec3{q.z, q.x, q.y} : side == 2 ? Vec3{-q.z, -q.x, q.y} : side == 3 ? Vec3{q.x, q.y, q.z} : Vec3{-q.x, q.y, -q.z};
        }
        CHECK(m.append(wall));
    }
    Random rng(11);
    for (int i = 0; i < 600; ++i) {  // small separate cubes: nothing joins them to what is seen
        Mesh thing = boxMesh(Real(0.02), true);
        const Vec3 at{rng.range(Real(-0.9), Real(0.9)), rng.range(Real(-0.9), Real(0.9)), rng.range(Real(-0.9), Real(0.9))};
        for (Vec3& p : thing.positions) p = at + p;
        CHECK(m.append(thing));
    }
    m.materials.assign(m.triangleCount(), 0);  // two-sided, as the walls of a room are
    Mesh less = m;
    VisibilitySettings settings;
    settings.twoSided = {1};
    const Index removed = removeHiddenTriangles(less, settings);
    CHECK(removed > 0);
    MeshQuery before, after;
    before.build(m);
    after.build(less);
    int through = 0, changed = 0;
    for (int e = 0; e < 25; ++e) {
        const Vec3 eye{Real(e % 5 - 2) * Real(0.4), Real(-1.2), Real(e / 5 - 2) * Real(0.01)};
        for (int i = 0; i < 200; ++i) {
            for (int j = 0; j < 200; ++j) {  // toward points on the plane of the slit, and on
                const Vec3 at{Real(j) / 100 - 1, Real(-1) + depth, (Real(i) / 100 - 1) * gap};
                SurfaceHit a, b;
                if (!before.raycast(eye, at - eye, a) || a.t < Real(1.1)) continue;  // not through
                ++through;
                changed += !after.raycast(eye, at - eye, b) || a.t != b.t;
            }
        }
    }
    CHECK(through > 100000);
    CHECK_EQ(changed, 0);
}

// A closed box of one-sided walls with a slit, and small cubes close to its walls, far from what the slit shows of others:
// a cube seen through the slit aims through where the way of a visible part leaves the box, the opening.
OPTIMA_TEST(pipeline, hidden_removal_keeps_small_parts_near_walls_seen_through_a_slit) {
    const int n = 10;
    const Real slit = Real(2) / 150;  // as wide as a row of 150 x 150 quads: narrow, as seen from the walls
    Mesh m;
    auto quad = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
        const Index i = m.addVertex(a), j = m.addVertex(b), k = m.addVertex(c), l = m.addVertex(d);
        m.addTriangle(i, j, k);
        m.addTriangle(i, k, l);
    };
    for (int axis = 0; axis < 3; ++axis) {  // one-sided walls facing out
        for (int side : {-1, 1}) {
            if (axis == 1 && side < 0) continue;  // the front, below
            const int u = (axis + 1) % 3, v = (axis + 2) % 3;
            for (int i = 0; i < n; ++i) {
                for (int j = 0; j < n; ++j) {
                    Vec3 q[4];
                    const int corners[4][2] = {{i, j}, {i + 1, j}, {i + 1, j + 1}, {i, j + 1}};
                    for (int k = 0; k < 4; ++k) {
                        q[k][axis] = Real(side);
                        q[k][u] = Real(-1) + Real(2 * corners[k][0]) / n;
                        q[k][v] = Real(-1) + Real(2 * corners[k][1]) / n;
                    }
                    if (side < 0) std::swap(q[1], q[3]);
                    quad(q[0], q[1], q[2], q[3]);
                }
            }
        }
    }
    quad({-1, -1, -1}, {0, -1, -1}, {0, -1, 1}, {-1, -1, 1});  // the front in two, the slit between at x in (0, slit)
    quad({slit, -1, -1}, {1, -1, -1}, {1, -1, 1}, {slit, -1, 1});
    Random rng(2);
    for (int i = 0; i < 2000; ++i) {
        Vec3 at;
        do at = {rng.range(Real(-0.98), Real(0.98)), rng.range(Real(-0.98), Real(0.98)), rng.range(Real(-0.98), Real(0.98))};
        while (Real(1) - std::max({std::fabs(at.x), at.y, std::fabs(at.z)}) >= Real(0.08));  // near the back, sides, top or bottom
        Mesh cube = boxMesh(Real(0.004), true);
        for (Vec3& p : cube.positions) p = p + at;
        CHECK(m.append(cube));
    }
    const Index sealedFrom = m.triangleCount();  // a closed box with a cube in it: hidden whatever the slit shows
    for (Real half : {Real(0.08), Real(0.02)}) {
        Mesh sealed = boxMesh(half, true);
        for (Vec3& p : sealed.positions) p = p + Vec3{Real(0.5), Real(0.5), Real(-0.5)};
        CHECK(m.append(sealed));
    }
    Mesh less = m;
    less.materials.resize(less.triangleCount());
    std::iota(less.materials.begin(), less.materials.end(), 0u);
    removeHiddenTriangles(less);
    for (Index id : less.materials) CHECK(id < sealedFrom + 12);  // the inner cube went
    less.materials.clear();
    MeshQuery before, after;
    before.build(m);
    after.build(less);
    int through = 0, changed = 0;
    for (int e = 0; e < 49; ++e) {
        const Vec3 eye{Real(e % 7 - 3) * Real(0.3), Real(-1.3), Real(e / 7 - 3) * Real(0.3)};
        for (int i = 0; i < 1000; ++i) {
            for (int j = 1; j < 8; ++j) {
                const Vec3 at{Real(j) / 8 * slit, Real(-1), Real(i) / 500 - 1};
                SurfaceHit a, b;
                if (!before.raycast(eye, at - eye, a) || a.t < Real(1.01)) continue;
                ++through;
                changed += !after.raycast(eye, at - eye, b) || a.t != b.t;
            }
        }
    }
    CHECK(through > 100000);
    CHECK_EQ(changed, 0);
}

// A cube far from anything seen through a slit, near a corner of a closed box: no nearby part lends it a view, but the
// slit itself does, as the place where the lines of sight of other parts leave the box.
OPTIMA_TEST(pipeline, hidden_removal_aims_through_the_openings_others_are_seen_through) {
    for (int variant = 0; variant < 4; ++variant) {  // as it is; with a part beyond the wall of the slit; a ball above; four
        const Real slit = Real(2) / 150;
        Mesh m;
        auto quad = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
            const Index i = m.addVertex(a), j = m.addVertex(b), k = m.addVertex(c), l = m.addVertex(d);
            m.addTriangle(i, j, k);
            m.addTriangle(i, k, l);
        };
        for (int axis = 0; axis < 3; ++axis) {  // one-sided walls facing out, the front in two around a slit at x in (0, slit)
            for (int side : {-1, 1}) {
                const int u = (axis + 1) % 3, v = (axis + 2) % 3;
                Vec3 q[4];
                const Real corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
                if (axis == 1 && side < 0) {
                    quad({-1, -1, -1}, {0, -1, -1}, {0, -1, 1}, {-1, -1, 1});
                    quad({slit, -1, -1}, {1, -1, -1}, {1, -1, 1}, {slit, -1, 1});
                    continue;
                }
                for (int k = 0; k < 4; ++k) {
                    q[k][axis] = Real(side);
                    q[k][u] = corners[k][0];
                    q[k][v] = corners[k][1];
                }
                if (side < 0) std::swap(q[1], q[3]);
                quad(q[0], q[1], q[2], q[3]);
            }
        }
        const Vec3 eye{Real(1.2), Real(-1.6), Real(-0.4)}, through{slit / 2, -1, 0};  // a lone cube where that line nears the far wall
        const Vec3 lone = through + normalize(through - eye) * Real(1.08);
        for (const Vec3 at : {Vec3{slit / 2, Real(0.3), 0}, lone}) {
            Mesh cube = boxMesh(Real(0.01), true);
            for (Vec3& p : cube.positions) p = p + at;
            CHECK(m.append(cube));
        }
        CHECK(std::fabs(lone.x) < Real(0.98) && std::fabs(lone.y) < Real(0.98) && std::fabs(lone.z) < Real(0.98));
        if (variant == 1) {  // the slit is no longer in a face of the bounding box
            Mesh beyond = boxMesh(Real(0.1), true);
            for (Vec3& p : beyond.positions) p = p + Vec3{Real(-1.5), Real(-2.5), Real(0.8)};
            CHECK(m.append(beyond));
        }
        if (variant == 2) {  // a curved outside surface whose lines of sight also leave the box far away
            Mesh ball = detailedSphere(48);
            for (Vec3& p : ball.positions) p = p * Real(0.5) + Vec3{0, 0, Real(2.5)};
            CHECK(m.append(ball));
        }
        if (variant == 3) {  // small balls around the box, whose lines of sight graze its edges
            for (const Vec3 at : {Vec3{0, 0, Real(1.6)}, Vec3{Real(1.6), 0, 0}, Vec3{Real(-1.6), 0, 0}, Vec3{0, Real(1.6), 0}}) {
                Mesh ball = detailedSphere(48);
                for (Vec3& p : ball.positions) p = p * Real(0.2) + at;
                CHECK(m.append(ball));
            }
        }
        const Index sealedFrom = m.triangleCount();  // a closed box with a cube in it: hidden whatever the slit shows
        for (Real half : {Real(0.08), Real(0.02)}) {
            Mesh sealed = boxMesh(half, true);
            for (Vec3& p : sealed.positions) p = p + Vec3{Real(0.5), Real(0.5), Real(-0.5)};
            CHECK(m.append(sealed));
        }
        Mesh less = m;
        less.materials.resize(less.triangleCount());
        std::iota(less.materials.begin(), less.materials.end(), 0u);
        removeHiddenTriangles(less);
        for (Index id : less.materials) CHECK(id < sealedFrom + 12);  // the inner cube went
        less.materials.clear();
        MeshQuery before, after;
        before.build(m);
        after.build(less);
        int onLone = 0, changed = 0;
        for (int i = -20; i <= 20; ++i) {
            for (int j = -20; j <= 20; ++j) {  // from the eye toward the lone cube, through the slit
                const Vec3 to = lone + Vec3{Real(i) * Real(0.0005), Real(0), Real(j) * Real(0.0005)};
                SurfaceHit a, b;
                if (!before.raycast(eye, to - eye, a)) continue;
                const Vec3 hit = eye + (to - eye) * a.t;
                if (length(hit - lone) > Real(0.02)) continue;
                ++onLone;
                changed += !after.raycast(eye, to - eye, b) || a.t != b.t;
            }
        }
        CHECK(onLone > 50);
        CHECK_MSG(changed == 0, "variant " + std::to_string(variant) + ": " + std::to_string(changed) + " rays");
    }
}

// Seen only through a window or deep in a pipe: neighbours of what is seen find their way out too.
OPTIMA_TEST(pipeline, hidden_removal_finds_the_way_through_openings) {
    auto box = [](Mesh& m, Vec3 a, Vec3 b) {
        Mesh one = boxMesh(Real(0.5), true);
        for (Vec3& p : one.positions) p = a + Vec3{(p.x + Real(0.5)) * (b.x - a.x), (p.y + Real(0.5)) * (b.y - a.y), (p.z + Real(0.5)) * (b.z - a.z)};
        CHECK(m.append(one));
    };
    // How many triangles that a viewer at one of `eyes` sees first, toward one of `targets`, are gone.
    auto lost = [](const Mesh& m, const std::vector<Vec3>& eyes, const std::vector<Vec3>& targets) {
        Mesh less = m;
        less.materials.resize(less.triangleCount());
        std::iota(less.materials.begin(), less.materials.end(), 0u);
        removeHiddenTriangles(less);
        std::vector<uint8_t> gone(m.triangleCount(), 1);
        for (Index id : less.materials) gone[id] = 0;
        MeshQuery query;
        query.build(m);
        std::set<Index> seen;
        for (const Vec3& eye : eyes) {
            for (const Vec3& at : targets) {
                SurfaceHit hit;
                if (query.raycast(eye, at - eye, hit, true) && gone[hit.triangle]) seen.insert(hit.triangle);
            }
        }
        return seen.size();
    };
    Random rng(5);
    // A pipe 30 times as long as wide, closed at the far end: all of its inside shows to viewers in front of it.
    Mesh pipe;
    for (Real r : {Real(1), Real(1.2)}) {
        Mesh wall;
        for (int k = 0; k <= 60; ++k) {
            for (int s = 0; s < 32; ++s) wall.addVertex({r * fp::cos(Real(s) * Real(0.19634954)), Real(k) / 2, r * fp::sin(Real(s) * Real(0.19634954))});
        }
        for (Index k = 0; k < 60; ++k) {
            for (Index s = 0; s < 32; ++s) {
                const Index a = k * 32 + s, b = k * 32 + (s + 1) % 32, c = a + 32, d = b + 32;
                if (r > 1) wall.addTriangle(a, c, b), wall.addTriangle(b, c, d);
                else wall.addTriangle(a, b, c), wall.addTriangle(b, d, c);
            }
        }
        CHECK(pipe.append(wall));
    }
    box(pipe, {Real(-1.3), 30, Real(-1.3)}, {Real(1.3), Real(30.3), Real(1.3)});
    std::vector<Vec3> eyes, targets;
    for (int i = 0; i < 40; ++i) eyes.push_back({rng.range(Real(-0.8), Real(0.8)), rng.range(Real(-3.5), Real(-0.5)), rng.range(Real(-0.8), Real(0.8))});
    for (int i = 0; i < 5000; ++i) {
        const Real a = rng.range(0, Real(6.2831853));
        targets.push_back({Real(0.999) * fp::cos(a), rng.range(2, Real(30)), Real(0.999) * fp::sin(a)});
    }
    CHECK_EQ(lost(pipe, eyes, targets), 0u);
    // A room of 10 x 10 m with one window of 1 x 1 m in a wall of 20 cm, and balls standing about in it.
    Mesh room;
    const Real w = Real(0.2);
    box(room, {-5 - w, -5 - w, -w}, {5 + w, 5 + w, 0});
    box(room, {-5 - w, -5 - w, 3}, {5 + w, 5 + w, 3 + w});
    box(room, {-5 - w, -5, 0}, {-5, 5, 3});
    box(room, {5, -5, 0}, {5 + w, 5, 3});
    box(room, {-5 - w, 5, 0}, {5 + w, 5 + w, 3});
    box(room, {-5 - w, -5 - w, 0}, {Real(-0.5), -5, 3});
    box(room, {Real(0.5), -5 - w, 0}, {5 + w, -5, 3});
    box(room, {Real(-0.5), -5 - w, 0}, {Real(0.5), -5, 1});
    box(room, {Real(-0.5), -5 - w, 2}, {Real(0.5), -5, 3});
    for (int i = 0; i < 30; ++i) {
        Mesh ball = detailedSphere(6);
        const Vec3 at{rng.range(-4, 4), rng.range(-3, 5), rng.range(Real(0.3), Real(2.3))};
        for (Vec3& p : ball.positions) p = at + p * Real(0.25);
        CHECK(room.append(ball));
    }
    eyes.clear();
    targets.clear();
    for (int i = 0; i < 60; ++i) eyes.push_back({rng.range(-3, 3), rng.range(Real(-9.5), Real(-5.5)), rng.range(0, 3)});
    for (int i = 0; i < 5000; ++i) targets.push_back({rng.range(-5, 5), rng.range(-5, 5), rng.range(0, 3)});
    CHECK_EQ(lost(room, eyes, targets), 0u);
}

OPTIMA_TEST(pipeline, hidden_removal_looks_through_glass_and_backs) {
    const Index inside = 12;  // triangles of the box within
    auto left = [&](const char* material, bool inwards) {
        Mesh m = boxMesh(1, true);
        if (inwards) for (size_t i = 0; i < m.indices.size(); i += 3) std::swap(m.indices[i + 1], m.indices[i + 2]);
        m.materials.assign(m.triangleCount(), 0);
        Mesh inner = boxMesh(Real(0.4), true);
        inner.materials.assign(inner.triangleCount(), 1);
        CHECK(m.append(inner));
        removeHiddenTriangles(m, visibilityOf(lookFrom(std::string(R"({"materials": [)") + material + "]}", {})));
        return m.triangleCount();
    };
    CHECK_EQ(left("{}", false), 12u);
    CHECK_EQ(left(R"({"alphaMode": "BLEND"})", false), 12u + inside);
    CHECK_EQ(left(R"({"alphaMode": "MASK"})", false), 12u + inside);
    CHECK_EQ(left(R"({"extensions": {"KHR_materials_transmission": {}}})", false), 12u + inside);
    CHECK_EQ(left("{}", true), 12u + inside);  // engines do not draw the near walls: one looks into the box
    CHECK_EQ(left(R"({"doubleSided": true})", true), 12u);
}

// A leaf that crosses a trunk, all but its tip inside: the tip shows, so the leaf stays, though every point it is tried
// from lies inside. In a large scene a small triangle is tried from a few points only.
OPTIMA_TEST(pipeline, hidden_removal_keeps_leaves_whose_tip_shows) {
    Mesh m = boxMesh(Real(0.5), true);  // the trunk, -0.5 to 0.5
    Mesh far = boxMesh(Real(0.5), true);
    for (Vec3& p : far.positions) p = p + Vec3{50, 0, 0};
    CHECK(m.append(far));
    m.materials.assign(m.triangleCount(), 0);
    const Index leaf = m.addTriangle(m.addVertex({Real(-0.3), Real(-0.3), Real(0.1)}), m.addVertex({Real(0.3), Real(-0.3), Real(0.1)}), m.addVertex({0, Real(0.52), Real(0.1)}), 1);
    CHECK(leaf == 24u && m.materials.size() == 25u && m.materials[leaf] == 1u);  // a see-through, two-sided leaf
    removeHiddenTriangles(m, visibilityOf(lookFrom(R"({"materials": [{}, {"alphaMode": "MASK", "doubleSided": true}]})", {})));
    CHECK_EQ(m.triangleCount(), 25u);
}

// An occluder hides what is behind it in the depth buffer, so no part of it may lie outside the model: there it would
// hide what can be seen. Checked at many points of every triangle by the winding number, the summed solid angles of the
// model's triangles seen from the point divided by 4 pi: 1 inside a closed surface, 0 outside, without rays.
OPTIMA_TEST(pipeline, occluders_stay_inside) {
    auto inside = [](const Mesh& model, Vec3 p) {
        double sum = 0;
        for (Index t = 0; t < model.triangleCount(); ++t) {
            double v[3][3];
            for (int k = 0; k < 3; ++k) {
                const Vec3 q = model.positions[model.indices[t * 3 + Index(k)]];
                v[k][0] = double(q.x) - double(p.x);
                v[k][1] = double(q.y) - double(p.y);
                v[k][2] = double(q.z) - double(p.z);
            }
            auto len = [](const double* a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); };
            auto dotOf = [](const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
            const double triple = v[0][0] * (v[1][1] * v[2][2] - v[1][2] * v[2][1]) - v[0][1] * (v[1][0] * v[2][2] - v[1][2] * v[2][0]) +
                                  v[0][2] * (v[1][0] * v[2][1] - v[1][1] * v[2][0]);
            const double a = len(v[0]), b = len(v[1]), c = len(v[2]);
            sum += 2 * std::atan2(triple, a * b * c + dotOf(v[0], v[1]) * c + dotOf(v[1], v[2]) * a + dotOf(v[2], v[0]) * b);
        }
        return sum / (4 * 3.141592653589793) > 0.5;
    };
    Mesh notched = boxMesh(1, true);  // a box with a box cut out of one corner, made of an L of three boxes
    {
        notched.clear();
        auto add = [&](Vec3 lo, Vec3 hi) {
            Mesh b = boxMesh(Real(0.5), true);
            for (Vec3& p : b.positions) p = lo + Vec3{(p.x + Real(0.5)) * (hi.x - lo.x), (p.y + Real(0.5)) * (hi.y - lo.y), (p.z + Real(0.5)) * (hi.z - lo.z)};
            CHECK(notched.append(b));
        };
        add({-1, -1, -1}, {1, 0, 1});
        add({-1, 0, -1}, {0, 1, 1});
    }
    Mesh far = detailedSphere(40), farther = boxMesh(1, true);  // where floats are a voxel apart
    for (Vec3& p : far.positions) p = p + Vec3{100000, -50000, 30000};
    for (Vec3& p : farther.positions) p = p + Vec3{3000000, 0, 0};
    const Mesh ball = detailedSphere(40), box = boxMesh(1, true);
    for (const Mesh* each : std::initializer_list<const Mesh*>{&ball, &box, &far, &farther}) {
        const Mesh& model = *each;
        Mesh occluder;
        const OccluderResult r = makeOccluder(model, occluder, {});
        if (&model != &farther) CHECK(!occluder.empty() && occluder.triangleCount() <= 256);
        if (&model != &farther) CHECK_MSG(r.volumeShare > (&model == &far ? 0.5 : 0.6), std::to_string(r.volumeShare));  // far, rounding costs some
        int outside = 0;
        for (Index t = 0; t < occluder.triangleCount(); ++t) {
            const Vec3 a = occluder.positions[occluder.indices[t * 3]], b = occluder.positions[occluder.indices[t * 3 + 1]], c = occluder.positions[occluder.indices[t * 3 + 2]];
            for (int i = 0; i <= 4; ++i) {
                for (int j = 0; i + j <= 4; ++j) outside += !inside(model, a + (b - a) * (Real(i) / 4) + (c - a) * (Real(j) / 4));
            }
        }
        CHECK_MSG(outside == 0, std::to_string(outside) + " outside, of a model at " + std::to_string(model.bounds().center().x));
        CHECK(Topology::enclosedVolume(occluder) > 0);  // faces point out
    }
    // The L, also with a goal of 8 triangles, which would span its notch: every part covered, nothing outside.
    for (uint32_t goal : {256u, 8u}) {
    Mesh occluder;
    OccluderSettings fewest;
    fewest.triangles = goal;
    makeOccluder(notched, occluder, fewest);
    int outside = 0;
    for (Index t = 0; t < occluder.triangleCount(); ++t) {
        const Vec3 a = occluder.positions[occluder.indices[t * 3]], b = occluder.positions[occluder.indices[t * 3 + 1]], c = occluder.positions[occluder.indices[t * 3 + 2]];
        for (int i = 0; i <= 8; ++i) for (int j = 0; i + j <= 8; ++j) outside += !inside(notched, a + (b - a) * (Real(i) / 8) + (c - a) * (Real(j) / 8));
    }
    CHECK_MSG(outside == 0, std::to_string(outside) + " points outside with a goal of " + std::to_string(goal));
    CHECK(occluder.bounds().mx.y > Real(0.5) && occluder.bounds().mx.x > Real(0.5));  // both arms of the L
    }
    // An open box encloses nothing, and a hole cannot be closed: an occluder there would hide what is inside.
    Mesh open = boxMesh(1, false), none;
    const OccluderResult r = makeOccluder(open, none, {});
    CHECK(none.empty() && r.volumeShare == 0);
}

// Flat faces may fall exactly on a voxel plane, and far from the origin the voxels approach the spacing
// of floats. Neither may cost a visible triangle or let the flood in.
OPTIMA_TEST(pipeline, interior_removal_never_takes_a_visible_side) {
    Random rng(7);
    for (int i = 0; i < 300; ++i) {
        const Vec3 half{rng.range(Real(0.3), 2), rng.range(Real(0.3), 2), rng.range(Real(0.3), 2)};
        const Real at = i % 3 == 0 ? Real(0) : (i % 3 == 1 ? rng.range(-50, 50) : Real(100000));
        Mesh m = boxMesh(1, true), inner = boxMesh(Real(0.3), true);
        CHECK(m.append(inner));
        for (Vec3& p : m.positions) p = Vec3{p.x * half.x + at, p.y * half.y - at, p.z * half.z + at};
        Mesh shell = m;
        const Index removed = removeInteriorTriangles(m, (i & 1) ? 256 : 64);
        CHECK_MSG(removed == 12, "box " + std::to_string(i) + ": removed " + std::to_string(removed));
        for (Index c = 0; c < 36; ++c) CHECK(m.positions[m.indices[c]] == shell.positions[shell.indices[c]]);
    }
}

OPTIMA_TEST(pipeline, interior_removal_keeps_every_triangle_of_a_rough_surface) {
    const Mesh rough = detailedSphere(112);
    for (uint32_t resolution : {32u, 64u, 128u, 256u}) {
        Mesh m = rough;
        CHECK_EQ(removeInteriorTriangles(m, resolution), 0u);
        CHECK(m == rough);
    }
    Mesh soup;  // every triangle with its own three vertices, as in an STL file
    for (Index i : rough.indices) soup.indices.push_back(soup.addVertex(rough.positions[i]));
    CHECK_EQ(removeInteriorTriangles(soup, 64), 0u);
    Mesh tied = boxMesh(1, true);  // a degenerate triangle does not make two parts one
    CHECK(tied.append(boxMesh(Real(0.4), true)));
    tied.addTriangle(0, 0, 8);
    CHECK_EQ(removeInteriorTriangles(tied, 64), 13u);
    Mesh close = boxMesh(1, true);  // a part right behind the wall still goes
    CHECK(close.append(boxMesh(Real(0.9), true)));
    CHECK_EQ(removeInteriorTriangles(close, 64), 12u);
    for (bool lid : {true, false}) {
        Mesh m = boxMesh(Real(1.5), lid);
        CHECK(m.append(rough));
        CHECK_EQ(removeInteriorTriangles(m, 64), lid ? rough.triangleCount() : 0u);
    }
}

// --max-deviation promises that nothing moves further than the limit. Measured from the result alone,
// relief that has disappeared goes unnoticed, so this measures from every original vertex.
OPTIMA_TEST(pipeline, exact_deviation_limit_holds_for_every_original_vertex) {
    Mesh spike = boxMesh(1, true);  // a thin needle on a plate: the first thing to vanish
    Mesh needle = boxMesh(1, true);
    for (Vec3& p : needle.positions) p = Vec3{p.x * Real(0.01), p.y * Real(0.01), Real(1.5) + p.z * Real(0.4)};
    CHECK(spike.append(needle));
    for (const Mesh& m : {detailedSphere(60), spike}) {
        for (Real fraction : {Real(0.001), Real(0.004), Real(0.016)}) {
            for (bool symmetric : {false, true}) {
                SimplifySettings ss;
                ss.useTriangleRatio = false;
                ss.useMaxDeviation = true;
                ss.maxDeviation = fraction * m.bounds().diagonal();
                ss.symmetry.keep = symmetric;
                Mesh out;
                const auto r = simplify(m, out, ss);
                MeshQuery q;
                q.build(out);
                Real worst = 0;
                for (const Vec3& p : m.positions) worst = std::max(worst, q.distanceToPoint(p));
                CHECK_MSG(worst <= ss.maxDeviation * Real(1.0001),
                          std::to_string(worst / ss.maxDeviation) + " times the limit " + std::to_string(fraction));
                CHECK(r.maxDeviation <= ss.maxDeviation);
                CHECK(worst <= r.maxDeviation * Real(1.0001) + Real(1e-6));
            }
        }
    }
}

// Flat areas, the bulk of most technical models, must coarsen evenly. Without a preference between
// equally good collapses they turn into fans of slivers, and the time grows with the square of the size.
OPTIMA_TEST(pipeline, flat_areas_are_coarsened_into_well_shaped_triangles) {
    const Index n = 120;
    Mesh m;
    for (Index y = 0; y <= n; ++y) {
        for (Index x = 0; x <= n; ++x) m.addVertex({Real(x), Real(y), 0});
    }
    for (Index y = 0; y < n; ++y) {
        for (Index x = 0; x < n; ++x) {
            const Index a = y * (n + 1) + x;
            m.addTriangle(a, a + 1, a + n + 2);
            m.addTriangle(a, a + n + 2, a + n + 1);
        }
    }
    SimplifySettings ss;
    ss.triangleRatio = Real(0.02);
    Mesh out;
    simplify(m, out, ss);
    CHECK_NEAR(out.surfaceArea(), n * n, 1.0);
    std::vector<int> fan(out.vertexCount(), 0);
    Index slivers = 0;
    for (Index t = 0; t < out.triangleCount(); ++t) {
        Vec3 p[3];
        for (Index k = 0; k < 3; ++k) {
            p[k] = out.positions[out.indices[t * 3 + k]];
            ++fan[out.indices[t * 3 + k]];
        }
        const Real longest = std::max({distance(p[0], p[1]), distance(p[1], p[2]), distance(p[2], p[0])});
        slivers += triangleArea(p[0], p[1], p[2]) < Real(0.05) * longest * longest;  // flatter than about 6 degrees
    }
    CHECK(slivers * 50 < out.triangleCount());
    CHECK(*std::max_element(fan.begin(), fan.end()) <= 16);
}

// A wall with a finely tessellated knob on it. Removing triangles from the flat wall is free, so all of
// the knob has to be there for as long as the wall has triangles to give.
OPTIMA_TEST(pipeline, free_triangles_go_before_the_smallest_detail) {
    for (Real unit : {Real(1), Real(1000)}) {  // metres, millimetres
        Mesh m;
        const Index n = 40;
        for (Index y = 0; y <= n; ++y) {
            for (Index x = 0; x <= n; ++x) m.addVertex({Real(x) * unit, Real(y) * unit, 0});
        }
        for (Index y = 0; y < n; ++y) {
            for (Index x = 0; x < n; ++x) {
                const Index a = y * (n + 1) + x;
                m.addTriangle(a, a + 1, a + n + 2);
                m.addTriangle(a, a + n + 2, a + n + 1);
            }
        }
        Mesh knob = detailedSphere(16);
        for (Vec3& p : knob.positions) p = (p * Real(0.05) + Vec3{10, 10, Real(0.1)}) * unit;
        CHECK(m.append(knob));
        SimplifySettings ss;
        ss.useTriangleRatio = false;
        ss.useTriangleCount = true;
        ss.triangleCount = knob.triangleCount() + 200;
        Mesh out;
        simplify(m, out, ss);
        MeshQuery q;
        q.build(out);
        Real worst = 0;
        for (const Vec3& p : knob.positions) worst = std::max(worst, q.distanceToPoint(p));
        CHECK_MSG(worst < Real(1e-4) * unit, "knob moved by " + std::to_string(worst / unit));
    }
}

OPTIMA_TEST(pipeline, huge_deviation_limits_are_harmless) {
    const Mesh m = detailedSphere(20);
    for (Real limit : {Real(1e20), std::numeric_limits<Real>::infinity()}) {
        SimplifySettings ss;
        ss.triangleRatio = Real(0.2);
        ss.useMaxDeviation = true;
        ss.maxDeviation = limit;
        Mesh out;
        CHECK(simplify(m, out, ss).trianglesAfter <= ss.triangleTarget(m));
    }
}

OPTIMA_TEST(pipeline, a_deviation_limit_holds_with_symmetry) {
    Mesh m;  // a relief that is exactly symmetric about x = 0
    const Index n = 40;
    for (Index y = 0; y <= n; ++y) {
        for (Index x = 0; x <= n; ++x) {
            const double fx = double(x) - n / 2, z = 1.2 * fp::sin(fx * fx * 0.09) * fp::cos(y * 0.5);
            m.addVertex({Real(fx), Real(y), Real(z)});
        }
    }
    for (Index y = 0; y < n; ++y) {
        for (Index x = 0; x < n; ++x) {
            const Index a = y * (n + 1) + x, b = a + 1, c = a + n + 2, d = a + n + 1;
            if (x < n / 2) { m.addTriangle(a, b, c); m.addTriangle(a, c, d); }
            else { m.addTriangle(a, b, d); m.addTriangle(b, c, d); }
        }
    }
    for (Real limit : {Real(0.02), Real(0.05), Real(0.15)}) {
        SimplifySettings ss;
        ss.useTriangleRatio = false;
        ss.useMaxDeviation = true;
        ss.maxDeviation = limit;
        ss.symmetry.keep = true;
        ss.symmetry.autoDetect = false;
        ss.symmetry.axis = 0;
        Mesh out;
        const auto r = simplify(m, out, ss);
        CHECK(r.trianglesAfter < m.triangleCount());
        MeshQuery q;
        q.build(out);
        for (const Vec3& p : m.positions) CHECK(q.distanceToPoint(p) <= limit * Real(1.0001));
        size_t lonely = 0;
        for (const Vec3& p : out.positions) {
            Real best = 1e9f;
            for (const Vec3& q : out.positions) best = std::min(best, distance(q, Vec3{-p.x, p.y, p.z}));
            lonely += best > Real(0.01);
        }
        CHECK_MSG(lonely * 200 < out.vertexCount(), std::to_string(lonely) + " of " + std::to_string(out.vertexCount()) + " vertices without partner at limit " + std::to_string(limit));
    }
}

// The same two tests of what counts as free: a bump that is part of the panel, and colours on a panel
// whose size is given in a small unit.
OPTIMA_TEST(pipeline, detail_attached_to_a_flat_area_is_not_free) {
    const Index n = 40;
    SimplifySettings ss;
    Mesh out;
    for (Real w : {Real(0.0005), Real(0.00015), Real(0.00005)}) {
        Mesh bump;
        for (Index y = 0; y <= n; ++y) {
            for (Index x = 0; x <= n; ++x) bump.addVertex({Real(x) / n, Real(y) / n, 0});
        }
        auto quad = [&](Index a, Index b, Index c, Index d) { bump.addTriangle(a, b, c); bump.addTriangle(a, c, d); };
        const Index hole = (n / 2) * (n + 1) + n / 2;  // one cell holds a pyramid as high as it is wide
        for (Index y = 0; y < n; ++y) {
            for (Index x = 0; x < n; ++x) {
                const Index a = y * (n + 1) + x;
                if (a != hole) quad(a, a + 1, a + n + 2, a + n + 1);
            }
        }
        const Vec3 c = bump.positions[hole] + Vec3{Real(0.5) / n, Real(0.5) / n, 0};
        const Index r0 = bump.addVertex(c + Vec3{-w, -w, 0});
        bump.addVertex(c + Vec3{w, -w, 0});
        bump.addVertex(c + Vec3{w, w, 0});
        bump.addVertex(c + Vec3{-w, w, 0});
        const Index tip = bump.addVertex(c + Vec3{0, 0, 2 * w});
        const Index ring[4] = {hole, hole + 1, hole + n + 2, hole + n + 1};
        for (Index k = 0; k < 4; ++k) {
            const Index next = (k + 1) % 4;
            quad(ring[k], ring[next], r0 + next, r0 + k);
            bump.addTriangle(r0 + k, r0 + next, tip);
        }
        ss.triangleRatio = Real(0.02);
        simplify(bump, out, ss);
        MeshQuery q;
        q.build(out);
        for (Index k = 0; k < 4; ++k) {  // points on the sloping walls and the tip
            const Vec3 wall = (bump.positions[r0 + k] + bump.positions[r0 + (k + 1) % 4] + bump.positions[tip]) / Real(3);
            CHECK_MSG(q.distanceToPoint(wall) < Real(0.02) * w, "wall moved by " + std::to_string(q.distanceToPoint(wall) / w));
        }
        CHECK(q.distanceToPoint(bump.positions[tip]) < Real(0.02) * w);
    }

    for (Real unit : {Real(1), Real(10000)}) {  // the result must not depend on the unit
        Mesh panel;
        for (Index y = 0; y <= n; ++y) {
            for (Index x = 0; x <= n; ++x) panel.addVertex(Vec3{Real(x) / n, Real(y) / n, 0} * unit);
        }
        for (Index y = 0; y < n; ++y) {
            for (Index x = 0; x < n; ++x) {
                const Index a = y * (n + 1) + x;
                panel.addTriangle(a, a + 1, a + n + 2);
                panel.addTriangle(a, a + n + 2, a + n + 1);
            }
        }
        const int ci = panel.requireAttribute(attr::kColor, 4);
        for (Index k = 0; k < panel.triangleCount() * 3; ++k) {  // a soft round spot on a plain ground
            const Vec3 p = panel.positions[panel.indices[k]] / unit - Vec3{Real(0.5), Real(0.5), 0};
            panel.corner[size_t(ci)].at(k / 3, k % 3)[0] = std::max(Real(0), Real(1) - Real(8) * length(p)) * Real(0.1);
        }
        ss.triangleRatio = Real(0.15);
        simplify(panel, out, ss);
        Index inSpot = 0;
        for (const Vec3& p : out.positions) inSpot += length(p / unit - Vec3{Real(0.5), Real(0.5), 0}) < Real(0.125);
        CHECK_MSG(inSpot >= 60, std::to_string(inSpot) + " of 81 vertices left in the spot, unit " + std::to_string(unit));
    }
}

// Voxels that touch only along an edge give an edge with four triangles. Random triangles produce every
// such arrangement; the result has to have exactly two triangles at every edge.
OPTIMA_TEST(pipeline, remeshed_edges_have_exactly_two_triangles) {
    Random rng(11);
    for (int i = 0; i < 24; ++i) {
        Mesh soup;
        for (int t = 0; t < 40; ++t) {
            const Vec3 c{rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)};
            for (int k = 0; k < 3; ++k) {
                soup.indices.push_back(soup.addVertex(c + Vec3{rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)} * Real(0.4)));
            }
        }
        for (Real accuracy : {Real(0), Real(1)}) {  // as extracted, and reduced
            RemeshSettings rs;
            rs.onScreenSize = 32;
            rs.holeFilling = HoleFilling(i % 4);
            rs.geometricalAccuracy = accuracy;
            Mesh out;
            remesh(soup, out, rs);
            CHECK(out.triangleCount() > 0);
            const Stats s = computeStats(out);
            CHECK_MSG(s.nonManifoldEdges == 0 && s.boundaryEdges == 0,
                      "soup " + std::to_string(i) + ": " + std::to_string(s.nonManifoldEdges) + " pinched, " +
                          std::to_string(s.boundaryEdges) + " open edges");
        }
    }
}

// Random blocks, one per voxel: every way in which voxels can touch, and dense enough that filling one
// voxel connects others. The second half is small and far from the origin, where floats are coarse.
OPTIMA_TEST(pipeline, remeshed_blocks_stay_separate_even_after_welding) {
    Random rng(5);
    for (int i = 0; i < 24; ++i) {
        Mesh blocks;
        auto add = [&](Vec3 centre, Real half) {
            Mesh block = boxMesh(half, true);
            for (Vec3& p : block.positions) p += centre;
            CHECK(blocks.append(block));
        };
        add({-2, -2, -2}, Real(0.5));  // fixes the grid, so that each block fills one voxel
        for (int n = 0; n < 512; ++n) {
            if (rng.below(100) < 58) add({Real(n % 8), Real(n / 8 % 8), Real(n / 64)}, Real(0.4));
        }
        const Real size = i < 12 ? Real(1) : Real(0.02), at = i < 12 ? Real(0) : Real(5000);
        for (Vec3& p : blocks.positions) p = p * size + Vec3(at);
        RemeshSettings rs;
        rs.voxelSize = size;
        rs.holeFilling = HoleFilling::None;
        rs.geometricalAccuracy = 0;
        Mesh out;
        remesh(blocks, out, rs);
        CHECK_EQ(computeStats(out).nonManifoldEdges, size_t(0));
        weldVertices(out);  // as many tools and our own loader do
        CHECK_EQ(computeStats(out).nonManifoldEdges, size_t(0));
    }
}

OPTIMA_TEST(pipeline, remeshing_without_hole_filling_keeps_narrow_gaps_open) {
    // Posts in a zigzag, each one voxel wide and touching the next along an edge only. Filling those
    // contacts would wall up the gaps beside them.
    Mesh posts;
    auto add = [&](Vec3 centre, Vec3 half) {
        Mesh post = boxMesh(1, true);
        for (Vec3& p : post.positions) p = centre + Vec3{p.x * half.x, p.y * half.y, p.z * half.z};
        CHECK(posts.append(post));
    };
    add({-3, -3, 0}, {Real(0.5), Real(0.5), Real(6.5)});  // fixes the grid, so that each post fills one column
    const int n = 12;
    for (int i = 0; i < n; ++i) add({Real(i % 2), Real(i), 0}, {Real(0.4), Real(0.4), 6});
    RemeshSettings rs;
    rs.voxelSize = 1;
    rs.holeFilling = HoleFilling::None;
    rs.geometricalAccuracy = 0;
    Mesh out;
    remesh(posts, out, rs);
    CHECK_EQ(computeStats(out).nonManifoldEdges, size_t(0));
    MeshQuery q;
    q.build(out);
    for (int i = 0; i < n; ++i) {  // straight down, beside and through every post
        SurfaceHit hit;
        CHECK(!q.raycast({Real((i + 1) % 2) + Real(0.13), Real(i) + Real(0.07), 20}, {0, 0, -1}, hit));
        CHECK(q.raycast({Real(i % 2) + Real(0.13), Real(i) + Real(0.07), 20}, {0, 0, -1}, hit));
    }
}

namespace {
/// A height field over [-half, half] x [0, depth], exactly symmetric about x = 0. With `mirrorDiagonals`
/// the triangles are symmetric too; without, only the positions are, as in most exported grids.
Mesh symmetricRelief(int half, int depth, bool mirrorDiagonals, double (*height)(double, double)) {
    Mesh m;
    const Index w = Index(2 * half + 1);
    for (int y = 0; y <= depth; ++y) {
        for (int x = -half; x <= half; ++x) m.addVertex({Real(x), Real(y), Real(height(std::abs(x), y))});
    }
    for (Index y = 0; y < Index(depth); ++y) {
        for (Index x = 0; x + 1 < w; ++x) {
            const Index a = y * w + x, b = a + 1, c = a + w + 1, d = a + w;
            if (x < Index(half) || !mirrorDiagonals) { m.addTriangle(a, b, c); m.addTriangle(a, c, d); }
            else { m.addTriangle(a, b, d); m.addTriangle(b, c, d); }
        }
    }
    return m;
}

size_t verticesWithoutPartner(const Mesh& m, Real tolerance) {
    size_t lonely = 0;
    for (const Vec3& p : m.positions) {
        Real best = std::numeric_limits<Real>::infinity();
        for (const Vec3& q : m.positions) best = std::min(best, distance(q, Vec3{-p.x, p.y, p.z}));
        lonely += best > tolerance;
    }
    return lonely;
}

double waves(double x, double y) { return 1.2 * fp::sin(x * x * 0.09) * fp::cos(y * 0.5); }
double ridge(double x, double) { return x <= 1 ? 1.0 : 0.0; }
}  // namespace

// What is thin must not be eaten from its end: the rim of an open sheet, the tip of a needle.
OPTIMA_TEST(pipeline, remeshing_keeps_rims_and_tips) {
    Mesh sheet = symmetricRelief(20, 40, false, [](double x, double y) { return 6.0 * fp::sin(x * 0.08) * fp::cos(y * 0.1); });
    Mesh needle = makeDenseSphere(60, 40, Real(1));
    for (Vec3& p : needle.positions) {
        const Real along = (p.y + 1) / 2, thin = Real(0.15) * (Real(1.02) - along);
        p = {p.x * thin, along * 4, p.z * thin};
    }
    for (const Mesh& m : {sheet, needle}) {
        RemeshSettings rs;
        rs.onScreenSize = 100;
        Mesh out;
        const RemeshResult r = remesh(m, out, rs);
        MeshQuery query;
        query.build(out);
        Real furthest = 0;
        for (const Vec3& p : m.positions) furthest = std::max(furthest, query.distanceToPoint(p));
        CHECK_MSG(furthest < Real(0.5) * r.voxelSize, "lost " + std::to_string(furthest / r.voxelSize) + " voxels");
    }
}

OPTIMA_TEST(pipeline, symmetry_leaves_no_vertex_without_a_partner) {
    for (bool mirrorDiagonals : {true, false}) {
        const Mesh m = symmetricRelief(20, 40, mirrorDiagonals, waves);
        for (Real ratio : {Real(0.5), Real(0.25), Real(0.1), Real(0.04)}) {
            for (Placement placement : {Placement::Optimal, Placement::OriginalVertices}) {
                SimplifySettings ss;
                ss.triangleRatio = ratio;
                ss.placement = placement;
                ss.symmetry.keep = true;
                Mesh out;
                const auto r = simplify(m, out, ss);
                const std::string where = " at ratio " + std::to_string(ratio) + (mirrorDiagonals ? "" : ", one diagonal direction");
                CHECK_MSG(r.trianglesAfter <= ss.triangleTarget(m), std::to_string(r.trianglesAfter) + " triangles" + where);
                if (mirrorDiagonals) CHECK_MSG(r.symmetryKept, "gave up symmetry" + where);
                const size_t lonely = verticesWithoutPartner(out, Real(1e-4));
                if (r.symmetryKept) CHECK_MSG(lonely == 0, std::to_string(lonely) + " vertices without partner" + where);
                CHECK_EQ(computeStats(out).nonManifoldEdges, size_t(0));
                if (placement == Placement::OriginalVertices) {
                    for (Index i = 0; i < out.vertexCount(); ++i) CHECK(out.positions[i] == m.positions[r.origin[i]]);
                }
            }
        }
    }
}

OPTIMA_TEST(pipeline, symmetry_keeps_creases_beside_the_mirror_plane) {
    const Mesh m = symmetricRelief(6, 12, true, ridge);  // a flat-topped ridge two cells wide
    SimplifySettings ss;
    ss.triangleRatio = Real(0.15);
    ss.symmetry.keep = true;
    Mesh out;
    simplify(m, out, ss);
    MeshQuery q;
    q.build(out);
    for (int y = 1; y < 12; ++y) {
        for (Real x : {Real(-0.9), Real(0.9)}) {
            CHECK_MSG(q.distanceToPoint({x, Real(y), 1}) < Real(0.02), "the edge of the ridge moved");
        }
    }
}

// No column of vertices on the plane: edges cross it, and collapse onto it.
OPTIMA_TEST(pipeline, symmetry_holds_where_edges_cross_the_plane) {
    for (Real ratio : {Real(0.5), Real(0.25), Real(0.1), Real(0.04)}) {
        const Index w = 40, d = 40;
        Mesh m;
        for (Index y = 0; y <= d; ++y) {
            for (Index x = 0; x < w; ++x) m.addVertex({Real(x) - Real(19.5), Real(y), Real(waves(std::fabs(x - 19.5), y))});
        }
        for (Index y = 0; y < d; ++y) {
            for (Index x = 0; x + 1 < w; ++x) {
                const Index a = y * w + x, b = a + 1, c = a + w + 1, e = a + w;
                if (x < w / 2) { m.addTriangle(a, b, c); m.addTriangle(a, c, e); }
                else { m.addTriangle(a, b, e); m.addTriangle(b, c, e); }
            }
        }
        SimplifySettings ss;
        ss.triangleRatio = ratio;
        ss.symmetry.keep = true;
        Mesh out;
        const auto r = simplify(m, out, ss);
        if (r.symmetryKept) CHECK_EQ(verticesWithoutPartner(out, Real(1e-4)), size_t(0));
    }
}

// A scar, a pocket or an ear on one side: that part has no counterpart, and the symmetric part must not
// pay for it with its shape.
OPTIMA_TEST(pipeline, symmetry_of_a_partly_symmetric_model_costs_little_shape) {
    Mesh m = symmetricRelief(24, 48, true, waves);
    for (Vec3& p : m.positions) {
        const double d = (p.x - 12) * (p.x - 12) + (p.y - 24) * (p.y - 24);
        if (d < 25) p.z += Real((1 - d / 25) * (4 + fp::sin(3.0 * p.y)));
    }
    MeshQuery original;
    original.build(m);
    for (Real ratio : {Real(0.5), Real(0.2)}) {
        Real furthest[2];
        size_t lonely[2];
        for (bool keep : {false, true}) {
            SimplifySettings ss;
            ss.triangleRatio = ratio;
            ss.symmetry.keep = keep;
            ss.symmetry.autoDetect = false;
            ss.symmetry.axis = 0;
            Mesh out;
            simplify(m, out, ss);
            CHECK(out.triangleCount() <= ss.triangleTarget(m));
            MeshQuery reduced;
            reduced.build(out);
            furthest[keep] = std::max(sampledHausdorff(m, reduced), sampledHausdorff(out, original));
            lonely[keep] = verticesWithoutPartner(out, Real(1e-4));
        }
        std::printf("   [info] partly symmetric at %.2f: distance %.4f with symmetry, %.4f without; without partner %zu, %zu\n",
                    double(ratio), double(furthest[1]), double(furthest[0]), lonely[1], lonely[0]);
        CHECK(furthest[1] <= furthest[0] * Real(1.3));
        CHECK(lonely[1] * 5 < lonely[0] * 3);
    }
}

/// A closed egg with a pair of fins, smaller pairs and a crest, and small sheets attached along rows of its
/// edges, where three triangles share an edge. All exactly symmetric about x = 0.
Mesh finnedBody(int sheets, int seed) {
    const int rings = 40, n = 48;
    auto bump = [](double d, double width) { return fp::exp(-d * d / (width * width)); };
    auto at = [&](int i, int j) {
        const int k = j > n / 2 ? n - j : j;
        const double t = 3.14159265358979 * i / rings, a = 6.283185307179586 * k / n, z = -3 * fp::cos(t);
        const double r = fp::sin(t) * (1 + 2.2 * bump(a - 1.7, 0.12) * bump(z - 0.6, 0.5) +
                                       1.4 * bump(a - 1.4, 0.14) * bump(z + 1.8, 0.3) + 1.6 * bump(a, 0.14) * bump(z - 0.2, 0.4));
        const double x = k == 0 || k == n / 2 ? 0 : r * fp::sin(a);
        return Vec3{Real(j > n / 2 ? -x : x), Real(r * fp::cos(a)), Real(z)};
    };
    Mesh m;
    m.addVertex({0, 0, -3});
    for (int i = 1; i < rings; ++i) {
        for (int j = 0; j < n; ++j) m.addVertex(at(i, j));
    }
    const Index end = m.addVertex({0, 0, 3});
    auto id = [&](int i, int j) { return Index(1 + (i - 1) * n + (j + n) % n); };
    for (int j = 0; j < n; ++j) {
        m.addTriangle(0, id(1, j), id(1, j + 1));
        m.addTriangle(end, id(rings - 1, j + 1), id(rings - 1, j));
        for (int i = 1; i + 1 < rings; ++i) {
            const Index a = id(i, j), b = id(i, j + 1), c = id(i + 1, j + 1), d = id(i + 1, j);
            if (j < n / 2) { m.addTriangle(a, d, c); m.addTriangle(a, c, b); }
            else { m.addTriangle(a, d, b); m.addTriangle(b, d, c); }
        }
    }
    for (int k = 0; k < sheets; ++k) {
        const uint32_t h = uint32_t(seed * 1000 + k + 1) * 2654435761u >> 8;
        const int i = 3 + int(h % uint32_t(rings - 6)), j = 2 + int((h >> 8) % uint32_t(n / 2 - 6)), length = 2 + int((h >> 16) % 3);
        for (int side : {1, -1}) {
            Index before = 0;
            for (int q = 0; q <= length; ++q) {
                const Index base = id(i, side * (j + q)), previous = id(i, side * (j + q - 1));
                const Vec3 p = m.positions[base];
                const Index top = m.addVertex(p + normalize(Vec3{p.x, p.y, 0}) * Real(0.12) + Vec3(0, 0, Real(0.05)));
                if (q > 0) { m.addTriangle(previous, base, top); m.addTriangle(previous, top, before); }
                before = top;
            }
        }
    }
    return m;
}

// A flat panel lies in a plane of its own, which mirrors every vertex onto itself and says nothing. And on a
// wide one, rows are longer than what a row may vote.
OPTIMA_TEST(pipeline, the_mirror_plane_of_flat_and_wide_models_is_found) {
    auto knobs = [](double x, double y) { return (x - 7) * (x - 7) + (y - 10) * (y - 10) < 9 || (x - 13) * (x - 13) + (y - 30) * (y - 30) < 16 ? 2.0 : 0.0; };
    auto steps = [](double x, double) { return x < 20 ? 0.0 : (x < 40 ? 3.0 : 5.0); };
    for (bool wide : {false, true}) {
        Mesh m = wide ? symmetricRelief(60, 24, true, steps) : symmetricRelief(20, 40, true, knobs);
        if (wide) {
            Mesh part = makeDenseSphere(5, 6, Real(4));
            for (Vec3& p : part.positions) p = p + Vec3(70, 11, 3);
            CHECK(m.append(part));
        } else {
            for (Vec3& p : m.positions) {
                const double d = (p.x - 14) * (p.x - 14) + (p.y - 20) * (p.y - 20);
                if (d < 9) p.z += Real(3 - d / 3);
            }
        }
        size_t lonely[2];
        for (bool known : {false, true}) {
            SimplifySettings ss;
            ss.triangleRatio = Real(0.3);
            ss.symmetry.keep = true;
            ss.symmetry.autoDetect = !known;
            ss.symmetry.axis = known ? 0 : -1;
            Mesh out;
            simplify(m, out, ss);
            lonely[known] = verticesWithoutPartner(out, Real(1e-3));
        }
        CHECK_EQ(lonely[0], lonely[1]);
    }
}

// Exported spheres split their vertices along the texture seam and divide every quad the same way. About the
// plane of the seam they are symmetric, if each copy finds the one on its own side.
OPTIMA_TEST(pipeline, symmetry_copes_with_split_seams_and_equal_diagonals) {
    const int rings = 48, around = 64;
    Mesh m;
    for (int r = 0; r <= rings; ++r) {
        for (int s = 0; s <= around; ++s) {  // the last column repeats the first
            const double t = 3.14159265358979 * r / rings, a = 6.283185307179586 * s / around, bump = 1 + 0.1 * fp::cos(4 * a) * fp::sin(3 * t);
            m.addVertex({Real(bump * fp::sin(t) * fp::cos(a)), Real(fp::cos(t)), Real(bump * fp::sin(t) * fp::sin(a))});
        }
    }
    for (int r = 0; r < rings; ++r) {
        for (int s = 0; s < around; ++s) {
            const Index a = Index(r * (around + 1) + s), b = a + 1, c = b + around + 1, d = c - 1;
            if (r > 0) m.addTriangle(a, b, c);
            if (r + 1 < rings) m.addTriangle(a, c, d);
        }
    }
    m.compact();
    for (Real ratio : {Real(0.5), Real(0.25)}) {
        SimplifySettings ss;
        ss.triangleRatio = ratio;
        ss.symmetry.keep = true;
        Mesh out;
        CHECK(simplify(m, out, ss).symmetryKept);
        size_t best = out.vertexCount();
        for (int axis = 0; axis < 3; ++axis) {
            Mesh turned = out;
            for (Vec3& p : turned.positions) std::swap(p[0], p[axis]);
            best = std::min(best, verticesWithoutPartner(turned, Real(1e-4)));
        }
        CHECK_EQ(best, size_t(0));
    }
}

// A tolerance wider than the spacing of the vertices still pairs each with its own mirror image.
OPTIMA_TEST(pipeline, symmetry_with_a_wide_tolerance_pairs_the_nearest) {
    const Mesh m = symmetricRelief(60, 18, true, [](double, double) { return 0.0; });
    SimplifySettings ss;
    ss.triangleRatio = Real(0.5);
    ss.symmetry.keep = true;
    ss.symmetry.autoDetect = false;
    ss.symmetry.axis = 0;
    ss.symmetry.tolerance = Real(0.01);
    Mesh out;
    CHECK(simplify(m, out, ss).symmetryKept);
    CHECK_EQ(verticesWithoutPartner(out, Real(1e-3)), size_t(0));
}

// Flat areas cost nothing, so a pair that has to wait there must not be divided before others with a cost.
OPTIMA_TEST(pipeline, symmetric_models_with_flat_areas_stay_symmetric) {
    auto halfFlat = [](double x, double y) { return y > 15 ? waves(x, y) : 0.0; };
    auto steps = [](double x, double) { return x < 5 ? 0.0 : (x < 10 ? 3.0 : 5.0); };
    auto flat = [](double, double) { return 0.0; };
    for (double (*height)(double, double) : {+halfFlat, +steps, +flat}) {
        for (int half : {8, 15, 24}) {
            for (Real ratio : {Real(0.5), Real(0.2), Real(0.1), Real(0.05)}) {
                const Mesh m = symmetricRelief(half, 31, true, height);
                SimplifySettings ss;
                ss.triangleRatio = ratio;
                ss.symmetry.keep = true;
                ss.symmetry.autoDetect = false;
                ss.symmetry.axis = 0;
                Mesh out;
                const SimplifyResult r = simplify(m, out, ss);
                CHECK_MSG(r.symmetryKept, "half " + std::to_string(half) + " ratio " + std::to_string(ratio));
                CHECK_EQ(verticesWithoutPartner(out, Real(1e-3)), size_t(0));
            }
        }
    }
}

// Sheets attached along edges, as clothes and fins often are: pairs beside them were refused for good, and the
// rest of the model paid with whole limbs.
OPTIMA_TEST(pipeline, symmetry_copes_with_attached_sheets) {
    const int seeds = 6;
    double sum = 0, worst = 0;
    for (int seed = 0; seed < seeds; ++seed) {
        const Mesh m = finnedBody(10, seed);
        double error[2];
        for (bool keep : {false, true}) {
            SimplifySettings ss;
            ss.triangleRatio = Real(0.05);
            ss.symmetry.keep = keep;
            ss.symmetry.autoDetect = false;
            ss.symmetry.axis = 0;
            Mesh out;
            simplify(m, out, ss);
            MeshQuery reduced;
            reduced.build(out);
            error[keep] = 0;
            for (const Vec3& p : m.positions) error[keep] += double(reduced.distanceToPoint(p));
        }
        sum += error[1] / error[0] / seeds;
        worst = std::max(worst, error[1] / error[0]);
    }
    std::printf("   [info] attached sheets: error %.2f times that without symmetry, %.2f at worst\n", sum, worst);
    CHECK(sum < 1.3 && worst < 1.6);
}

// A bag, a sword or a bump on one side moves the bounding box, but not the mirror plane of the rest.
OPTIMA_TEST(pipeline, symmetry_is_found_despite_a_part_on_one_side) {
    for (int kind = 0; kind < 4; ++kind) {
        Mesh m = kind == 2 ? finnedBody(4, 1) : symmetricRelief(20, 40, true, waves);
        const Index body = m.vertexCount();
        const Real at = kind == 3 ? Real(512.25) : Real(0);
        if (kind == 1) m.positions[body - 1].x += Real(3);  // a corner pulled out
        else {
            Mesh part = makeDenseSphere(5, 6, Real(1.5));
            for (Vec3& p : part.positions) p = p + Vec3(26, 11, 3);
            CHECK(m.append(part));
        }
        for (Vec3& p : m.positions) p.x += at;
        SimplifySettings ss;
        ss.triangleRatio = Real(0.3);
        ss.symmetry.keep = true;
        Mesh out;
        const SimplifyResult r = simplify(m, out, ss);
        size_t lonely = 0;
        for (Index v = 0; v < out.vertexCount(); ++v) {
            if (r.origin[v] >= body - (kind == 1)) continue;
            Real nearest = std::numeric_limits<Real>::infinity();
            for (const Vec3& q : out.positions) nearest = std::min(nearest, distance(q, Vec3{2 * at - out.positions[v].x, out.positions[v].y, out.positions[v].z}));
            lonely += nearest > Real(1e-3);
        }
        CHECK_MSG(lonely <= (kind == 1 ? 3u : 0u), std::to_string(lonely) + " vertices without partner, kind " + std::to_string(kind));
    }
}

// What is marked on one side of a symmetric model counts for both, also right beside the mirror plane.
OPTIMA_TEST(pipeline, symmetry_respects_weights_and_colours_of_one_side) {
    const Mesh m = symmetricRelief(20, 40, true, waves);
    auto inPatch = [](Vec3 p) { return std::fabs(std::fabs(p.x) - 10) < 5 && std::fabs(p.y - 20) < 5; };
    size_t kept[2];
    for (bool both : {false, true}) {
        VertexInfluence influence;
        for (const Vec3& p : m.positions) influence.weights.push_back(inPatch(p) && (both || p.x > 0) ? Real(100) : Real(1));
        SimplifySettings ss;
        ss.triangleRatio = Real(0.25);
        ss.symmetry.keep = true;
        ss.symmetry.autoDetect = false;
        ss.symmetry.axis = 0;
        Mesh out;
        simplify(m, out, ss, &influence);
        kept[both] = 0;
        for (const Vec3& p : out.positions) kept[both] += inPatch(p);
    }
    CHECK_EQ(kept[0], kept[1]);

    for (int column : {1, 2}) {  // a flat sheet with dots of colour in one column
        Mesh sheet = symmetricRelief(10, 40, true, [](double, double) { return 0.0; });
        const int ci = sheet.requireAttribute(attr::kColor, 4);
        auto dotted = [&](Vec3 p) { return p.x == Real(column) && int(p.y) % 4 == 2; };
        for (Index c = 0; c < sheet.indices.size(); ++c) {
            Real* rgba = sheet.corner[size_t(ci)].at(c / 3, c % 3);
            for (int k = 0; k < 4; ++k) rgba[k] = k == 3 || (k == 0 && dotted(sheet.positions[sheet.indices[c]])) ? Real(1) : Real(0);
        }
        SimplifySettings ss;
        ss.triangleRatio = Real(0.3);
        ss.colorImportance = Real(1);
        ss.symmetry.keep = true;
        ss.symmetry.autoDetect = false;
        ss.symmetry.axis = 0;
        Mesh out;
        simplify(sheet, out, ss);
        size_t dots = 0;
        for (const Vec3& p : out.positions) dots += dotted(p);
        CHECK_MSG(dots >= 5, std::to_string(dots) + " dots left in column " + std::to_string(column));
    }
}

// Locks on one side hold the partners too, but only while the model stays symmetric.
OPTIMA_TEST(pipeline, giving_up_symmetry_releases_the_partners_of_locked_vertices) {
    const Mesh m = symmetricRelief(20, 40, true, waves);
    VertexInfluence locks;
    locks.locks.assign(m.vertexCount(), 0);
    for (Index i = 0, k = 0; i < m.vertexCount(); ++i) {
        if (m.positions[i].x > 0 && ++k % 10 == 0) locks.locks[i] = 1;
    }
    SimplifySettings ss;
    ss.useTriangleRatio = false;
    ss.useTriangleCount = true;
    ss.triangleCount = 200;
    ss.symmetry.keep = true;
    ss.symmetry.autoDetect = false;
    ss.symmetry.axis = 0;
    Mesh out;
    const SimplifyResult r = simplify(m, out, ss, &locks);
    CHECK_MSG(out.triangleCount() <= 200, std::to_string(out.triangleCount()) + " triangles");
    CHECK(!r.symmetryKept);
    size_t held = 0, locked = 0;
    for (Index v = 0; v < out.vertexCount(); ++v) held += locks.locks[r.origin[v]] && out.positions[v] == m.positions[r.origin[v]];
    for (uint8_t l : locks.locks) locked += l;
    CHECK_EQ(held, locked);
}

// Positions are symmetric within the tolerance only, and vertices repeat along a seam or have no
// counterpart at all: original positions and locks stay exact, and the result tells the truth.
OPTIMA_TEST(pipeline, symmetry_is_honest_about_imperfect_models) {
    Mesh rough = symmetricRelief(10, 20, true, waves);
    Random rng(9);
    for (Vec3& p : rough.positions) p.x += rng.range(Real(-0.0005), Real(0.0005)) + Real(0.1);
    VertexInfluence influence;
    influence.locks.assign(rough.vertexCount(), 0);
    for (int i = 0; i < 10; ++i) influence.locks[rng.below(rough.vertexCount())] = 1;
    for (Placement placement : {Placement::Optimal, Placement::OriginalVertices}) {
        SimplifySettings ss;
        ss.triangleRatio = Real(0.2);
        ss.placement = placement;
        ss.symmetry.keep = true;
        ss.symmetry.tolerance = Real(1e-4);
        Mesh out;
        const auto r = simplify(rough, out, ss, &influence);
        for (Index i = 0; i < out.vertexCount(); ++i) {
            const Index from = r.origin[i];
            if (placement == Placement::OriginalVertices || influence.locks[from]) CHECK(out.positions[i] == rough.positions[from]);
        }
    }

    const Mesh relief = symmetricRelief(20, 40, true, waves);
    SimplifySettings ss;
    ss.triangleRatio = Real(0.3);
    ss.symmetry.keep = true;
    ss.symmetry.autoDetect = false;
    ss.symmetry.axis = 0;
    ss.symmetry.offset = 7;  // most vertices have nothing on the other side of this plane
    Mesh out;
    CHECK(!simplify(relief, out, ss).symmetryKept);
}

OPTIMA_TEST(pipeline, symmetry_respects_locks_on_either_side) {
    const Mesh m = symmetricRelief(10, 20, true, waves);
    VertexInfluence influence;
    influence.locks.assign(m.vertexCount(), 0);
    Random rng(3);
    std::vector<Index> locked;
    for (int i = 0; i < 12; ++i) {
        locked.push_back(rng.below(m.vertexCount()));
        influence.locks[locked.back()] = 1;
    }
    SimplifySettings ss;
    ss.triangleRatio = Real(0.1);
    ss.symmetry.keep = true;
    Mesh out;
    simplify(m, out, ss, &influence);
    for (Index v : locked) {
        CHECK(std::find(out.positions.begin(), out.positions.end(), m.positions[v]) != out.positions.end());
    }
    CHECK_EQ(verticesWithoutPartner(out, Real(1e-4)), size_t(0));
}

OPTIMA_TEST(pipeline, partly_symmetric_models_still_reach_the_target) {
    Mesh m = symmetricRelief(20, 40, true, waves);
    for (Vec3& p : m.positions) {
        if (p.x > 8 && p.y > 20) p.z += Real(fp::sin(p.x * 1.7 + p.y));  // one corner has no counterpart
    }
    SimplifySettings ss;
    ss.triangleRatio = Real(0.05);
    ss.symmetry.keep = true;
    ss.symmetry.autoDetect = false;
    ss.symmetry.axis = 0;
    Mesh out;
    const auto r = simplify(m, out, ss);
    CHECK(r.trianglesAfter <= ss.triangleTarget(m));
    CHECK_EQ(computeStats(out).nonManifoldEdges, size_t(0));
}

namespace {
/// A unit square at height z facing +Z, with UVs whose image top is +Y.
Mesh square(Real z, Real size = 1) {
    Mesh m;
    m.positions = {{0, 0, z}, {size, 0, z}, {size, size, z}, {0, size, z}};
    m.addTriangle(0, 1, 2);
    m.addTriangle(0, 2, 3);
    const int ui = m.requireAttribute(attr::kUv, 2);
    for (Index c = 0; c < 6; ++c) {
        const Vec3 p = m.positions[m.indices[c]] / size;
        m.corner[size_t(ui)].at(c / 3, c % 3)[0] = p.x;
        m.corner[size_t(ui)].at(c / 3, c % 3)[1] = Real(1) - p.y;
    }
    computeNormals(m);
    return m;
}
}  // namespace

OPTIMA_TEST(pipeline, displacement_map_restores_the_distance_to_the_source) {
    const Mesh low = square(0);
    for (Real height : {Real(0.1), Real(-0.04)}) {
        const Mesh high = square(height);
        MeshQuery q;
        q.build(high);
        MappingImage map(32, 32);
        buildMappingImage(low, high, q, {}, map);
        Image img;
        Real scale = Real(0.2), px = 0;
        CHECK(bakeDisplacement(high, low, map, {}, scale, img));
        CHECK_EQ(scale, Real(0.2));  // a given scale is used as it is
        CHECK_EQ(img.channels, 1u);
        CHECK(img.type == Image::SampleType::UInt16);
        img.texelClamped(16, 16, &px);
        CHECK_NEAR((px - 0.5) * 2 * scale, height, 1e-5);
        scale = 0;  // measured: the largest distance, so that the whole range is used
        CHECK(bakeDisplacement(high, low, map, {}, scale, img));
        CHECK_NEAR(scale, std::fabs(height), 1e-6);
        img.texelClamped(3, 29, &px);
        CHECK_NEAR(px, height > 0 ? 1 : 0, 1e-4);

        ImageSaveOptions so;
        so.forceChannels = 1;
        std::vector<uint8_t> png;
        std::string err;
        CHECK(saveImage(img, ImageFormat::PNG, so, png, &err));
        Image back;
        ImageLoadOptions lo;
        lo.forceChannels = 0;
        CHECK(loadImage(png.data(), png.size(), back, lo, &err));
        CHECK(back.type == Image::SampleType::UInt16);
        CHECK(back.channels == 1u && back.bytes == img.bytes);
    }
    // Rebuilding the surface from the map: low point + distance along the low normal lands on the source.
    const Mesh source = symmetricRelief(16, 32, true, [](double x, double y) { return 0.4 * fp::sin(x * 0.5) * fp::cos(y * 0.4); });
    Mesh plane = square(0, 32);
    for (Vec3& p : plane.positions) p.x -= 16;
    MeshQuery q;
    q.build(source);
    MappingSettings ms;
    ms.projection = ProjectionMode::Raycast;
    MappingImage map(128, 128);
    buildMappingImage(plane, source, q, ms, map);
    Image img;
    Real scale = 0;
    CHECK(bakeDisplacement(source, plane, map, {}, scale, img));
    for (uint32_t y = 2; y < 126; y += 5) {
        for (uint32_t x = 2; x < 126; x += 5) {
            Real px = 0;
            img.texelClamped(int(x), int(y), &px);
            const Vec3 p{(Real(x) + Real(0.5)) / 4 - 16, 32 - (Real(y) + Real(0.5)) / 4, (px * 2 - 1) * scale};
            CHECK_MSG(q.distanceToPoint(p) < Real(2e-3), std::to_string(q.distanceToPoint(p)));
        }
    }
}

OPTIMA_TEST(pipeline, opacity_is_composited_through_all_layers) {
    const Mesh low = square(0);
    Mesh layers = square(Real(0.02));  // two sheets over the low square, the upper one over its left half only
    Mesh half = square(Real(0.04));
    for (Vec3& p : half.positions) p.x *= Real(0.5);
    CHECK(layers.append(half));
    Image alpha(4, 4, 4);
    const Real texel[4] = {1, 1, 1, Real(0.5)};
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) alpha.setTexel(x, y, texel);
    }
    MeshQuery q;
    q.build(layers);
    Image img;
    BakeSettings bs;
    CHECK(bakeOpacity(layers, &alpha, q, low, 64, 64, Real(0.1), bs, img));
    Real left = 0, right = 0;
    img.texelClamped(16, 20, &left);
    img.texelClamped(48, 20, &right);
    CHECK_NEAR(left, 0.75, 0.01);
    CHECK_NEAR(right, 0.5, 0.01);
    CHECK(bakeOpacity(half, nullptr, q, low, 64, 64, Real(0.1), bs, img));  // no texture: what is there is opaque
    img.texelClamped(48, 20, &right);
    CHECK_NEAR(right, 1, 0.01);
    MeshQuery hq;
    hq.build(half);
    CHECK(bakeOpacity(half, nullptr, hq, low, 64, 64, Real(0.1), bs, img));
    img.texelClamped(16, 20, &left);
    img.texelClamped(48, 20, &right);
    CHECK_NEAR(left, 1, 0.01);
    CHECK_NEAR(right, 0, 0.01);  // nothing there: transparent, not filled from the neighbours
}

// A ray along the normal has to find the surface it belongs to: the nearest one that faces the same way,
// not a layer further out, the back of a thin wall, or whatever lies behind a surface it misses.
OPTIMA_TEST(pipeline, raycast_projection_takes_the_nearest_surface_facing_the_same_way) {
    const Mesh low = square(0);
    Mesh high = square(Real(0.02));
    const Index own = high.triangleCount();
    CHECK(high.append(square(Real(0.06))));  // a second layer above
    Mesh under = square(Real(-0.005));       // the inner side of a thin wall, facing down
    under.flipOrientation();
    CHECK(high.append(under));
    MeshQuery q;
    q.build(high);
    MappingSettings ms;
    ms.projection = ProjectionMode::Raycast;
    MappingImage map(16, 16);
    buildMappingImage(low, high, q, ms, map);
    for (Index t : map.triangle) CHECK(t < own);

    // Where the normal passes a hole and meets only something far away, the nearest point is the better one.
    Mesh holed = square(Real(0.01));
    for (Vec3& p : holed.positions) p.x *= Real(0.5);
    const Index near = holed.triangleCount();
    CHECK(holed.append(square(Real(0.14))));
    q.build(holed);
    ms.searchDistance = Real(0.5);
    buildMappingImage(low, holed, q, ms, map);
    CHECK(map.triangle[8 * 16 + 8] < near);  // just beside the edge
}

// The same scene at any size and any place gives the same maps: no step or threshold may be absolute.
OPTIMA_TEST(pipeline, bakes_do_not_depend_on_size_or_place) {
    const Mesh lowUnit = square(0);
    Mesh highUnit = square(Real(0.02));
    Image alpha(2, 2, 1);
    const Real halfOpaque = Real(0.5);
    for (int i = 0; i < 4; ++i) alpha.setTexel(i % 2, i / 2, &halfOpaque);
    for (Real size : {Real(1), Real(0.001), Real(1000)}) {
        for (Real away : {Real(0), Real(400)}) {
            Mesh low = lowUnit, high = highUnit;
            for (Mesh* m : {&low, &high}) {
                for (Vec3& p : m->positions) p = (p + Vec3(away)) * size;
            }
            MeshQuery q;
            q.build(high);
            Image img;
            CHECK(bakeOpacity(high, &alpha, q, low, 16, 16, 0, {}, img));
            Real px = 0;
            img.texelClamped(8, 8, &px);
            CHECK_MSG(std::fabs(px - 0.5) < 0.01, std::to_string(px) + " at size " + std::to_string(size) + ", away " + std::to_string(away));
            MappingSettings ms;
            ms.projection = ProjectionMode::Raycast;
            MappingImage map(16, 16);
            buildMappingImage(low, high, q, ms, map);
            Real scale = 0;
            CHECK(bakeDisplacement(high, low, map, {}, scale, img));
            CHECK_NEAR(scale / size, 0.02, away > 0 ? 2e-4 : 1e-5);
        }
    }
}

// Artists stack parts on the same texels. Each texel has one owner, the same for every map.
OPTIMA_TEST(pipeline, displacement_of_stacked_parts_stays_with_one_part) {
    Mesh low = square(0), high = square(Real(0.01));
    Mesh low2 = square(1), high2 = square(Real(1.01));
    CHECK(low.append(low2));
    CHECK(high.append(high2));
    MeshQuery q;
    q.build(high);
    for (uint32_t supersample : {1u, 4u}) {
        MappingSettings ms;
        ms.supersample = supersample;
        MappingImage map(32, 32);
        buildMappingImage(low, high, q, ms, map);
        Image img;
        Real scale = 0, px = 0;
        CHECK(bakeDisplacement(high, low, map, {}, scale, img));
        CHECK_NEAR(scale, 0.01, 1e-5);
        for (int i = 0; i < 32; ++i) {
            img.texelClamped(i, i, &px);
            CHECK_NEAR(px, 1, 1e-3);
        }
    }
}

// The texel belongs to the stacked part that the mapping found a source for, not to the first in the file.
OPTIMA_TEST(pipeline, displacement_of_stacked_parts_follows_the_mapping) {
    Mesh low = square(5), high = square(Real(0.01));
    const Mesh close = square(0);
    CHECK(low.append(close));
    MeshQuery q;
    q.build(high);
    MappingSettings ms;
    ms.searchDistance = Real(0.5);
    MappingImage map(16, 16);
    buildMappingImage(low, high, q, ms, map);
    Image img;
    Real scale = 0;
    CHECK(bakeDisplacement(high, low, map, {}, scale, img));
    CHECK_NEAR(scale, 0.01, 1e-5);
}

// A ray that starts far out still counts every layer once.
OPTIMA_TEST(pipeline, opacity_with_a_long_search_counts_layers_once) {
    const Mesh low = square(0), high = square(Real(0.02));
    Image alpha(2, 2, 1);
    const Real half = Real(0.5);
    for (int i = 0; i < 4; ++i) alpha.setTexel(i % 2, i / 2, &half);
    MeshQuery q;
    q.build(high);
    for (Real reach : {Real(1), Real(100), Real(1000)}) {
        Image img;
        CHECK(bakeOpacity(high, &alpha, q, low, 32, 32, reach, {}, img));
        for (int i = 0; i < 32 * 32; ++i) {
            Real px = 0;
            img.texelClamped(i % 32, i / 32, &px);
            CHECK_MSG(std::fabs(px - 0.5) < 0.01, std::to_string(px) + " with reach " + std::to_string(reach));
        }
    }
}

// Front and back of a leaf share their texels and their plane: the height is measured from one of them,
// not from whichever rounding puts closer.
OPTIMA_TEST(pipeline, displacement_of_a_two_sided_card_has_one_sign) {
    auto tilt = [](Mesh m) {
        for (Vec3& p : m.positions) {
            p = {p.x * Real(0.8) - p.z * Real(0.6), p.y, p.x * Real(0.6) + p.z * Real(0.8)};
            p = Vec3{p.x, p.y * Real(0.923) - p.z * Real(0.3846), p.y * Real(0.3846) + p.z * Real(0.923)} + Vec3(2, 1, 3);
        }
        return m;
    };
    Mesh low = square(0);
    Mesh back = low;
    for (Index t = 0; t < back.triangleCount(); ++t) {
        std::swap(back.indices[t * 3], back.indices[t * 3 + 2]);
        for (auto& c : back.corner) {
            for (uint32_t k = 0; k < c.dim; ++k) std::swap(c.at(t, 0)[k], c.at(t, 2)[k]);
        }
    }
    CHECK(low.append(back));
    low = tilt(low);
    computeNormals(low);
    const Mesh high = tilt(square(Real(0.02)));
    MeshQuery q;
    q.build(high);
    MappingImage map(64, 64);
    buildMappingImage(low, high, q, {}, map);
    Image img;
    Real scale = 0;
    CHECK(bakeDisplacement(high, low, map, {}, scale, img));
    for (int i = 0; i < 64 * 64; ++i) {
        Real px = 0;
        img.texelClamped(i % 64, i / 64, &px);
        CHECK_NEAR(px, 1, 1e-3);
    }
}

// "Locked" is a promise: whatever else goes, the vertex stays, at its exact place.
OPTIMA_TEST(pipeline, locked_vertices_survive_every_reduction) {
    size_t lost = 0, runs = 0;
    for (uint32_t seed = 0; seed < 120; ++seed) {
        Mesh m = seed % 3 == 0 ? makeDenseSphere(6, 8, Real(1)) : symmetricRelief(3 + int(seed % 4), 5 + int(seed % 5), seed % 2 == 0, waves);
        if (seed % 6 == 4) {  // split along x = 0, as by a texture seam
            std::vector<Index> copy(m.vertexCount(), kInvalidIndex);
            for (Index t = 0; t < m.triangleCount(); ++t) {
                Index* c = &m.indices[size_t(t) * 3];
                if (m.positions[c[0]].x + m.positions[c[1]].x + m.positions[c[2]].x < 0) continue;
                for (int k = 0; k < 3; ++k) {
                    if (m.positions[c[k]].x != 0) continue;
                    if (copy[c[k]] == kInvalidIndex) copy[c[k]] = m.addVertex(m.positions[c[k]]);
                    c[k] = copy[c[k]];
                }
            }
        }
        if (seed % 3 == 2) {  // loose flakes next to the rest
            for (Index k = 0; k < 4; ++k) {
                const Index a = m.addVertex({Real(20 + k), 0, 0}), b = m.addVertex({Real(20 + k), 1, 0});
                m.addTriangle(a, b, m.addVertex({Real(20 + k), 0, 1}));
            }
        }
        VertexInfluence influence;
        influence.locks.assign(m.vertexCount(), 0);
        for (Index i = 0; i < m.vertexCount(); ++i) influence.locks[i] = ((i + seed) * 2654435761u >> 16) % 6 == 0;
        for (int mode = 0; mode < 4; ++mode) {
            for (Placement placement : {Placement::Optimal, Placement::OriginalVertices}) {
                SimplifySettings ss;
                ss.triangleRatio = Real(0.02);
                ss.preserveBoundary = mode % 2 == 1;
                ss.symmetry.keep = mode >= 2;
                ss.symmetry.autoDetect = false;
                ss.symmetry.axis = 0;
                ss.placement = placement;
                Mesh out;
                const SimplifyResult r = simplify(m, out, ss, &influence);
                std::vector<uint8_t> present(m.vertexCount(), 0);
                for (Index v = 0; v < out.vertexCount(); ++v) present[r.origin[v]] = out.positions[v] == m.positions[r.origin[v]];
                for (Index i = 0; i < m.vertexCount(); ++i) lost += influence.locks[i] && !present[i];
                ++runs;
            }
        }
    }
    CHECK_MSG(lost == 0, std::to_string(lost) + " locked vertices lost in " + std::to_string(runs) + " runs");
}

// A texture must stay where it is on the surface, whatever the simplifier does to the vertices below it.
OPTIMA_TEST(pipeline, textures_and_colours_stay_in_place) {
    const Index n = 60;
    Mesh m;
    for (Index y = 0; y <= n; ++y) {
        for (Index x = 0; x <= n; ++x) m.addVertex({Real(x) / n, Real(y) / n, 0});
    }
    const int uv = m.requireAttribute(attr::kUv, 2), colour = m.requireAttribute(attr::kColor, 4);
    for (Index y = 0; y < n; ++y) {
        for (Index x = 0; x < n; ++x) {
            const Index a = y * (n + 1) + x;
            m.addTriangle(a, a + 1, a + n + 2);
            m.addTriangle(a, a + n + 2, a + n + 1);
        }
    }
    // Two islands: right of x = 0.5 the texture starts again elsewhere.
    for (Index c = 0; c < m.indices.size(); ++c) {
        const Vec3 p = m.positions[m.indices[c]];
        const Real shift = c / 3 % (2 * n) >= n ? Real(3) : Real(0);
        Real* t = m.corner[size_t(uv)].at(c / 3, c % 3);
        t[0] = p.x + shift;
        t[1] = p.y;
        Real* k = m.corner[size_t(colour)].at(c / 3, c % 3);
        k[0] = p.x; k[1] = p.y; k[2] = 0; k[3] = 1;
    }
    Mesh split = m;
    splitVertexSeams(split);
    const Index seamVertices = split.vertexCount() - m.vertexCount();
    for (Placement placement : {Placement::Optimal, Placement::OriginalVertices}) {
        for (Real ratio : {Real(0.5), Real(0.1), Real(0.02)}) {
            SimplifySettings ss;
            ss.triangleRatio = ratio;
            ss.placement = placement;
            Mesh out;
            simplify(m, out, ss);
            Real worstUv = 0, worstColour = 0;
            for (Index c = 0; c < out.indices.size(); ++c) {
                const Vec3 p = out.positions[out.indices[c]];
                const Real* t = out.corner[size_t(out.findAttribute(attr::kUv))].at(c / 3, c % 3);
                const Real shift = t[0] > Real(1.75) ? Real(3) : Real(0);
                worstUv = std::max({worstUv, std::fabs(t[0] - shift - p.x), std::fabs(t[1] - p.y)});
                const Real* k = out.corner[size_t(out.findAttribute(attr::kColor))].at(c / 3, c % 3);
                worstColour = std::max({worstColour, std::fabs(k[0] - p.x), std::fabs(k[1] - p.y)});
            }
            const std::string where = " at ratio " + std::to_string(ratio);
            CHECK_MSG(worstUv < Real(1e-3), "texture moved by " + std::to_string(worstUv) + where);
            CHECK_MSG(worstColour < Real(1e-3), "colour moved by " + std::to_string(worstColour) + where);
            split = out;
            splitVertexSeams(split);
            CHECK_MSG(split.vertexCount() - out.vertexCount() <= seamVertices, "more seams than before" + where);
        }
    }
}

// A model cut into many texture islands must not lose its shape to its seams.
OPTIMA_TEST(pipeline, many_texture_seams_cost_little_shape) {
    Mesh plain = makeDenseSphere(96, 128, Real(1));
    for (Vec3& p : plain.positions) p = p * Real(1 + 0.2 * fp::sin(5.0 * p.x) * fp::sin(6.0 * p.y + 1) * fp::sin(7.0 * p.z));
    Mesh cut = plain;  // a texture island for every 8 x 8 quads
    const int uv = cut.requireAttribute(attr::kUv, 2);
    for (Index t = 0; t < cut.triangleCount(); ++t) {
        const Vec3 a = cut.positions[cut.indices[t * 3]], b = cut.positions[cut.indices[t * 3 + 1]], c = cut.positions[cut.indices[t * 3 + 2]];
        const Vec3 middle = (a + b + c) * Real(1.0 / 3);
        const Real island = std::floor(middle.x * 4) * 7 + std::floor(middle.y * 4) * 70 + std::floor(middle.z * 4) * 700;
        for (int k = 0; k < 3; ++k) {
            const Vec3 p = cut.positions[cut.indices[t * 3 + Index(k)]];
            cut.corner[size_t(uv)].at(t, k)[0] = p.x + Real(0.3) * p.z + island;
            cut.corner[size_t(uv)].at(t, k)[1] = p.y - Real(0.2) * p.z;
        }
    }
    double error[2] = {0, 0};
    for (int k = 0; k < 2; ++k) {
        SimplifySettings ss;
        ss.triangleRatio = Real(0.1);
        Mesh out;
        simplify(k ? cut : plain, out, ss);
        MeshQuery reduced;
        reduced.build(out);
        for (const Vec3& p : plain.positions) error[k] += double(reduced.distanceToPoint(p)) / plain.vertexCount();
    }
    std::printf("   [info] many seams: error %.6f, without any %.6f\n", error[1], error[0]);
    CHECK(error[1] < error[0] * 1.6);
}

// Models come in metres, millimetres or inches. The same one must be reduced equally well in each.
OPTIMA_TEST(pipeline, the_unit_of_a_model_does_not_matter) {
    Mesh m = makeDenseSphere(48, 64, Real(1));
    const int uv = m.requireAttribute(attr::kUv, 2);
    for (Vec3& p : m.positions) p = p * Real(1 + 0.2 * fp::sin(5.0 * p.x) * fp::sin(6.0 * p.y + 1) * fp::sin(7.0 * p.z));
    for (Index c = 0; c < m.indices.size(); ++c) {
        const Vec3 p = m.positions[m.indices[c]];
        Real* t = m.corner[size_t(uv)].at(c / 3, c % 3);
        t[0] = p.x + Real(0.3) * p.z;
        t[1] = p.y - Real(0.2) * p.z;
    }
    computeNormals(m);
    double least = 1e9, most = 0;
    for (Real size : {Real(1.0 / 1024), Real(1.0 / 32), Real(1), Real(4096), Real(1 << 20)}) {  // powers of two: no rounding
        Mesh scaled = m, out;
        for (Vec3& p : scaled.positions) p = p * size;
        SimplifySettings ss;
        ss.triangleRatio = Real(0.1);
        simplify(scaled, out, ss);
        for (Vec3& p : out.positions) p = p / size;
        MeshQuery reduced;
        reduced.build(out);
        double error = 0;
        for (const Vec3& p : m.positions) error += double(reduced.distanceToPoint(p)) / m.vertexCount();
        least = std::min(least, error);
        most = std::max(most, error);
    }
    std::printf("   [info] the same model in five units: error %.6f to %.6f\n", least, most);
    CHECK(most <= least * 1.02);
}

namespace {
/// An open column along z with `sides` flat sides, each `across` quads wide and `up` quads high.
Mesh sweepColumn(int sides, int across, int up) {
    Mesh m;
    const int around = sides * across;
    for (int z = 0; z <= up; ++z) {
        for (int i = 0; i < around; ++i) {
            const double turn = 6.283185307179586 / sides, a = turn * (i / across), b = a + turn, w = double(i % across) / across;
            m.addVertex({Real((1 - w) * fp::cos(a) + w * fp::cos(b)), Real((1 - w) * fp::sin(a) + w * fp::sin(b)), Real(z) * Real(0.1)});
        }
    }
    for (int z = 0; z < up; ++z) {
        for (int i = 0; i < around; ++i) {
            const Index a = Index(z * around + i), b = Index(z * around + (i + 1) % around), c = b + Index(around), d = a + Index(around);
            m.addTriangle(a, b, c);
            m.addTriangle(a, c, d);
        }
    }
    return m;
}
}  // namespace

// Normals that came with the model stay: hard edges hard, also shallow ones, and smooth surfaces smooth, also when
// they are only dense and shaded flat.
OPTIMA_TEST(pipeline, given_normals_keep_edges_and_smoothness) {
    auto flatShaded = [](Mesh m) {
        const int ni = m.requireAttribute(attr::kNormal, 3);
        for (Index t = 0; t < m.triangleCount(); ++t) {
            const Index* c = &m.indices[size_t(t) * 3];
            const Vec3 n = normalize(triangleNormal(m.positions[c[0]], m.positions[c[1]], m.positions[c[2]]));
            for (int k = 0; k < 3; ++k) std::copy_n(&n.x, 3, m.corner[size_t(ni)].at(t, k));
        }
        return m;
    };
    auto worstAngle = [](const Mesh& out, auto&& expected) {  // degrees
        Real least = 1;
        const CornerAttribute& normals = out.corner[size_t(out.findAttribute(attr::kNormal))];
        for (Index t = 0; t < out.triangleCount(); ++t) {
            const Index* c = &out.indices[size_t(t) * 3];
            for (int k = 0; k < 3; ++k) {
                const Real* n = normals.at(t, k);
                const Vec3 face = normalize(triangleNormal(out.positions[c[0]], out.positions[c[1]], out.positions[c[2]]));
                least = std::min(least, dot(normalize(Vec3{n[0], n[1], n[2]}), expected(out.positions[c[k]], face)));
            }
        }
        return std::acos(std::clamp(double(least), -1.0, 1.0)) * 57.29578;
    };
    SimplifySettings ss;
    ss.triangleRatio = Real(0.1);
    Mesh out;
    // A column with twelve flat sides, thirty degrees apart.
    const Mesh column = flatShaded(sweepColumn(12, 8, 40));
    simplify(column, out, ss);
    CHECK_MSG(worstAngle(out, [](Vec3, Vec3 face) { return face; }) < 1, "the sides of the column are no longer flat");
    // A dense sphere, shaded flat: steps of about two degrees.
    simplify(flatShaded(makeDenseSphere(96, 128, Real(1))), out, ss);
    const double off = worstAngle(out, [](Vec3 p, Vec3) { return normalize(p); });
    CHECK_MSG(off < 4, "normals of the sphere are off by " + std::to_string(off) + " degrees");
}

// Attributes as files really bring them: missing, short, noisy, without influence, and on edges of three triangles.
OPTIMA_TEST(pipeline, imperfect_attributes_do_no_harm) {
    auto sheet = [] {
        Mesh m = symmetricRelief(20, 40, false, [](double x, double y) { return 0.8 * fp::sin(x * 0.3) * fp::cos(y * 0.25); });
        const int uv = m.requireAttribute(attr::kUv, 2);
        for (Index c = 0; c < m.indices.size(); ++c) {
            m.corner[size_t(uv)].at(c / 3, c % 3)[0] = m.positions[m.indices[c]].x / 40;
            m.corner[size_t(uv)].at(c / 3, c % 3)[1] = m.positions[m.indices[c]].y / 40;
        }
        return m;
    };
    SimplifySettings ss;
    ss.triangleRatio = Real(0.1);
    auto reduced = [&](const Mesh& m) {
        Mesh out;
        simplify(m, out, ss);
        CHECK_EQ(validate(out), 0u);
        return out;
    };
    auto normalsAreUnit = [](const Mesh& m) {
        const CornerAttribute& n = m.corner[size_t(m.findAttribute(attr::kNormal))];
        for (Index c = 0; c < m.indices.size(); ++c) {
            const Real* p = n.at(c / 3, c % 3);
            if (!(std::fabs(length(Vec3{p[0], p[1], p[2]}) - 1) < Real(0.01))) return false;
        }
        return true;
    };
    const Mesh plain = sheet();

    Mesh some = plain;  // normals on every other triangle, some not a number, some not of length one
    const int ni = some.requireAttribute(attr::kNormal, 3);
    for (Index t = 0; t < some.triangleCount(); ++t) {
        for (int k = 0; k < 3; ++k) some.corner[size_t(ni)].at(t, k)[2] = t % 2 == 0 ? Real(0) : t % 7 == 0 ? std::numeric_limits<Real>::quiet_NaN() : Real(1.3);
    }
    CHECK(normalsAreUnit(reduced(some)));
    some.corner[size_t(ni)].data.resize(some.corner[size_t(ni)].data.size() / 2);  // and an array that is too short
    CHECK(normalsAreUnit(reduced(some)));

    Mesh noisy = plain;
    for (size_t i = 0; i < noisy.corner[0].data.size(); ++i) noisy.corner[0].data[i] += Real(1e-7) * Real((i * 2654435761u >> 16) % 3);
    Mesh bare = plain, ignored = plain;
    bare.corner.clear();
    for (Index c = 0; c < ignored.indices.size(); ++c) ignored.corner[0].at(c / 3, c % 3)[0] += Real(c / 3 % 5);  // seams everywhere
    MeshQuery q[3];
    double error[3] = {0, 0, 0};
    const Mesh a = reduced(plain), b = reduced(noisy);
    ss.textureImportance = 0;
    const Mesh c = reduced(ignored), d = reduced(bare);
    CHECK(c.positions == d.positions && c.indices == d.indices);
    q[0].build(a);
    q[1].build(b);
    for (const Vec3& p : plain.positions) {
        for (int k = 0; k < 2; ++k) error[k] += double(q[k].distanceToPoint(p));
    }
    CHECK(error[1] < error[0] * 1.1);
    ss.textureImportance = 1;

    // A wall stands on a floor: the edge has three triangles, and the texture of the floor runs on below it.
    Mesh room = symmetricRelief(20, 40, false, [](double, double) { return 0.0; });
    const Index floor = room.triangleCount();
    for (Index x = 5; x < 35; ++x) {
        const Index low = 20 * 41 + x, high = room.addVertex(room.positions[low] + Vec3(0, 0, 5)), next = room.addVertex(room.positions[low + 1] + Vec3(0, 0, 5));
        room.addTriangle(low, low + 1, next);
        room.addTriangle(low, next, high);
    }
    const int ui = room.requireAttribute(attr::kUv, 2);
    for (Index k = 0; k < room.indices.size(); ++k) {
        const Vec3 p = room.positions[room.indices[k]];
        room.corner[size_t(ui)].at(k / 3, k % 3)[0] = p.x / 40 + (k / 3 < floor ? Real(0) : Real(7));
        room.corner[size_t(ui)].at(k / 3, k % 3)[1] = (p.y + p.z) / 40;
    }
    const Mesh less = reduced(room);
    for (Index k = 0; k < less.indices.size(); ++k) {
        const Vec3 p = less.positions[less.indices[k]];
        const Real* t = less.corner[size_t(less.findAttribute(attr::kUv))].at(k / 3, k % 3);
        if (t[0] < 3) CHECK_MSG(std::fabs(t[0] - p.x / 40) + std::fabs(t[1] - (p.y + p.z) / 40) < Real(2e-3), "the floor is torn");
    }

    // The tip of a cone: each step around it is small, but they go all the way round.
    Mesh cone;
    for (int ring = 0; ring <= 30; ++ring) {
        for (int i = 0; i < 60; ++i) cone.addVertex({Real(ring * fp::cos(i * 0.10471975511966)), Real(ring * fp::sin(i * 0.10471975511966)), Real(-ring)});
    }
    for (Index r = 0; r < 30; ++r) {
        for (Index i = 0; i < 60; ++i) {
            const Index p0 = r * 60 + i, p1 = r * 60 + (i + 1) % 60, p2 = p1 + 60, p3 = p0 + 60;
            cone.addTriangle(p0, p3, p2);
            if (r > 0) cone.addTriangle(p0, p2, p1);
        }
    }
    weldVertices(cone);
    computeNormals(cone);
    ss.triangleRatio = Real(0.3);
    const Mesh tip = reduced(cone);
    Real least = 1;
    for (Index k = 0; k < tip.indices.size(); ++k) {
        const Index* i = &tip.indices[size_t(k) / 3 * 3];
        const Real* n = tip.corner[size_t(tip.findAttribute(attr::kNormal))].at(k / 3, k % 3);
        least = std::min(least, dot(Vec3{n[0], n[1], n[2]}, normalize(triangleNormal(tip.positions[i[0]], tip.positions[i[1]], tip.positions[i[2]]))));
    }
    CHECK_MSG(least > Real(0.85), "a normal is " + std::to_string(std::acos(double(least)) * 57.3) + " degrees off its face");
}

// ---------------------------------------------------------------- charts of regenerated atlases
namespace {
/// A grid of `rows` by `columns` quads, its columns closed to a ring when `around`, also its rows when `along`.
Mesh sweep(int rows, int columns, bool around, bool along, Vec3 (*at)(double, double)) {
    Mesh m;
    const int w = around ? columns : columns + 1, h = along ? rows : rows + 1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) m.addVertex(at(double(x) / columns, double(y) / rows));
    }
    auto id = [&](int y, int x) { return Index((y % h) * w + x % w); };
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < columns; ++x) {
            m.addTriangle(id(y, x), id(y, x + 1), id(y + 1, x + 1));
            m.addTriangle(id(y, x), id(y + 1, x + 1), id(y + 1, x));
        }
    }
    return m;
}
constexpr double kTurn = 6.283185307179586;
Vec3 onTube(double u, double v) { return {Real(fp::cos(kTurn * u)), Real(fp::sin(kTurn * u)), Real(4 * v)}; }
Vec3 onCone(double u, double v) {
    const double r = 0.2 + 0.7 * v;
    return {Real(r * fp::cos(kTurn * u)), Real(r * fp::sin(kTurn * u)), Real(3 * v)};
}
Vec3 onTorus(double u, double v) {
    const double r = 2 + 0.7 * fp::cos(kTurn * u);
    return {Real(r * fp::cos(kTurn * v)), Real(r * fp::sin(kTurn * v)), Real(0.7 * fp::sin(kTurn * u))};
}

AtlasResult regenerate(Mesh& m, uint32_t size = 512) {
    AtlasSettings as;
    as.width = as.height = size;
    as.mode = ChartMode::Regenerate;
    return generateAtlas(m, as);
}

/// Texels of a size x size atlas whose centre lies inside two triangles; `flipped` counts triangles that
/// have an area on the surface but none, or a negative one, in the atlas.
size_t texelsUsedTwice(const Mesh& m, int size, size_t& flipped) {
    const CornerAttribute& uv = m.corner[size_t(m.findAttribute(attr::kUv))];
    std::vector<uint8_t> used(size_t(size) * size, 0);
    size_t twice = 0;
    flipped = 0;
    bool first = true, positive = true;
    for (Index t = 0; t < m.triangleCount(); ++t) {
        double x[3], y[3];
        for (uint32_t k = 0; k < 3; ++k) { x[k] = double(uv.at(t, k)[0]) * size; y[k] = double(uv.at(t, k)[1]) * size; }
        const double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        const Index* c = &m.indices[size_t(t) * 3];
        if (triangleArea(m.positions[c[0]], m.positions[c[1]], m.positions[c[2]]) > Real(1e-9)) {
            if (first) { positive = area > 0; first = false; }
            flipped += area == 0 || (area > 0) != positive;
        }
        if (area == 0) continue;
        const int x0 = std::max(0, int(std::min({x[0], x[1], x[2]}))), x1 = std::min(size - 1, int(std::max({x[0], x[1], x[2]})));
        const int y0 = std::max(0, int(std::min({y[0], y[1], y[2]}))), y1 = std::min(size - 1, int(std::max({y[0], y[1], y[2]})));
        for (int j = y0; j <= y1; ++j) {
            for (int i = x0; i <= x1; ++i) {
                bool inside = true;
                for (int k = 0; k < 3 && inside; ++k) {
                    const int n = (k + 1) % 3;
                    inside = ((x[n] - x[k]) * (j + 0.5 - y[k]) - (y[n] - y[k]) * (i + 0.5 - x[k])) / area > 1e-3;
                }
                if (!inside) continue;
                twice += used[size_t(j) * size + i];
                used[size_t(j) * size + i] = 1;
            }
        }
    }
    return twice;
}
}  // namespace

// A sheet that is only bent needs no more than one cut, and nothing is stretched.
OPTIMA_TEST(pipeline, bent_sheets_unroll_into_one_chart) {
    const Mesh shapes[] = {sweep(20, 32, true, false, onTube), sweep(20, 32, true, false, onCone)};
    for (Mesh m : shapes) {
        const AtlasResult r = regenerate(m);
        CHECK_EQ(r.charts, 1u);
        CHECK_MSG(r.maxStretch < Real(0.01), std::to_string(r.maxStretch));
    }
}

// A plate with many boxes: a large sheet that can take none of its neighbours must not try them all. And many
// charts are still packed tightly.
OPTIMA_TEST(pipeline, many_charts_are_found_fast_and_packed_tightly) {
    const int boxes = 40;
    Mesh m;
    std::vector<std::vector<Index>> low(3 * boxes + 1), high = low;
    for (int y = 0; y <= 3 * boxes; ++y) {
        for (int x = 0; x <= 3 * boxes; ++x) {
            low[y].push_back(m.addVertex({Real(x), Real(y), 0}));
            high[y].push_back(x % 3 != 0 && y % 3 != 0 ? m.addVertex({Real(x), Real(y), 1}) : kInvalidIndex);
        }
    }
    auto quad = [&](Index a, Index b, Index c, Index d) { m.addTriangle(a, b, c); m.addTriangle(a, c, d); };
    for (int y = 0; y < 3 * boxes; ++y) {
        for (int x = 0; x < 3 * boxes; ++x) {
            const bool top = x % 3 == 1 && y % 3 == 1;
            auto& level = top ? high : low;
            quad(level[y][x], level[y][x + 1], level[y + 1][x + 1], level[y + 1][x]);
            if (!top) continue;
            const int cx[5] = {x, x + 1, x + 1, x, x}, cy[5] = {y, y, y + 1, y + 1, y};
            for (int k = 0; k < 4; ++k) quad(low[cy[k]][cx[k]], low[cy[k + 1]][cx[k + 1]], high[cy[k + 1]][cx[k + 1]], high[cy[k]][cx[k]]);
        }
    }
    const AtlasResult r = regenerate(m, 2048);
    size_t flipped = 0;
    CHECK_EQ(texelsUsedTwice(m, 2048, flipped), size_t(0));
    CHECK_EQ(flipped, size_t(0));
    std::printf("   [info] plate with %d boxes: %u charts, fill %.2f, %.2f s\n", boxes * boxes, r.charts, double(r.fillRatio), r.seconds);
    CHECK(r.charts > 256);
    CHECK(r.fillRatio > Real(0.4));
}

// Every texel belongs to one place on the surface, or a bake would mix two of them.
OPTIMA_TEST(pipeline, charts_never_flip_or_cover_themselves) {
    Mesh lumpy = makeDenseSphere(48, 64, Real(1)), spiky = makeDenseSphere(24, 32, Real(1));
    for (Vec3& p : lumpy.positions) p = p * Real(1 + 0.25 * fp::sin(7.0 * p.x) * fp::sin(6.0 * p.y + 1) * fp::sin(8.0 * p.z));
    for (Index i = 0; i < spiky.vertexCount(); ++i) spiky.positions[i] = spiky.positions[i] * (i % 3 == 0 ? Real(1.6) : Real(1));
    Mesh painted = lumpy;
    painted.materials.assign(painted.triangleCount(), 0);
    for (Index t = 0; t < painted.triangleCount(); ++t) painted.materials[t] = painted.positions[painted.indices[t * 3]].y > 0;
    Mesh broken = sweep(12, 24, true, true, onTorus);  // a fin on an edge, two parts that touch in a point, slivers
    const Index tip = broken.addVertex({0, 0, 3});
    broken.addTriangle(0, 1, tip);
    const Index far1 = broken.addVertex({5, 5, 5}), far2 = broken.addVertex({5, 6, 5});
    broken.addTriangle(tip, far1, far2);
    broken.addTriangle(0, 1, 1);
    broken.addTriangle(2, 3, broken.addVertex((broken.positions[2] + broken.positions[3]) * Real(0.5) + Vec3(0, 0, Real(5e-4))));

    // Closed T-junctions, as `repair` leaves them: a triangle without area fills each one.
    const Mesh hills = sweep(20, 20, false, false, [](double u, double v) {
        auto onGrid = [](double x) { return Real(int(x * 1024 + 2048.5) - 2048) / Real(1024); };  // so that middles are exact
        return Vec3{onGrid(4 * u), onGrid(4 * v), onGrid(0.4 * fp::sin(5 * u) * fp::cos(6 * v))};
    });
    Mesh closed;
    closed.positions = hills.positions;
    for (Index t = 0; t < hills.triangleCount(); ++t) {
        const Index a = hills.indices[t * 3], b = hills.indices[t * 3 + 1], c = hills.indices[t * 3 + 2];
        if (t % 3 != 0) { closed.addTriangle(a, b, c); continue; }
        const Index middle = closed.addVertex((closed.positions[a] + closed.positions[b]) * Real(0.5));
        closed.addTriangle(a, middle, c);
        closed.addTriangle(middle, b, c);
        closed.addTriangle(a, b, middle);
    }
    // Twice around a point: flat everywhere, but no flat sheet.
    Mesh winding;
    winding.addVertex({0, 0, 0});
    for (int k = 0; k < 16; ++k) winding.addVertex({Real(fp::cos(k * 0.7853981633974483)), Real(fp::sin(k * 0.7853981633974483)), 0});
    for (Index k = 0; k < 16; ++k) winding.addTriangle(0, 1 + k, 1 + (k + 1) % 16);

    struct Case { const char* name; Mesh mesh; uint32_t most; };
    Case cases[] = {{"sphere", makeDenseSphere(24, 32, Real(1)), 8}, {"torus", sweep(16, 32, true, true, onTorus), 8},
                    {"lumpy", lumpy, 40}, {"spiky", spiky, 400}, {"painted", painted, 50}, {"broken", broken, 16},
                    {"closed", closed, 16}, {"winding", winding, 4}};
    for (Case& c : cases) {
        const AtlasResult r = regenerate(c.mesh, 1024);
        size_t flipped = 0;
        const size_t twice = texelsUsedTwice(c.mesh, 1024, flipped);
        std::printf("   [info] %s: %u triangles in %u charts, fill %.2f, stretch %.3f at most\n", c.name, c.mesh.triangleCount(),
                    r.charts, double(r.fillRatio), double(r.maxStretch));
        CHECK_MSG(twice == 0, std::string(c.name) + ": " + std::to_string(twice) + " texels used twice");
        CHECK_MSG(flipped == 0, std::string(c.name) + ": " + std::to_string(flipped) + " flipped triangles");
        CHECK_EQ(r.mappedTriangles, c.mesh.triangleCount());
        CHECK_MSG(r.charts <= c.most, std::string(c.name) + ": " + std::to_string(r.charts) + " charts");
        CHECK_MSG(r.maxStretch <= Real(0.31), std::string(c.name) + ": stretch " + std::to_string(r.maxStretch));
        if (c.mesh.materials.size() == c.mesh.triangleCount()) CHECK(r.charts >= 2);
    }
}

// The numbers must show what distance does not: a texture that slipped, normals that turned, area that is gone.
OPTIMA_TEST(pipeline, measured_change_shows_texture_normals_and_area) {
    Mesh m;
    for (Index y = 0; y <= 20; ++y) {
        for (Index x = 0; x <= 20; ++x) m.addVertex({Real(x), Real(y), 0});
    }
    for (Index y = 0; y < 20; ++y) {
        for (Index x = 0; x < 20; ++x) {
            const Index a = y * 21 + x;
            m.addTriangle(a, a + 1, a + 22);
            m.addTriangle(a, a + 22, a + 21);
        }
    }
    const int uv = m.requireAttribute(attr::kUv, 2);
    for (Index c = 0; c < m.indices.size(); ++c) {
        m.corner[size_t(uv)].at(c / 3, c % 3)[0] = m.positions[m.indices[c]].x * Real(0.05);
        m.corner[size_t(uv)].at(c / 3, c % 3)[1] = m.positions[m.indices[c]].y * Real(0.05);
    }
    computeNormals(m);
    const double diag = double(m.bounds().diagonal());
    const SurfaceChange none = measureChange(m, m);
    CHECK_NEAR(none.maxDistance, 0, 1e-6);
    CHECK_NEAR(none.normalAngle, 0, 0.1);
    CHECK_NEAR(none.textureSlip, 0, 1e-6);
    CHECK_NEAR(none.area, 1, 1e-6);

    Mesh slipped = m;  // by two units, in the texture only
    for (Index c = 0; c < m.indices.size(); ++c) slipped.corner[size_t(uv)].at(c / 3, c % 3)[0] += Real(0.1);
    CHECK_NEAR(measureChange(m, slipped).textureSlip, 2 / diag, 1e-4);
    CHECK_NEAR(measureChange(m, slipped).maxDistance, 0, 1e-6);

    Mesh turned = m;  // all normals by thirty degrees
    for (Index c = 0; c < m.indices.size(); ++c) {
        Real* n = turned.corner[size_t(m.findAttribute(attr::kNormal))].at(c / 3, c % 3);
        n[0] = Real(0.5);
        n[2] = Real(0.8660254);
    }
    CHECK_NEAR(measureChange(m, turned).normalAngle, 30, 0.1);

    Mesh half = m;
    half.indices.resize(half.indices.size() / 2);
    for (auto& a : half.corner) a.resizeFor(half.triangleCount());
    const SurfaceChange lost = measureChange(m, half);
    CHECK_NEAR(lost.area, 0.5, 1e-5);
    CHECK_NEAR(lost.meanDistance, 2.5 / diag, 0.02 / diag);  // half of the points, five units away on average
    CHECK_NEAR(lost.maxDistance, 10 / diag, 1e-5);
    CHECK_NEAR(measureChange(half, m).maxDistance * half.bounds().diagonal(), 10, 1e-3);  // the same when it was added
    CHECK(measureChange(m, Mesh{}).area == 0);
    CHECK(describe(measureChange(m, Mesh{})) == "nothing is left");
    Mesh spike = m;  // a needle has hardly any area
    spike.addTriangle(spike.addVertex({10, 10, 0}), spike.addVertex({Real(10.001), 10, 0}), spike.addVertex({10, 10, 30}));
    for (auto& a : spike.corner) a.resizeFor(spike.triangleCount());
    CHECK_NEAR(measureChange(spike, m).maxDistance * spike.bounds().diagonal(), 30, 1e-2);
    for (Real scale : {Real(1e-15), Real(1e15)}) {
        Mesh large = m, part = half;
        for (Vec3& p : large.positions) p = p * scale;
        for (Vec3& p : part.positions) p = p * scale;
        CHECK_NEAR(measureChange(large, part).area, 0.5, 1e-5);
    }
    SurfaceChange far;
    far.normalAngle = Real(123.4);
    far.meanDistance = Real(0.000341);
    CHECK(describe(far) == "distance 0.034% of the size on average, largest found 0%; normals 123 degrees; area 100%");
    CHECK(describe(lost).find("area 50") != std::string::npos);
}

// The tip of a thin fin can slide to its root inside the plane of the fin. The planes around it do not mind, but the
// fin is gone: in one collapse the largest distance used to jump from 2% of the model to 12%.
OPTIMA_TEST(pipeline, thin_fins_do_not_vanish_in_one_collapse) {
    const int along = 54, around = 48;
    const double pi = 3.14159265358979;
    for (double thickness : {0.002, 0.004, 0.008}) {
        Mesh m;
        // Around the body, dense where the two fins stand out: heights from the side (0) to the top (1).
        std::vector<double> height;
        const double root = 2.2 * thickness / 0.22;
        for (int i = 0; i < 5; ++i) height.push_back(root * i / 5);
        for (int i = 0; i < 8; ++i) height.push_back(root + (1 - root) * fp::sin(pi / 2 * i / 7));
        std::vector<std::pair<double, double>> ring;
        auto across = [](double h) { return std::sqrt(std::max(0.0, 1 - h * h)); };
        for (int i = 0; i < 12; ++i) ring.push_back({across(height[size_t(i)]), height[size_t(i)]});
        for (int i = 12; i > 0; --i) ring.push_back({-across(height[size_t(i)]), height[size_t(i)]});
        for (int i = 0; i < 12; ++i) ring.push_back({-across(height[size_t(i)]), -height[size_t(i)]});
        for (int i = 12; i > 0; --i) ring.push_back({across(height[size_t(i)]), -height[size_t(i)]});
        m.addVertex({0, 0, 1});
        for (int j = 1; j < along; ++j) {
            const double z = fp::cos(pi * j / along), body = 0.22 * across(z);
            for (const auto& [c, h] : ring) {
                const double y = body * (1 + 0.3 * fp::cos(14 * z) * h * h) * h, u = y / thickness, e = (z - 0.1) / 0.16;
                const double out = 0.28 * fp::exp(-u * u) * fp::exp(-e * e * e * e);
                m.addVertex({Real(body * (1 + 0.3 * fp::cos(14 * z) * h * h) * c + (c < 0 ? -out : out)), Real(y), Real(z - 0.57 * out)});
            }
        }
        const Index last = m.addVertex({0, 0, -1});
        auto at = [&](int j, int i) { return Index(1 + (j - 1) * around + i % around); };
        for (int i = 0; i < around; ++i) {
            m.addTriangle(0, at(1, i), at(1, i + 1));
            for (int j = 1; j + 1 < along; ++j) {
                m.addTriangle(at(j, i), at(j + 1, i), at(j + 1, i + 1));
                m.addTriangle(at(j, i), at(j + 1, i + 1), at(j, i + 1));
            }
            m.addTriangle(at(along - 1, i), last, at(along - 1, i + 1));
        }
        for (bool symmetric : {false, true}) {
            for (Index triangles : {200u, 150u, 120u, 100u, 80u}) {
                SimplifySettings ss;
                ss.useTriangleRatio = false;
                ss.useTriangleCount = true;
                ss.triangleCount = triangles;
                ss.symmetry.keep = symmetric;
                Mesh out;
                simplify(m, out, ss);
                CHECK(out.triangleCount() <= triangles);
                CHECK(measureChange(m, out).maxDistance < Real(0.08));  // a lost fin is 0.12, a shorter one up to 0.07
            }
        }
        // Pairs go together, so it must not matter which of the two fins somebody cares for.
        for (Index triangles : {200u, 150u, 120u, 100u}) {
            Real distance[2];
            for (int side : {0, 1}) {
                VertexInfluence care;
                for (const Vec3& p : m.positions) care.weights.push_back((side ? p.x : -p.x) > Real(0.23) ? Real(100) : Real(1));
                SimplifySettings ss;
                ss.useTriangleRatio = false;
                ss.useTriangleCount = true;
                ss.triangleCount = triangles;
                ss.symmetry.keep = true;
                Mesh out;
                simplify(m, out, ss, &care);
                distance[side] = measureChange(m, out).maxDistance;
            }
            CHECK_NEAR(distance[0], distance[1], 5e-4);
        }
    }
}

namespace {
/// A round trunk and `leaves` cards of two triangles around its top, in two materials. Corners of cards are shared.
Mesh leafyTree(int leaves) {
    Mesh m;
    const Index up = 40, around = 24;
    const int uv = m.requireAttribute(attr::kUv, 2);
    for (Index y = 0; y <= up; ++y) {
        for (Index i = 0; i < around; ++i) {
            const double a = 6.283185307179586 * i / around, r = 0.25 - 0.004 * y;
            m.addVertex({Real(r * fp::cos(a)), Real(0.1) * Real(y), Real(r * fp::sin(a))});
        }
    }
    auto add = [&](Index a, Index b, Index c, Index material) {
        m.addTriangle(a, b, c);
        m.materials.resize(m.triangleCount(), material);
        m.materials.back() = material;
        for (auto& x : m.corner) x.resizeFor(m.triangleCount());
    };
    for (Index y = 0; y < up; ++y) {
        for (Index i = 0; i < around; ++i) {
            const Index a = y * around + i, b = y * around + (i + 1) % around;
            add(a, b + around, b, 0);
            add(a, a + around, b + around, 0);
        }
    }
    uint32_t h = 5;
    auto next = [&] { h = h * 1664525u + 1013904223u; return Real(double(h >> 8) / 8388608.0 - 1); };
    for (int k = 0; k < leaves; ++k) {
        const Vec3 middle = Vec3(0, 4, 0) + normalize(Vec3{next(), next(), next()}) * Real(1 + 0.6 * next());
        const Vec3 side = normalize(Vec3{next(), next(), next()}), wide = normalize(cross(side, Vec3{next(), 1, next()}));
        const Real size = Real(0.07) + Real(0.02) * next();
        const Index a = m.addVertex(middle - side * size - wide * size), b = m.addVertex(middle + side * size - wide * size);
        const Index c = m.addVertex(middle + side * size + wide * size), d = m.addVertex(middle - side * size + wide * size);
        add(a, b, c, 1);
        add(a, c, d, 1);
        const Real corner[6][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 1}, {1, 0}, {0, 0}};
        for (int c6 = 0; c6 < 6; ++c6) std::copy_n(corner[c6], 2, m.corner[size_t(uv)].at(m.triangleCount() - 2 + Index(c6) / 3, c6 % 3));
    }
    computeNormals(m);
    return m;
}
}  // namespace

// Leaves are kept or dropped whole, and those that stay cover what all of them covered. The trunk gets its share.
OPTIMA_TEST(pipeline, trees_keep_their_leaves_and_their_trunk) {
    const Mesh tree = leafyTree(1000);
    auto leafArea = [](const Mesh& m) {
        double area = 0;
        for (Index t = 0; t < m.triangleCount(); ++t) {
            if (m.materials[t] == 1) area += double(triangleArea(m.positions[m.indices[t * 3]], m.positions[m.indices[t * 3 + 1]], m.positions[m.indices[t * 3 + 2]]));
        }
        return area;
    };
    std::vector<uint8_t> before(tree.vertexCount(), 1);
    for (Real ratio : {Real(0.5), Real(0.25), Real(0.1), Real(0.02)}) {
        SimplifySettings ss;
        ss.triangleRatio = ratio;
        Mesh out;
        const SimplifyResult r = simplify(tree, out, ss);
        CHECK_EQ(validate(out), 0u);
        CHECK_EQ(r.cardsBefore, 1000u);
        CHECK_EQ(r.origin.size(), size_t(out.vertexCount()));
        CHECK(out.triangleCount() <= ss.triangleTarget(tree));
        CHECK(out.triangleCount() * 10 >= ss.triangleTarget(tree) * 9);
        CHECK_NEAR(leafArea(out) / leafArea(tree), 1, 1e-3);
        const Index leaves = Index(std::count(out.materials.begin(), out.materials.end(), Index{1}));
        CHECK_EQ(leaves, r.cardsAfter * 2);
        const double trunk = double(out.triangleCount() - leaves);
        CHECK_NEAR(trunk / 1920, ratio, 0.01);
        // Every leaf still shows its whole picture, and each level only drops leaves of the level before.
        const CornerAttribute& uv = out.corner[size_t(out.findAttribute(attr::kUv))];
        std::vector<uint8_t> here(tree.vertexCount(), 0);
        for (Index t = 0; t < out.triangleCount(); ++t) {
            if (out.materials[t] != 1) continue;
            const double shown = std::fabs((uv.at(t, 1)[0] - uv.at(t, 0)[0]) * (uv.at(t, 2)[1] - uv.at(t, 0)[1]) - (uv.at(t, 2)[0] - uv.at(t, 0)[0]) * (uv.at(t, 1)[1] - uv.at(t, 0)[1]));
            CHECK_NEAR(shown, 1, 1e-6);
            for (int k = 0; k < 3; ++k) {
                const Index v = r.origin[out.indices[t * 3 + Index(k)]];
                CHECK(before[v]);
                here[v] = 1;
            }
        }
        before = here;
    }

    // Not for closed parts, for few of them, or when somebody holds a leaf.
    SimplifySettings ss;
    ss.triangleRatio = Real(0.25);
    Mesh out;
    CHECK_EQ(simplify(leafyTree(50), out, ss).cardsBefore, 0u);
    VertexInfluence hold;
    hold.locks.assign(tree.vertexCount(), 0);
    hold.locks[tree.vertexCount() - 1] = 1;
    const SimplifyResult held = simplify(tree, out, ss, &hold);
    CHECK_EQ(held.cardsBefore, 999u);
    CHECK(std::count(held.origin.begin(), held.origin.end(), tree.vertexCount() - 1) == 1);
    Mesh loose = tree;  // every triangle with vertices of its own, as many files have it: the same leaves
    loose.positions.clear();
    for (Index c = 0; c < tree.indices.size(); ++c) {
        loose.positions.push_back(tree.positions[tree.indices[c]]);
        loose.indices[c] = c;
    }
    CHECK_EQ(simplify(loose, out, ss).cardsBefore, 1000u);
    ss.keepCardArea = false;
    CHECK_EQ(simplify(tree, out, ss).cardsBefore, 0u);

}

// What looks like leaves at first sight and is not, and leaves that come in other ways.
OPTIMA_TEST(pipeline, only_leaves_are_thinned_out) {
    auto quad = [](Mesh& m, Vec3 at, Vec3 x, Vec3 y, Index material) {
        const Index a = m.addVertex(at), b = m.addVertex(at + x), c = m.addVertex(at + x + y), d = m.addVertex(at + y);
        m.addTriangle(a, b, c, material);
        m.addTriangle(a, c, d, material);
    };
    auto areaWith = [](const Mesh& m, Index material) {
        double area = 0;
        for (Index t = 0; t < m.triangleCount(); ++t) {
            if (m.materials[t] == material) area += double(triangleArea(m.positions[m.indices[t * 3]], m.positions[m.indices[t * 3 + 1]], m.positions[m.indices[t * 3 + 2]]));
        }
        return area;
    };
    SimplifySettings ss;
    ss.triangleRatio = Real(0.1);
    Mesh out;

    Mesh windows;  // a tower: panes on four sides
    for (Index side = 0; side < 4; ++side) {
        const double a = 1.5707963267948966 * side;
        const Vec3 out1{Real(fp::cos(a)), Real(fp::sin(a)), 0}, along{Real(-fp::sin(a)), Real(fp::cos(a)), 0};
        for (Index i = 0; i < 60; ++i) quad(windows, out1 + along * (Real(i % 6) * Real(0.3) - Real(0.9)) + Vec3(0, 0, Real(i / 6) * Real(0.4)), along * Real(0.2), Vec3(0, 0, Real(0.25)), 0);
    }
    CHECK_EQ(simplify(windows, out, ss).cardsBefore, 0u);

    Mesh village;  // houses turned in all directions, eight panes each
    for (Index house = 0; house < 49; ++house) {
        const double turn = 2.399963 * house;
        const Vec3 middle{Real(house % 7) * 11, Real(house / 7) * 11, 0};
        for (Index side = 0; side < 4; ++side) {
            const double a = turn + 1.5707963267948966 * side;
            const Vec3 front{Real(fp::cos(a)), Real(fp::sin(a)), 0}, along{Real(-fp::sin(a)), Real(fp::cos(a)), 0};
            for (Real at : {Real(-2), Real(1)}) quad(village, middle + front * Real(3) + along * at + Vec3(0, 0, 2), along, Vec3(0, 0, 1), 0);
        }
    }
    CHECK_EQ(simplify(village, out, ss).cardsBefore, 0u);

    Mesh dark = leafyTree(500);  // normals that are there and say nothing
    const int given = dark.findAttribute(attr::kNormal);
    std::fill(dark.corner[size_t(given)].data.begin(), dark.corner[size_t(given)].data.end(), Real(0));
    CHECK_EQ(simplify(dark, out, ss).cardsBefore, 500u);
    for (Index t = 0; t < out.triangleCount(); ++t) {
        const Real* n = out.corner[size_t(out.findAttribute(attr::kNormal))].at(t, 0);
        CHECK_NEAR(length(Vec3{n[0], n[1], n[2]}), 1, 1e-3);
    }

    Mesh tree = leafyTree(500);
    tree.corner.clear();
    quad(tree, {-10, 0, -10}, {20, 0, 0}, {0, 0, 20}, 1);  // ground with the material of the leaves
    SimplifyResult r = simplify(tree, out, ss);
    CHECK_EQ(r.cardsBefore, 500u);
    CHECK_NEAR(measureChange(tree, out).area, 1, 0.01);  // 400 of the ground, 8 of the leaves
    CHECK(out.bounds().diagonal() > Real(28));
    const int normals = out.findAttribute(attr::kNormal);  // the input had none
    CHECK(normals >= 0);
    for (Index t = 0; t < out.triangleCount(); ++t) CHECK_NEAR(length(Vec3{out.corner[size_t(normals)].at(t, 0)[0], out.corner[size_t(normals)].at(t, 0)[1], out.corner[size_t(normals)].at(t, 0)[2]}), 1, 1e-3);

    Mesh both = leafyTree(500);  // leaves with a back
    both.corner.clear();
    for (Index t = 0, n = both.triangleCount(); t < n; ++t) {
        if (both.materials[t] != 1) continue;
        both.addTriangle(both.indices[t * 3], both.indices[t * 3 + 2], both.indices[t * 3 + 1], 1);
    }
    CHECK_EQ(simplify(both, out, ss).cardsBefore, 500u);
    CHECK_NEAR(areaWith(out, 1) / areaWith(both, 1), 1, 1e-3);

    Mesh many = leafyTree(500);  // each leaf with a material of its own: the count still holds
    Index leaf = 0;
    for (Index t = 0; t < many.triangleCount(); ++t) if (many.materials[t] == 1) many.materials[t] = 1 + leaf++ / 2;
    r = simplify(many, out, ss);
    CHECK(out.triangleCount() <= ss.triangleTarget(many));
    CHECK_EQ(r.cardsAfter * 2, Index(std::count_if(out.materials.begin(), out.materials.end(), [](Index m) { return m > 0; })));

    tree = leafyTree(500);
    VertexInfluence care;  // some leaves weigh more: those are left to the rest
    care.weights.assign(tree.vertexCount(), Real(1));
    for (Index i = 0; i < 40; ++i) care.weights[tree.vertexCount() - 1 - i] = 1000;
    r = simplify(tree, out, ss, &care);
    CHECK_EQ(r.cardsBefore, 490u);
    CHECK_EQ(std::count_if(r.origin.begin(), r.origin.end(), [&](Index v) { return v + 40 >= tree.vertexCount(); }), 40);

    VertexInfluence trunk;  // hardly a leaf fits: it must not become as large as the tree
    trunk.locks.assign(tree.vertexCount(), 0);
    std::fill_n(trunk.locks.begin(), 41 * 24, uint8_t(1));
    ss.useTriangleRatio = false;
    ss.useTriangleCount = true;
    ss.triangleCount = 1924;
    simplify(tree, out, ss, &trunk);
    CHECK(out.bounds().diagonal() < tree.bounds().diagonal() * Real(1.3));
}

// Cloth and leaves enclose nothing. Voxels gave them a front and a back that cut each other in hundreds of places.
OPTIMA_TEST(pipeline, remeshed_sheets_have_two_sides_that_do_not_cut) {
    Mesh cloth;
    const int n = 60;
    for (int y = 0; y <= n; ++y) {
        for (int x = 0; x <= n; ++x) {
            const double s = double(x) / n, t = double(y) / n;
            cloth.addVertex({Real(2 * s - 1), Real(2 * t - 1), Real(0.12 * fp::sin(7 * s + 2 * t) * fp::cos(5 * t))});
        }
    }
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const Index a = Index(y * (n + 1) + x), material = x < n / 2 ? 0 : 1;
            cloth.addTriangle(a, a + 1, a + n + 2, material);
            cloth.addTriangle(a, a + n + 2, a + n + 1, material);
        }
    }
    RemeshSettings rs;
    rs.onScreenSize = 60;
    rs.preserveMaterials = true;
    Mesh out;
    const RemeshResult r = remesh(cloth, out, rs);
    CHECK_EQ(validate(out), 0u);
    CHECK_EQ(r.trianglesAfterReduction, out.triangleCount());
    auto edgesWithTwo = [](const Mesh& m) {  // and nothing else
        std::map<std::pair<Index, Index>, int> edges;
        for (Index c = 0; c < m.indices.size(); ++c) {
            const Index a = m.indices[c], b = m.indices[c % 3 == 2 ? c - 2 : c + 1];
            ++edges[{std::min(a, b), std::max(a, b)}];
        }
        return std::all_of(edges.begin(), edges.end(), [](const auto& e) { return e.second == 2; });
    };
    CHECK(edgesWithTwo(out));
    CHECK_NEAR(out.surfaceArea() / cloth.surfaceArea(), 2, 0.03);
    CHECK(measureChange(cloth, out).maxDistance < Real(0.005));
    size_t cuts = 0;
    for (Index s = 0; s < out.triangleCount(); ++s) {
        for (Index t = 0; t < out.triangleCount(); ++t) {
            const Index *a = &out.indices[s * 3], *b = &out.indices[t * 3];
            if (std::any_of(a, a + 3, [&](Index v) { return v == b[0] || v == b[1] || v == b[2]; })) continue;
            for (int k = 0; k < 3; ++k) {
                const Vec3 p = out.positions[a[k]], q = out.positions[a[(k + 1) % 3]];
                Real at, u, v;
                cuts += intersectRayTriangle(p, q - p, out.positions[b[0]], out.positions[b[1]], out.positions[b[2]], at, u, v, false) && at > Real(1e-4) && at < Real(0.9999);
            }
        }
    }
    CHECK_EQ(cuts, size_t(0));
    for (Index t = 0; t < out.triangleCount(); ++t) {
        const Real x = (out.positions[out.indices[t * 3]].x + out.positions[out.indices[t * 3 + 1]].x + out.positions[out.indices[t * 3 + 2]].x) / 3;
        if (std::fabs(x) > Real(0.01)) CHECK_EQ(out.materials[t], x < 0 ? 0u : 1u);
    }
    Mesh welded = out;  // as readers do: the two sides stay apart
    weldVertices(welded);
    CHECK(edgesWithTwo(welded));

    // Next to a solid body, the body goes through the voxels. A triangle alone has three borders and no middle.
    Mesh both = cloth;
    const Mesh box = [] {
        Mesh m;
        for (int i = 0; i < 8; ++i) m.addVertex({Real(i & 1), Real(i >> 1 & 1), Real(3 + (i >> 2))});
        for (const std::array<Index, 3>& t : {std::array<Index, 3>{0, 2, 3}, {0, 3, 1}, {4, 5, 7}, {4, 7, 6}, {0, 1, 5}, {0, 5, 4}, {2, 6, 7}, {2, 7, 3}, {0, 4, 6}, {0, 6, 2}, {1, 3, 7}, {1, 7, 5}}) m.addTriangle(t[0], t[1], t[2]);
        return m;
    }();
    both.append(box);
    rs.onScreenSize = 100;
    rs.maxTriangleCount = 300;
    remesh(both, out, rs);
    CHECK(edgesWithTwo(out));
    CHECK(out.triangleCount() <= 320);
    CHECK_NEAR(out.surfaceArea(), 2 * cloth.surfaceArea() + 6, 0.3);
    Mesh one;
    one.addTriangle(one.addVertex({0, 0, 0}), one.addVertex({1, 0, 0}), one.addVertex({0, 1, 0}));
    remesh(one, out, {});
    CHECK_EQ(out.triangleCount(), 2u);
    CHECK(edgesWithTwo(out));
}

// A part that closes a gap or a body is no sheet of its own: the voxels have to fill holes as before.
OPTIMA_TEST(pipeline, remeshing_still_fills_gaps_between_open_parts) {
    auto plate = [](Mesh& m, Vec3 at, Vec3 x, Vec3 y, int n) {
        Mesh part;
        for (int j = 0; j <= n; ++j) for (int i = 0; i <= n; ++i) part.addVertex(at + x * (Real(i) / Real(n)) + y * (Real(j) / Real(n)));
        for (int j = 0; j < n; ++j) {
            for (int i = 0; i < n; ++i) {
                const Index a = Index(j * (n + 1) + i);
                part.addTriangle(a, a + 1, a + Index(n) + 2);
                part.addTriangle(a, a + Index(n) + 2, a + Index(n) + 1);
            }
        }
        m.append(part);
    };
    auto volume = [](const Mesh& m) {  // of what lies left of x = 3.5
        double v = 0;
        for (Index t = 0; t < m.triangleCount(); ++t) if (m.positions[m.indices[t * 3]].x < Real(3.5)) v += double(dot(m.positions[m.indices[t * 3]], cross(m.positions[m.indices[t * 3 + 1]], m.positions[m.indices[t * 3 + 2]]))) / 6;
        return v;
    };
    Mesh out;

    Mesh tiles;  // 3 x 3 tiles, less than a voxel apart
    for (int y = 0; y < 3; ++y) for (int x = 0; x < 3; ++x) plate(tiles, {Real(x) * Real(1.01), Real(y) * Real(1.01), 0}, {1, 0, 0}, {0, 1, 0}, 10);
    RemeshSettings rs;
    rs.voxelSize = Real(0.02);
    remesh(tiles, out, rs);
    MeshQuery query;
    query.build(out);
    for (Real at = Real(0.05); at < 3; at += Real(0.0317)) {
        SurfaceHit first, second;
        CHECK(query.raycast({Real(1.005), at, 1}, {0, 0, -1}, first));
        CHECK(query.raycast({at, Real(2.015), 1}, {0, 0, -1}, second));
    }

    Mesh house;  // without a floor, on a ground that closes it
    plate(house, {0, 0, 0}, {1, 0, 0}, {0, 0, 1}, 4);
    plate(house, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 4);
    plate(house, {1, 1, 0}, {-1, 0, 0}, {0, 0, 1}, 4);
    plate(house, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, 4);
    plate(house, {0, 0, 1}, {1, 0, 0}, {0, 1, 0}, 4);
    weldVertices(house);
    plate(house, {-2, -2, 0}, {5, 0, 0}, {0, 5, 0}, 33);
    rs.voxelSize = Real(0.03);
    remesh(house, out, rs);
    CHECK(volume(out) > 0.95);

    // The same beside a large body, in which the loss of the house would not show, and on a ground of which only single
    // vertices are corners of the house.
    Mesh big = house;
    Mesh ball;
    for (int j = 0; j <= 24; ++j) {
        for (int i = 0; i < 48; ++i) {
            const double a = 6.283185307179586 * i / 48, b = 3.141592653589793 * j / 24;
            ball.addVertex({Real(7 + 3 * fp::sin(b) * fp::cos(a)), Real(3 * fp::sin(b) * fp::sin(a)), Real(-3 * fp::cos(b))});
        }
    }
    for (int j = 0; j < 24; ++j) {
        for (int i = 0; i < 48; ++i) {
            const Index a = Index(j * 48 + i), b = Index(j * 48 + (i + 1) % 48);
            ball.addTriangle(a, b, b + 48);
            ball.addTriangle(a, b + 48, a + 48);
        }
    }
    weldVertices(ball);
    ball.removeDegenerateTriangles();
    big.append(ball);
    rs.voxelSize = Real(0.08);
    remesh(big, out, rs);
    CHECK(volume(out) > 0.95);

    Mesh corners;
    plate(corners, {0, 0, 0}, {1, 0, 0}, {0, 0, 1}, 4);
    plate(corners, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 4);
    plate(corners, {1, 1, 0}, {-1, 0, 0}, {0, 0, 1}, 4);
    plate(corners, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, 4);
    plate(corners, {0, 0, 1}, {1, 0, 0}, {0, 1, 0}, 4);
    plate(corners, {-5, -4, 0}, {8, 0, 0}, {0, 8, 0}, 8);  // edges of length 1, those of the house are 0.25 long
    rs.voxelSize = Real(0.03);
    remesh(corners, out, rs);
    CHECK(volume(out) > 0.95);

    Mesh far;  // coordinates so large that the rim of the grid is rounded away
    plate(far, {Real(3e6), Real(3e6), Real(3e6)}, {1, 0, 0}, {0, 1, 0}, 4);
    remesh(far, out, {});
}

// Two quads, each with a material of its own, on one new set of images: every number has to arrive in the right place.
OPTIMA_TEST(pipeline, materials_combine_into_one_set_of_images) {
    std::string error;
    auto encoded = [&](uint32_t size, const auto& colourAt) {
        Image image(size, size, 4);
        for (uint32_t y = 0; y < size; ++y) {
            for (uint32_t x = 0; x < size; ++x) {
                const std::array<Real, 4> c = colourAt(x, y);
                image.setTexel(int(x), int(y), c.data());
            }
        }
        GltfAppearance::Image kept;
        kept.properties = Json::object();
        std::vector<uint8_t> bytes;
        CHECK(saveImage(image, ImageFormat::PNG, {}, bytes, &error));
        kept.bytes = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
        return kept;
    };
    GltfAppearance look;
    // 0: left half red, right half green, upper half of each brighter. 1: roughness 0.4, metal 0.8, occlusion 0.6.
    // 2: a normal that leans to the right and up. 3: black and white by turns, texel by texel.
    look.images.push_back(encoded(64, [](uint32_t x, uint32_t y) { const Real v = y < 32 ? Real(1) : Real(0.4); return std::array<Real, 4>{x < 32 ? v : Real(0), x < 32 ? Real(0) : v, 0, 1}; }));
    look.images.push_back(encoded(4, [](uint32_t, uint32_t) { return std::array<Real, 4>{Real(0.6), Real(0.4), Real(0.8), 1}; }));
    look.images.push_back(encoded(4, [](uint32_t, uint32_t) { return std::array<Real, 4>{Real(0.8), Real(0.7), Real(0.95), 1}; }));
    look.images.push_back(encoded(256, [](uint32_t x, uint32_t y) { const Real v = Real((x + y) % 2); return std::array<Real, 4>{v, v, v, 1}; }));
    const std::string document = R"({"textures": [{"source": 0}, {"source": 1}, {"source": 2}, {"source": 3}], "materials": [
      {"pbrMetallicRoughness": {"baseColorTexture": {"index": 0, "extensions": {"KHR_texture_transform": {"offset": [0.5, 0]}}}, "baseColorFactor": [1, 0.5, 1, 1],
        "metallicRoughnessTexture": {"index": 1}, "metallicFactor": 0.5, "roughnessFactor": 1}, "occlusionTexture": {"index": 1, "strength": 0.5},
        "normalTexture": {"index": 2}, "extensions": {"KHR_materials_clearcoat": {"clearcoatFactor": 1}}},
      {"pbrMetallicRoughness": {"baseColorTexture": {"index": 3}, "metallicFactor": 0, "roughnessFactor": 0.9}, "emissiveFactor": [1, 0.5, 0],
        "extensions": {"KHR_materials_emissive_strength": {"emissiveStrength": 3}}}]})";
    Json root;
    CHECK(parseJson(document.data(), document.size(), root, error));
    look.materials = *root.find("materials");
    look.textures = *root.find("textures");
    look.samplers = Json::array();

    Mesh source;
    auto quad = [](Mesh& m, Real x, Vec2 from, Vec2 to, Index material) {
        const int uv = m.requireAttribute(attr::kUv, 2);
        const Index a = m.addVertex({x, 0, 0}), b = m.addVertex({x + 1, 0, 0}), c = m.addVertex({x + 1, 1, 0}), d = m.addVertex({x, 1, 0});
        const Vec2 corner[6] = {{from.x, to.y}, {to.x, to.y}, {to.x, from.y}, {from.x, to.y}, {to.x, from.y}, {from.x, from.y}};  // V points down
        m.addTriangle(a, b, c, material);
        m.addTriangle(a, c, d, material);
        for (Index k = 0; k < 6; ++k) {
            Real* to2 = m.corner[size_t(uv)].at(m.triangleCount() - 2 + k / 3, k % 3);
            to2[0] = corner[k].x;
            to2[1] = corner[k].y;
        }
    };
    quad(source, 0, {0, 0}, {1, 1}, 0);
    quad(source, 2, {0, 0}, {1, 1}, 1);
    source.materials = {0, 0, 1, 1};
    computeNormals(source);
    Mesh processed;  // the same surface; the first quad is turned by a quarter in the new image
    quad(processed, 0, {Real(0.05), Real(0.05)}, {Real(0.45), Real(0.45)}, 0);
    quad(processed, 2, {Real(0.55), Real(0.05)}, {Real(0.95), Real(0.45)}, 1);
    processed.materials = {0, 0, 1, 1};
    CornerAttribute& uv = processed.corner[size_t(processed.findAttribute(attr::kUv))];
    for (Index t = 0; t < 2; ++t) {
        for (Index k = 0; k < 3; ++k) {
            Real* p = uv.at(t, k);
            const Real x = p[0];
            p[0] = p[1];
            p[1] = Real(0.5) - x;
        }
    }
    computeNormals(processed);

    MeshQuery query;
    query.build(source);
    MappingImage map(128, 128);
    buildMappingImage(processed, source, query, {}, map);
    MeshLoadInfo result;
    CHECK_MSG(bakeMaterials(source, look, query, map, {}, processed, result, error), error);
    CHECK_EQ(result.materials.size(), size_t(1));
    CHECK(processed.materials == std::vector<Index>(4, 0));
    CHECK_EQ(result.warnings.size(), size_t(1));
    CHECK(result.warnings[0].find("KHR_materials_clearcoat") != std::string::npos);
    const Json& material = result.appearance->materials.items[0];
    const Json* surface = material.find("pbrMetallicRoughness");
    auto imageOf = [&](const Json* reference) {
        Image image;
        CHECK(reference);
        const Json& texture = result.appearance->textures.items[size_t(reference->getNumber("index", -1))];
        const auto& bytes = *result.appearance->images[size_t(texture.getNumber("source", -1))].bytes;
        CHECK(loadImage(bytes.data(), bytes.size(), image, {}, &error));
        return image;
    };
    const Image colour = imageOf(surface->find("baseColorTexture")), rough = imageOf(surface->find("metallicRoughnessTexture")), normal = imageOf(material.find("normalTexture")),
                glow = imageOf(material.find("emissiveTexture"));
    CHECK(surface->find("metallicRoughnessTexture")->getNumber("index", -1) == material.find("occlusionTexture")->getNumber("index", -2));
    CHECK_EQ(material.find("extensions")->find("KHR_materials_emissive_strength")->getNumber("emissiveStrength", 0), 3.0);
    // Where a point of the surface lies in the new images.
    auto texelAt = [&](const Image& image, Real x, Real y) {
        const bool first = x < Real(1.5);
        Vec2 p{Real(0.05) + Real(0.4) * (first ? x : x - 2) + (first ? Real(0) : Real(0.5)), Real(0.45) - Real(0.4) * y};
        if (first) p = {p.y, Real(0.5) - p.x};
        std::array<Real, 4> c{};
        image.texelClamped(int(p.x * 128), int(p.y * 128), c.data());
        return c;
    };
    auto near = [&](const std::array<Real, 4>& c, Real r, Real g, Real b) { return std::fabs(c[0] - r) < Real(0.012) && std::fabs(c[1] - g) < Real(0.012) && std::fabs(c[2] - b) < Real(0.012); };
    // The offset of half an image swaps red and green; half of the green light is a value of 0.735 in sRGB.
    CHECK(near(texelAt(colour, Real(0.25), Real(0.75)), 0, Real(0.735), 0));
    CHECK(near(texelAt(colour, Real(0.75), Real(0.75)), 1, 0, 0));
    CHECK(near(texelAt(colour, Real(0.75), Real(0.25)), Real(0.4), 0, 0));
    CHECK(near(texelAt(rough, Real(0.5), Real(0.5)), Real(0.8), Real(0.4), Real(0.4)));
    CHECK(near(texelAt(rough, Real(2.5), Real(0.5)), 1, Real(0.9), 0));
    // Five texels of the pattern in one: half of the light, not black or white by chance.
    for (Real x : {Real(2.2), Real(2.37), Real(2.61), Real(2.8)}) CHECK(near(texelAt(colour, x, Real(0.4)), Real(0.735), Real(0.735), Real(0.735)));
    CHECK(near(texelAt(glow, Real(2.5), Real(0.5)), 1, Real(0.735), 0));
    CHECK(near(texelAt(glow, Real(0.5), Real(0.5)), 0, 0, 0));
    // The normal leans to +X and +Y on the surface. In the image the surface lies turned: +X of the surface is up there, +Y left.
    const std::array<Real, 4> n = texelAt(normal, Real(0.5), Real(0.5));
    const Vec3 lean = normalize(Vec3{Real(0.6), Real(0.4), Real(0.9)});
    CHECK(near(n, Real(0.5) - lean.y / 2, Real(0.5) + lean.x / 2, Real(0.5) + lean.z / 2));
    CHECK(near(texelAt(normal, Real(2.5), Real(0.5)), Real(0.5), Real(0.5), 1));

    // Cut-out and transparent parts stay apart, and are cut at a half. What cannot be read is an error that names it.
    look.materials.items[0].set("alphaMode", Json::string("MASK"));
    look.materials.items[0].set("alphaCutoff", Json::number_(0.25));
    look.materials.items[1].set("alphaMode", Json::string("BLEND"));
    CHECK_MSG(bakeMaterials(source, look, query, map, {}, processed, result, error), error);
    CHECK_EQ(result.materials.size(), size_t(2));
    CHECK(processed.materials[0] == processed.materials[1] && processed.materials[0] != processed.materials[2]);
    CHECK(result.appearance->materials.items[processed.materials[0]].getString("alphaMode", "") == "MASK");
    CHECK(result.appearance->materials.items[processed.materials[2]].getString("alphaMode", "") == "BLEND");
    // The shape that a reduction took away comes back as normals, also without a normal map. Nothing lost, no image.
    Mesh ball = makeDenseSphere(32, 64), low;
    computeNormals(ball);
    if (const int colours = ball.findAttribute(attr::kColor); colours >= 0) ball.corner.erase(ball.corner.begin() + colours);
    AtlasSettings charts;
    charts.mode = ChartMode::Regenerate;
    generateAtlas(ball, charts);
    SimplifySettings ss;
    ss.triangleRatio = Real(0.05);
    simplify(ball, low, ss);
    GltfAppearance plain;
    plain.materials = Json::array();
    plain.materials.push(Json::object());
    query.build(ball);
    for (Mesh* to : {&ball, &low}) {
        buildMappingImage(*to, ball, query, {}, map);
        Mesh copy = *to;
        if (to == &low) copy.corner.erase(copy.corner.begin() + copy.findAttribute(attr::kNormal));
        CHECK_MSG(bakeMaterials(ball, plain, query, map, {}, copy, result, error), error);
        CHECK_EQ(result.appearance->images.size(), to == &low ? size_t(1) : size_t(0));
        CHECK((result.appearance->materials.items[0].find("normalTexture") != nullptr) == (to == &low));
    }
    query.build(source);
    buildMappingImage(processed, source, query, {}, map);

    const uint8_t webp[] = "RIFF    WEBPVP8 ";
    look.images[3].bytes = std::make_shared<const std::vector<uint8_t>>(webp, webp + sizeof webp);
    CHECK(!bakeMaterials(source, look, query, map, {}, processed, result, error));
    CHECK(error.find("image 3") != std::string::npos);
}

// Roughness and metal are gradients over the image, so that each texel tells which place was read.
OPTIMA_TEST(pipeline, combined_materials_read_textures_as_gltf_says) {
    const GltfAppearance::Image gradient = picture(256, [](Real u, Real v) { return std::array<Real, 4>{0, u, v, 1}; });
    auto repeat = [](Real x) { return x - std::floor(x); };
    auto mirror = [](Real x) { x -= 2 * std::floor(x / 2); return x < 1 ? x : 2 - x; };
    auto clamp = [](Real x) { return std::clamp(x, Real(0), Real(1)); };
    const Real c = fp::cos(Real(0.5)), s = fp::sin(Real(0.5));
    struct Case {
        const char *reference, *sampler;
        std::function<Vec2(Real, Real)> expected;
    };
    const Case cases[] = {
        {R"("index": 0)", "", [&](Real u, Real v) { return Vec2{u, v}; }},
        {R"("index": 0, "texCoord": 1)", "", [&](Real u, Real v) { return Vec2{1 - v, u}; }},
        {R"("index": 0, "extensions": {"KHR_texture_transform": {"texCoord": 1}})", "", [&](Real u, Real v) { return Vec2{1 - v, u}; }},
        {R"("index": 0, "extensions": {"KHR_texture_transform": {"scale": [2, -3], "offset": [0.25, 0.1]}})", "", [&](Real u, Real v) { return Vec2{repeat(2 * u + Real(0.25)), repeat(-3 * v + Real(0.1))}; }},
        {R"("index": 0, "extensions": {"KHR_texture_transform": {"rotation": 0.5, "scale": [1, 2]}})", "", [&](Real u, Real v) { return Vec2{repeat(c * u + s * 2 * v), repeat(-s * u + c * 2 * v)}; }},
        {R"("index": 0, "extensions": {"KHR_texture_transform": {"scale": [3, 3], "offset": [-1, -1]}})", R"("wrapS": 33648, "wrapT": 33071)", [&](Real u, Real v) { return Vec2{mirror(3 * u - 1), clamp(3 * v - 1)}; }},
        {R"("index": 0, "extensions": {"KHR_texture_transform": {"scale": [3, 3], "offset": [-1, -1]}})", R"("wrapS": 33071, "wrapT": 33648)", [&](Real u, Real v) { return Vec2{clamp(3 * u - 1), mirror(3 * v - 1)}; }},
        {R"("index": 0)", R"("wrapS": 1e30, "wrapT": -5)", [&](Real u, Real v) { return Vec2{u, v}; }},
    };
    const Mesh source = texturedSquare(4, 0, true);
    for (const Case& one : cases) {
        Mesh processed = texturedSquare(1, 0, true);
        const MeshLoadInfo result = combine(source, lookFrom(std::string(R"({"materials": [{"pbrMetallicRoughness": {"metallicRoughnessTexture": {)") + one.reference +
                                                             R"(}}}], "textures": [{"source": 0, "sampler": 0}], "samplers": [{)" + one.sampler + "}]}", {gradient}), processed, 128);
        const Image image = combinedImage(result, result.appearance->materials.items[0].find("pbrMetallicRoughness")->find("metallicRoughnessTexture"));
        CHECK(!image.empty());
        int wrong = 0, looked = 0;
        for (int y = 2; y < 126; y += 3) {
            for (int x = 2; x < 126; x += 3) {
                const Vec2 want = one.expected((Real(x) + Real(0.5)) / 128, (Real(y) + Real(0.5)) / 128);
                auto begins = [](Real at) { return at > 0 && at < 1 && std::min(at, 1 - at) < Real(0.04); };  // again; clamped it is 0 or 1
                if (begins(want.x) || begins(want.y)) continue;
                Real texel[4];
                image.texelClamped(x, y, texel);
                ++looked;
                wrong += std::fabs(texel[1] - want.x) > Real(0.012) || std::fabs(texel[2] - want.y) > Real(0.012);
            }
        }
        CHECK(looked > 250);
        CHECK_EQ(wrong, 0);
    }

    // Fine stripes, much denser across than along: grey, and the long way still sharp.
    const GltfAppearance::Image stripes = picture(256, [](Real u, Real v) { return std::array<Real, 4>{0, int(u * 256) % 2 ? Real(1) : Real(0), v < Real(0.5) ? Real(0) : Real(1), 1}; });
    Mesh processed = texturedSquare(1, 0, true);
    MeshLoadInfo result = combine(source, lookFrom(R"({"materials": [{"pbrMetallicRoughness": {"metallicRoughnessTexture": {"index": 0, "extensions": {"KHR_texture_transform": {"scale": [8, 1]}}}}}],
        "textures": [{"source": 0}]})", {stripes}), processed, 128);
    const Image fine = combinedImage(result, result.appearance->materials.items[0].find("pbrMetallicRoughness")->find("metallicRoughnessTexture"));
    for (int x = 4; x < 124; x += 7) {
        Real above[4], below[4];
        fine.texelClamped(x, 61, above);
        fine.texelClamped(x, 66, below);
        CHECK_NEAR(above[1], 0.5, 0.03);
        CHECK(above[2] < Real(0.02) && below[2] > Real(0.98));
    }
}

// What a texel covers is averaged, however much it is, and of a cut-out only what can be seen.
OPTIMA_TEST(pipeline, combined_materials_average_what_a_texel_covers) {
    const Mesh source = texturedSquare(2, 0, true);
    const GltfAppearance::Image checks = picture(256, [](Real u, Real v) { const Real c = (int(u * 32) + int(v * 32)) % 2 ? Real(1) : Real(0); return std::array<Real, 4>{0, c, c, 1}; });
    const GltfAppearance::Image leaves = picture(256, [](Real u, Real) { return int(u * 256) % 2 ? std::array<Real, 4>{0, 1, 0, 1} : std::array<Real, 4>{1, 0, 0, 0}; });
    for (const char* mode : {"MASK", "OPAQUE"}) {
        Mesh processed = texturedSquare(1, 0, true);
        const MeshLoadInfo result = combine(source, lookFrom(std::string(R"({"materials": [{"alphaMode": ")") + mode + R"(", "pbrMetallicRoughness": {"baseColorTexture": {"index": 1},
            "metallicRoughnessTexture": {"index": 0, "extensions": {"KHR_texture_transform": {"scale": [48, 48], "offset": [0.011, 0.017]}}}}}], "textures": [{"source": 0}, {"source": 1}]})", {checks, leaves}), processed, 64);
        const Json* surface = result.appearance->materials.items[0].find("pbrMetallicRoughness");
        const Image rough = combinedImage(result, surface->find("metallicRoughnessTexture")), colour = combinedImage(result, surface->find("baseColorTexture"));
        for (int at = 3; at < 61; at += 6) {
            Real texel[4];
            rough.texelClamped(at, 64 - at, texel);
            CHECK_NEAR(texel[1], 0.5, 0.03);
            colour.texelClamped(at, 20, texel);
            if (std::string(mode) == "MASK") CHECK(texel[0] < Real(0.05) && texel[1] > Real(0.99) && std::fabs(texel[3] - Real(0.5)) < Real(0.02));
            else CHECK(std::fabs(texel[0] - Real(0.735)) < Real(0.02) && std::fabs(texel[1] - Real(0.735)) < Real(0.02) && texel[3] == 1);
        }
    }
}

// Viewers blend the directions of a normal map over the edges of a smooth surface. The bake has to do the same on both
// surfaces: from a coarse pipe, whose texture is shifted at each edge in another way, to itself nothing may change.
OPTIMA_TEST(pipeline, normal_maps_have_no_facets) {
    Mesh pipe;
    const int uv = pipe.requireAttribute(attr::kUv, 2), normal = pipe.requireAttribute(attr::kNormal, 3);
    const Real shift[] = {0, Real(0.12), Real(-0.04), Real(0.1)};  // along the pipe, at each edge: this turns the direction of U
    for (int i = 0; i < 3; ++i) {
        const int corner[6][2] = {{i, 0}, {i + 1, 0}, {i + 1, 1}, {i, 0}, {i + 1, 1}, {i, 1}};
        for (int k = 0; k < 6; ++k) {
            const Real a = Real(0.5235988) * Real(corner[k][0]);
            const Vec3 out{fp::cos(a), fp::sin(a), 0};
            const Index v = pipe.addVertex(out + Vec3(0, 0, Real(corner[k][1])));
            if (k % 3 == 2) pipe.addTriangle(v - 2, v - 1, v);
            const Index t = v / 3;
            for (auto& attribute : pipe.corner) attribute.data.resize(size_t(t + 1) * 3 * attribute.dim, Real(0));
            std::copy_n(&out.x, 3, pipe.corner[size_t(normal)].at(t, v % 3));
            Real* q = pipe.corner[size_t(uv)].at(t, v % 3);
            q[1] = Real(0.8) - Real(0.6) * Real(corner[k][1]) + shift[corner[k][0]];
            q[0] = Real(0.1) + Real(0.25) * Real(corner[k][0]);
        }
    }
    const GltfAppearance look = lookFrom(R"({"materials": [{"normalTexture": {"index": 0}}], "textures": [{"source": 0}]})", {picture(8, [](Real, Real) { return std::array<Real, 4>{Real(0.75), Real(0.6), Real(0.9), 1}; })});
    const Vec3 lean = normalize(Vec3{Real(0.5), Real(0.2), Real(0.8)});
    Mesh same = pipe;
    MeshQuery query;
    query.build(pipe);
    MappingImage map(128, 128);
    buildMappingImage(same, pipe, query, {}, map);
    const MeshLoadInfo result = combine(pipe, look, same, 128);
    const Image image = combinedImage(result, result.appearance->materials.items[0].find("normalTexture"));
    Real most = 0;
    for (uint32_t y = 0; y < 128; ++y) {
        for (uint32_t x = 0; x < 128; ++x) {
            if (!map.mapped(x, y)) continue;
            Real texel[4];
            image.texelClamped(int(x), int(y), texel);
            most = std::max({most, std::fabs(texel[0] * 2 - 1 - lean.x), std::fabs(texel[1] * 2 - 1 - lean.y)});
        }
    }
    CHECK(most < Real(0.02));
}

OPTIMA_TEST(pipeline, combined_materials_keep_sides_colours_and_strengths) {
    auto texelOf = [](const Image& image, int x, int y) {
        std::array<Real, 4> c{};
        image.texelClamped(x, y, c.data());
        return c;
    };
    // The vertex colours of the source go into the image and those of the result go; the cut at a quarter becomes one at a half.
    Mesh source = texturedSquare(2, 0, true);
    const int colours = source.requireAttribute(attr::kColor, 4);
    for (size_t i = 0; i < source.corner[size_t(colours)].data.size(); ++i) source.corner[size_t(colours)].data[i] = std::array<Real, 4>{1, Real(0.5), 0, Real(0.8)}[i % 4];
    Mesh processed = texturedSquare(1, 0, true);
    for (Real& v : processed.corner[size_t(processed.requireAttribute(attr::kColor, 4))].data) v = Real(0.3);
    MeshLoadInfo result = combine(source, lookFrom(R"({"materials": [{"alphaMode": "MASK", "alphaCutoff": 0.25, "doubleSided": true, "emissiveFactor": [1e999, 0, 0],
        "pbrMetallicRoughness": {"baseColorFactor": [0.5, 1, 1, 0.25], "roughnessFactor": "rough"}, "extensions": {"KHR_materials_unlit": {}}}]})", {}), processed, 32);
    const Json& cut = result.appearance->materials.items[0];
    CHECK(processed.findAttribute(attr::kColor) < 0);
    CHECK(cut.getBool("doubleSided", false) && cut.getString("alphaMode", "") == "MASK");
    CHECK(cut.find("extensions")->find("KHR_materials_unlit") != nullptr);
    CHECK(cut.dump().find("null") == std::string::npos);  // infinity has no place in JSON
    const std::array<Real, 4> tinted = texelOf(combinedImage(result, cut.find("pbrMetallicRoughness")->find("baseColorTexture")), 16, 16);
    CHECK(std::fabs(tinted[0] - Real(0.735)) < Real(0.01) && std::fabs(tinted[1] - Real(0.735)) < Real(0.01) && tinted[2] == 0);
    CHECK_NEAR(tinted[3], 0.4, 0.01);

    // Two sheets back to back, and one at a small distance: each keeps its own material, also where the other is as near.
    for (Real gap : {Real(0), Real(0.002)}) {
        Mesh both = texturedSquare(3, 0, true);
        both.materials.assign(both.triangleCount(), 0);
        Mesh under = texturedSquare(3, -gap, false);
        under.materials.assign(under.triangleCount(), 1);
        both.append(under);
        Mesh target = texturedSquare(1, 0, true), back = texturedSquare(1, -gap, false);
        for (Mesh* m : {&target, &back}) {
            CornerAttribute& uv = m->corner[size_t(m->findAttribute(attr::kUv))];
            for (size_t i = 0; i < uv.data.size(); i += 2) uv.data[i] = uv.data[i] * Real(0.45) + (m == &back ? Real(0.5) : Real(0));
        }
        target.append(back);
        result = combine(both, lookFrom(R"({"materials": [{"pbrMetallicRoughness": {"baseColorFactor": [1, 0, 0, 1]}}, {"alphaMode": "BLEND", "pbrMetallicRoughness": {"baseColorFactor": [0, 0, 1, 0.5]}}]})", {}), target, 64);
        const Image image = combinedImage(result, result.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));
        for (int y = 4; y < 60; y += 5) CHECK(texelOf(image, 14, y)[0] > Real(0.99) && texelOf(image, 46, y)[2] > Real(0.99));
        CHECK(target.materials[0] == target.materials[1] && target.materials[2] == target.materials[3] && target.materials[0] != target.materials[2]);
    }

    // A normal map of half strength, on an image that is mirrored; and the back of a two-sided sheet, which is not black.
    const GltfAppearance::Image leaning = picture(8, [](Real, Real) { return std::array<Real, 4>{Real(0.8), Real(0.7), Real(0.9), 1}; });
    const GltfAppearance look = lookFrom(R"({"materials": [{"doubleSided": true, "normalTexture": {"index": 0, "scale": 0.5, "extensions": {"KHR_texture_transform": {"scale": [-1, 1]}}}}], "textures": [{"source": 0}]})", {leaning});
    const Vec3 want = normalize(Vec3{Real(-0.3), Real(0.2), Real(0.8)});
    for (bool front : {true, false}) {
        Mesh sheet = texturedSquare(1, 0, front);
        result = combine(texturedSquare(2, 0, true), look, sheet, 32);
        const std::array<Real, 4> n = texelOf(combinedImage(result, result.appearance->materials.items[0].find("normalTexture")), 16, 16);
        CHECK_NEAR(n[2] * 2 - 1, want.z, 0.02);
        if (front) CHECK(std::fabs(n[0] * 2 - 1 - want.x) < Real(0.02) && std::fabs(n[1] * 2 - 1 - want.y) < Real(0.02));
    }
}

// Older files say how glossy a surface is instead of how rough: the factor times the alpha of the image.
OPTIMA_TEST(pipeline, glossiness_becomes_roughness) {
    const GltfAppearance::Image gloss = picture(8, [](Real, Real) { return std::array<Real, 4>{1, 1, 1, Real(0.4)}; });
    Mesh processed = texturedSquare(1, 0, true);
    const MeshLoadInfo result = combine(texturedSquare(2, 0, true), lookFrom(R"({"materials": [{"extensions": {"KHR_materials_pbrSpecularGlossiness": {"glossinessFactor": 0.5, "specularGlossinessTexture": {"index": 0}}}}], "textures": [{"source": 0}]})", {gloss}), processed, 32);
    const Image image = combinedImage(result, result.appearance->materials.items[0].find("pbrMetallicRoughness")->find("metallicRoughnessTexture"));
    CHECK(!image.empty());
    Real texel[4] = {};
    if (!image.empty()) image.texelClamped(16, 16, texel);
    CHECK_NEAR(texel[1], 0.8, 0.01);
    CHECK_EQ(texel[2], Real(0));
}

// The back of a sheet has the light of its own side, and two halves that share their place in the image the normals of the
// half that was mapped. Both came out as normals that point into the surface or along it.
OPTIMA_TEST(pipeline, baked_normals_point_out_of_the_surface) {
    auto bake = [](const Mesh& source, const Mesh& processed, Vec3 want = {0, 0, 1}) {
        MeshQuery query;
        query.build(source);
        MappingImage map(32, 32);
        buildMappingImage(processed, source, query, {}, map);
        Image image;
        CHECK(bakeNormals(source, processed, map, {}, image));
        Real texel[4];
        image.texelClamped(16, 16, texel);
        CHECK(length(Vec3{texel[0] * 2 - 1, texel[1] * 2 - 1, texel[2] * 2 - 1} - want) < Real(0.02));
    };
    bake(texturedSquare(2, 0, true), texturedSquare(1, 0, false));
    Mesh roof = texturedSquare(2, 0, true), other = roof;
    for (Vec3& p : other.positions) p = {2, p.y, p.x - 1};  // a wall beside it
    computeNormals(other);
    Mesh both = roof;
    both.append(other);
    bake(both, both);
    bake(other, both);  // the first part has no source here, so the place belongs to the second
    Mesh steep = texturedSquare(2, 0, true);  // only its normals lean over: no back, so they do not jump to the other side
    CornerAttribute& normals = steep.corner[size_t(steep.findAttribute(attr::kNormal))];
    const Vec3 over = normalize(Vec3{1, 0, Real(-0.1)});
    for (size_t i = 0; i < normals.data.size(); i += 3) std::copy_n(&over.x, 3, &normals.data[i]);
    bake(steep, texturedSquare(1, 0, true), over);
}

// A unit ball of 32 rings without bumps, around the origin.
Mesh smoothBall() {
    Mesh ball;
    for (int r = 0; r <= 32; ++r) {
        for (int k = 0; k < 64; ++k) {
            const Real th = Real(3.14159265) * Real(r) / 32, ph = Real(6.2831853) * Real(k) / 64;
            ball.addVertex({fp::sin(th) * fp::cos(ph), fp::cos(th), fp::sin(th) * fp::sin(ph)});
        }
    }
    for (Index r = 0; r < 32; ++r) {
        for (Index k = 0; k < 64; ++k) {
            const Index a = r * 64 + k, b = r * 64 + (k + 1) % 64, c = a + 64, d = b + 64;
            ball.addTriangle(a, b, d);
            ball.addTriangle(a, d, c);
        }
    }
    return ball;
}

// A stand-in for far away: the model as seen square to each quad, cut out where nothing is, and through what its
// materials cut out.
OPTIMA_TEST(pipeline, billboards_show_the_model_and_see_through_cut_outs) {
    auto texel = [](const Image& image, Real u, Real v) {
        std::array<Real, 4> c{};
        image.texelClamped(int(u * Real(image.width)), int(v * Real(image.height)), c.data());
        return c;
    };
    // The picture of quad `k`: its texture coordinates span a rectangle of the image.
    auto rectOf = [](const Mesh& b, Index quad) {
        const CornerAttribute& uv = b.corner[size_t(b.findAttribute(attr::kUv))];
        Real lo[2] = {1, 1}, hi[2] = {0, 0};
        for (Index t = quad * 2; t < quad * 2 + 2; ++t) {
            for (Index c = 0; c < 3; ++c) {
                for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], uv.at(t, c)[k]), hi[k] = std::max(hi[k], uv.at(t, c)[k]);
            }
        }
        return std::array<Real, 4>{lo[0], lo[1], hi[0], hi[1]};
    };
    Mesh ball = detailedSphere(48);
    ball.materials.assign(ball.triangleCount(), 0);
    Mesh billboard;
    MeshLoadInfo result;
    std::string error;
    BillboardSettings settings;
    settings.size = 256;
    CHECK_MSG(bakeBillboards(ball, lookFrom(R"({"materials": [{"pbrMetallicRoughness": {"baseColorFactor": [1, 0, 0, 1]}}]})", {}), settings, billboard, result, error), error);
    CHECK_EQ(billboard.triangleCount(), 16u);  // three planes, two sides, and one across with a side up and a side down
    const Json& material = result.appearance->materials.items[0];
    CHECK(material.getString("alphaMode", "") == "MASK" && !material.getBool("doubleSided", false));
    const Image colour = combinedImage(result, material.find("pbrMetallicRoughness")->find("baseColorTexture"));
    for (Index quad = 0; quad < 8; ++quad) {
        const std::array<Real, 4> r = rectOf(billboard, quad);
        const std::array<Real, 4> middle = texel(colour, (r[0] + r[2]) / 2, (r[1] + r[3]) / 2), corner = texel(colour, r[0] + Real(0.01), r[1] + Real(0.01));
        CHECK(middle[0] > Real(0.3) && middle[1] < Real(0.05) && middle[2] < Real(0.05) && middle[3] > Real(0.99));  // red, in the shade of its steep bumps
        CHECK_EQ(corner[3], Real(0));
        double covered = 0, all = 0;
        for (int j = 0; j < 40; ++j) {
            for (int i = 0; i < 40; ++i) {
                covered += texel(colour, r[0] + (r[2] - r[0]) * (Real(i) + Real(0.5)) / 40, r[1] + (r[3] - r[1]) * (Real(j) + Real(0.5)) / 40)[3];
                ++all;
            }
        }
        CHECK_NEAR(covered / all, 3.14159 / 4, 0.04);  // a disc in its square
    }
    CHECK(triangleNormal(billboard.positions[billboard.indices[36]], billboard.positions[billboard.indices[37]], billboard.positions[billboard.indices[38]]).y > 0);  // the quad across faces up
    CHECK(triangleNormal(billboard.positions[billboard.indices[42]], billboard.positions[billboard.indices[43]], billboard.positions[billboard.indices[44]]).y < 0);  // and down
    {  // A red plate with a blue box under one corner: the side down shows the box there, the side up the plate.
        Mesh plate = texturedSquare(2, 0, true);
        for (Vec3& p : plate.positions) p = {p.x * 2 - 1, Real(0.1), p.y * 2 - 1};  // across, a little above the box
        plate.materials.assign(plate.triangleCount(), 0);
        Mesh under = boxMesh(Real(0.15), true);
        for (Vec3& p : under.positions) p = p + Vec3{Real(0.6), Real(-0.2), Real(0.6)};
        under.materials.assign(under.triangleCount(), 1);
        CHECK(plate.append(under));
        Mesh board;
        MeshLoadInfo boardResult;
        CHECK_MSG(bakeBillboards(plate, lookFrom(R"({"materials": [{"pbrMetallicRoughness": {"baseColorFactor": [1, 0, 0, 1]}},
            {"pbrMetallicRoughness": {"baseColorFactor": [0, 0, 1, 1]}}]})", {}), settings, board, boardResult, error), error);
        const Image seen = combinedImage(boardResult, boardResult.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));
        const CornerAttribute& uv = board.corner[size_t(board.findAttribute(attr::kUv))];
        int sides = 0;
        for (Index t = 0; t < board.triangleCount(); t += 2) {
            const Vec3 n = triangleNormal(board.positions[board.indices[t * 3]], board.positions[board.indices[t * 3 + 1]], board.positions[board.indices[t * 3 + 2]]);
            if (std::fabs(n.y) < Real(0.99) * length(n)) continue;  // the quads across
            Real at[2] = {-1, -1};  // the texel over the box, at x = z = 0.6, from the triangle of the quad there
            for (Index k = 0; k < 2; ++k) {
                Vec3 c[3];
                for (Index i = 0; i < 3; ++i) c[i] = board.positions[board.indices[(t + k) * 3 + i]];
                const Real d = (c[1].x - c[0].x) * (c[2].z - c[0].z) - (c[2].x - c[0].x) * (c[1].z - c[0].z);
                const Real b1 = ((Real(0.6) - c[0].x) * (c[2].z - c[0].z) - (c[2].x - c[0].x) * (Real(0.6) - c[0].z)) / d;
                const Real b2 = ((c[1].x - c[0].x) * (Real(0.6) - c[0].z) - (Real(0.6) - c[0].x) * (c[1].z - c[0].z)) / d;
                if (b1 < 0 || b2 < 0 || b1 + b2 > 1) continue;
                for (int a = 0; a < 2; ++a) at[a] = (1 - b1 - b2) * uv.at(t + k, 0)[a] + b1 * uv.at(t + k, 1)[a] + b2 * uv.at(t + k, 2)[a];
            }
            CHECK(at[0] >= 0);
            Real texel[4];
            seen.texelClamped(int(at[0] * Real(seen.width)), int(at[1] * Real(seen.height)), texel);
            if (n.y < 0) CHECK(texel[2] > Real(0.5) && texel[0] < Real(0.1));  // from below: the box
            else CHECK(texel[0] > Real(0.5) && texel[2] < Real(0.1));         // from above: the plate
            ++sides;
        }
        CHECK_EQ(sides, 2);
    }
    // A leaf, transparent on its left, in front of a blue box: the box shows through the left, the leaf on the right.
    Mesh leaf = texturedSquare(1, Real(0.6), true), box = boxMesh(Real(0.25), true);
    for (Vec3& p : leaf.positions) p = Vec3{p.x * 2 - 1, p.y * 2 - 1, p.z};
    leaf.materials.assign(leaf.triangleCount(), 0);
    box.materials.assign(box.triangleCount(), 1);
    CHECK(leaf.append(box));
    const GltfAppearance::Image half = picture(64, [](Real u, Real) { return std::array<Real, 4>{0, 1, 0, u < Real(0.5) ? Real(0) : Real(1)}; });
    settings.planes = 1;
    CHECK_MSG(bakeBillboards(leaf, lookFrom(R"({"materials": [{"alphaMode": "MASK", "doubleSided": true, "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}},
        {"pbrMetallicRoughness": {"baseColorFactor": [0, 0, 1, 1]}}], "textures": [{"source": 0}]})", {half}), settings, billboard, result, error), error);
    const Image seen = combinedImage(result, result.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));
    const std::array<Real, 4> r = rectOf(billboard, 0);
    const std::array<Real, 4> left = texel(seen, r[0] + (r[2] - r[0]) * Real(0.45), (r[1] + r[3]) / 2), right = texel(seen, r[0] + (r[2] - r[0]) * Real(0.8), (r[1] + r[3]) / 2);
    const std::array<Real, 4> beside = texel(seen, r[0] + (r[2] - r[0]) * Real(0.15), (r[1] + r[3]) / 2);
    CHECK(left[2] > Real(0.5) && left[0] < Real(0.05) && left[3] > Real(0.99));  // the box, through the leaf
    CHECK(right[1] > Real(0.95) && right[3] > Real(0.99));  // the leaf
    CHECK_EQ(beside[3], Real(0));                           // nothing: cut out, and no box behind
    // From behind: the box, nothing of the leaf in front of it, and the picture square to that side.
    const std::array<Real, 4> back = rectOf(billboard, 1);
    const std::array<Real, 4> behind = texel(seen, (back[0] + back[2]) / 2, (back[1] + back[3]) / 2);
    CHECK(behind[2] > Real(0.95) && behind[1] < Real(0.05) && behind[3] > Real(0.99));
    CHECK(left[2] < behind[2] - Real(0.05));  // in front, the leaf takes some of its sky
    // Far from the origin, where floats are coarse, a convex model sees all its sky as at the origin: no black patches.
    const Mesh smooth = smoothBall();
    Mesh far = smooth;
    for (Vec3& p : far.positions) p = p + Vec3{1000, 0, 0};
    settings.planes = 1;
    for (const Mesh* m : std::initializer_list<const Mesh*>{&smooth, &far}) {
        CHECK_MSG(bakeBillboards(*m, GltfAppearance{}, settings, billboard, result, error), error);
        const Image plain = combinedImage(result, result.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));
        const std::array<Real, 4> front = rectOf(billboard, 0);
        int dark = 0;
        for (int j = 0; j < 40; ++j) {  // wherever the ball covers the picture
            for (int i = 0; i < 40; ++i) {
                const std::array<Real, 4> c = texel(plain, front[0] + (front[2] - front[0]) * (Real(i) + Real(0.5)) / 40, front[1] + (front[3] - front[1]) * (Real(j) + Real(0.5)) / 40);
                dark += c[3] > Real(0.99) && c[0] < Real(0.9);
            }
        }
        CHECK_EQ(dark, 0);
    }
    // Each quad faces the side it shows.
    for (Index quad = 0; quad < 2; ++quad) {
        const Vec3 n = triangleNormal(billboard.positions[billboard.indices[quad * 6]], billboard.positions[billboard.indices[quad * 6 + 1]], billboard.positions[billboard.indices[quad * 6 + 2]]);
        CHECK(n.z * (quad == 0 ? 1 : -1) > 0);
    }
}

// A billboard cloud: planes that its triangles fit, each showing only its own triangles on a quad for each side.
OPTIMA_TEST(pipeline, billboard_clouds_find_the_planes_and_show_their_own) {
    auto planesOf = [](const Mesh& m, const char* look, Real tolerance = Real(0.02)) {
        Mesh cloud;
        MeshLoadInfo result;
        std::string error;
        BillboardSettings settings;
        settings.size = 256;
        settings.cloud = 48;
        settings.tolerance = tolerance;
        CHECK_MSG(bakeBillboards(m, lookFrom(look, {}), settings, cloud, result, error), error);
        return std::make_pair(cloud, result);
    };
    const char* red = R"({"materials": [{"pbrMetallicRoughness": {"baseColorFactor": [1, 0, 0, 1]}}, {"pbrMetallicRoughness": {"baseColorFactor": [0, 0, 1, 1]}}]})";
    Mesh crossed = texturedSquare(4, 0, true), other = crossed;  // two vertical squares across each other
    for (Vec3& p : crossed.positions) p = {p.x * 2 - 1, p.y * 2 - 1, 0};
    for (Vec3& p : other.positions) p = {0, p.y * 2 - 1, p.x * 2 - 1};
    CHECK(crossed.append(other));
    crossed.materials.assign(crossed.triangleCount(), 0);
    CHECK_EQ(planesOf(crossed, red).first.triangleCount(), 8u);  // 2 planes, 2 sides, 2 triangles
    Mesh cube = boxMesh(Real(0.5), true);
    cube.materials.assign(cube.triangleCount(), 0);
    CHECK_EQ(planesOf(cube, red).first.triangleCount(), 24u);  // its 6 faces
    {  // two-sided, as Blender writes it: from behind a plane, the cube's far side shows, not its inside in the dark
        const auto [boxCloud, boxResult] = planesOf(cube, R"({"materials": [{"doubleSided": true, "pbrMetallicRoughness": {"baseColorFactor": [1, 0, 0, 1]}}]})");
        const Image picture = combinedImage(boxResult, boxResult.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));
        const CornerAttribute& boxUv = boxCloud.corner[size_t(boxCloud.findAttribute(attr::kUv))];
        for (Index t = 0; t < boxCloud.triangleCount(); t += 2) {
            Real u = 0, v = 0, texel[4];
            for (Index c = 0; c < 3; ++c) u += (boxUv.at(t, c)[0] + boxUv.at(t + 1, c)[0]) / 6, v += (boxUv.at(t, c)[1] + boxUv.at(t + 1, c)[1]) / 6;
            picture.texelClamped(int(u * Real(picture.width)), int(v * Real(picture.height)), texel);
            CHECK(texel[0] > Real(0.5) && texel[3] > Real(0.99));
        }
    }
    // Red behind, blue in front, overlapping: red's plane shows red also where blue hides it.
    Mesh back = texturedSquare(1, 0, true), front = back;
    for (Vec3& p : back.positions) p = {p.x * 2 - 1, p.y * 2 - 1, 0};
    for (Vec3& p : front.positions) p = {p.x * 2, p.y * 2 - 1, Real(0.5)};
    back.materials.assign(back.triangleCount(), 0);
    front.materials.assign(front.triangleCount(), 1);
    CHECK(back.append(front));
    const auto [cloud, result] = planesOf(back, red);
    CHECK_EQ(cloud.triangleCount(), 8u);
    const Image colour = combinedImage(result, result.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));
    const CornerAttribute& uv = cloud.corner[size_t(cloud.findAttribute(attr::kUv))];
    int checked = 0;
    for (Index quad = 0; quad < 4; ++quad) {
        const Index t = quad * 2;
        const Vec3 n = triangleNormal(cloud.positions[cloud.indices[t * 3]], cloud.positions[cloud.indices[t * 3 + 1]], cloud.positions[cloud.indices[t * 3 + 2]]);
        if (n.z <= 0) continue;  // the sides that face +Z, toward the blue square
        const Real z = cloud.positions[cloud.indices[t * 3]].z;
        Real u = 0, v = 0;  // the middle of its picture
        for (Index c = 0; c < 3; ++c) u += uv.at(t, c)[0] / 3, v += uv.at(t, c)[1] / 3;
        for (Index c = 0; c < 3; ++c) u += uv.at(t + 1, c)[0] / 3, v += uv.at(t + 1, c)[1] / 3;
        Real texel[4];
        colour.texelClamped(int(u / 2 * Real(colour.width)), int(v / 2 * Real(colour.height)), texel);
        if (z < Real(0.25)) CHECK(texel[0] > Real(0.5) && texel[2] < Real(0.1));  // red, though blue is in front of half of it
        else CHECK(texel[2] > Real(0.5) && texel[0] < Real(0.1));
        ++checked;
    }
    CHECK_EQ(checked, 2);
    // One flat square at any turn, or lying, fits one plane: a large face fits only a plane close to its own.
    for (int yaw = 0; yaw <= 95; yaw += 5) {
        Mesh square = texturedSquare(2, 0, true);
        const Real a = Real(yaw) * Real(3.14159265 / 180);
        for (Vec3& p : square.positions) p = yaw == 95 ? Vec3{p.x, 0, p.y} : Vec3{p.x * fp::cos(a), p.y, p.x * fp::sin(a)};  // 95: lying
        square.materials.assign(square.triangleCount(), 0);
        CHECK_EQ(planesOf(square, red).first.triangleCount(), 4u);
    }
    Random turns(17);
    for (int i = 0; i < 12; ++i) {  // and turned every way, also within a tight tolerance
        const Vec3 n = normalize(Vec3{turns.range(-1, 1), turns.range(-1, 1), turns.range(-1, 1)});
        const Vec3 u = normalize(cross(std::fabs(n.y) < Real(0.9) ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, n)), v = cross(n, u);
        Mesh square = texturedSquare(2, 0, true);
        for (Vec3& p : square.positions) p = u * p.x + v * p.y;
        square.materials.assign(square.triangleCount(), 0);
        CHECK_EQ(planesOf(square, red, Real(0.005)).first.triangleCount(), 4u);
    }
    // Behind 300 layers of other planes a quad still shows only its own: blue squares, and nothing of the red in front.
    Mesh layers;
    for (int i = 0; i < 300; ++i) {
        Mesh sheet = texturedSquare(1, Real(0.5) + Real(i) * Real(0.004), true);
        sheet.materials.assign(sheet.triangleCount(), 0);
        CHECK(layers.append(sheet));
    }
    for (int c = 0; c < 2; ++c) {
        Mesh small = texturedSquare(1, 0, true);
        for (Vec3& p : small.positions) p = {p.x * Real(0.3) + Real(c) * Real(0.7), p.y * Real(0.3) + Real(c) * Real(0.7), 0};
        small.materials.assign(small.triangleCount(), 1);
        CHECK(layers.append(small));
    }
    {
        const auto [deep, deepResult] = planesOf(layers, red);
        const Image picture = combinedImage(deepResult, deepResult.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));
        const CornerAttribute& deepUv = deep.corner[size_t(deep.findAttribute(attr::kUv))];
        int blue = 0, blueFront = 0, wrong = 0;
        for (Index t = 0; t < deep.triangleCount(); t += 2) {
            if (std::fabs(deep.positions[deep.indices[t * 3]].z) > Real(0.01)) continue;  // the quads of the blue squares
            const bool front = triangleNormal(deep.positions[deep.indices[t * 3]], deep.positions[deep.indices[t * 3 + 1]], deep.positions[deep.indices[t * 3 + 2]]).z > 0;
            Real u0 = 1, u1 = 0, v0 = 1, v1 = 0;
            for (Index k = 0; k < 2; ++k) for (Index c = 0; c < 3; ++c) u0 = std::min(u0, deepUv.at(t + k, c)[0]), u1 = std::max(u1, deepUv.at(t + k, c)[0]), v0 = std::min(v0, deepUv.at(t + k, c)[1]), v1 = std::max(v1, deepUv.at(t + k, c)[1]);
            for (int y = int(v0 * Real(picture.height)) + 1; y < int(v1 * Real(picture.height)) - 1; ++y) {
                for (int x = int(u0 * Real(picture.width)) + 1; x < int(u1 * Real(picture.width)) - 1; ++x) {
                    Real texel[4];
                    picture.texelClamped(x, y, texel);
                    if (texel[3] > Real(0.5)) (texel[2] > Real(0.3) ? blue : wrong)++;
                    blueFront += front && texel[3] > Real(0.5) && texel[2] > Real(0.3);
                }
            }
        }
        CHECK(blue > blueFront && blueFront > 0);  // also from the side of the 300 layers
        CHECK_EQ(wrong, 0);
    }
    {  // Through a face that is cut out, nothing: not the inside of the far side of the closed part, which engines do not draw.
        Mesh holed = boxMesh(Real(0.5), true);
        holed.materials.assign(holed.triangleCount(), 0);
        const int alpha = holed.requireAttribute(attr::kColor, 4);
        for (Index t = 0; t < holed.triangleCount(); ++t) {
            for (Index c = 0; c < 3; ++c) {
                Real* p = holed.corner[size_t(alpha)].at(t, c);
                p[0] = p[1] = p[2] = 1;
                p[3] = t >= 10 ? 0 : 1;  // the face toward +Z
            }
        }
        const auto [cut, cutResult] = planesOf(holed, R"({"materials": [{"alphaMode": "MASK", "alphaCutoff": 0.5, "pbrMetallicRoughness": {"baseColorFactor": [1, 0, 0, 1]}}]})");
        const Image picture = combinedImage(cutResult, cutResult.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));
        const CornerAttribute& cutUv = cut.corner[size_t(cut.findAttribute(attr::kUv))];
        int looked = 0;
        for (Index t = 0; t < cut.triangleCount(); t += 2) {
            const Vec3 n = triangleNormal(cut.positions[cut.indices[t * 3]], cut.positions[cut.indices[t * 3 + 1]], cut.positions[cut.indices[t * 3 + 2]]);
            if (!(n.z > 0 && std::fabs(cut.positions[cut.indices[t * 3]].z) > Real(0.4))) continue;  // seen from above: the top, the bottom's inside
            Real u = 0, v = 0, texel[4];
            for (Index c = 0; c < 3; ++c) u += (cutUv.at(t, c)[0] + cutUv.at(t + 1, c)[0]) / 6, v += (cutUv.at(t, c)[1] + cutUv.at(t + 1, c)[1]) / 6;
            picture.texelClamped(int(u * Real(picture.width)), int(v * Real(picture.height)), texel);
            CHECK(texel[3] < Real(0.5));
            ++looked;
        }
        CHECK_EQ(looked, 2);
    }
    {  // A stick standing on a card: the card's plane holds only the stick's end, a sliver of it, and must not draw all of
       // it flattened onto the card, where its far end would show.
        Mesh scene = texturedSquare(4, 0, true);
        for (Vec3& p : scene.positions) p = {0, p.x * 2 - 1, p.y * 2 - 1};
        scene.materials.assign(scene.triangleCount(), 1);
        Mesh stick = boxMesh(Real(0.5), true);
        for (Vec3& p : stick.positions) p = {p.x + Real(0.5), p.y * Real(0.1), p.z * Real(0.1)};  // from the card out to x = 1
        stick.materials.assign(stick.triangleCount(), 0);
        CHECK(scene.append(stick));
        const auto [touch, touchResult] = planesOf(scene, red);
        const Image picture = combinedImage(touchResult, touchResult.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));
        const CornerAttribute& touchUv = touch.corner[size_t(touch.findAttribute(attr::kUv))];
        int redOnCard = 0, cardTexels = 0;
        for (Index t = 0; t < touch.triangleCount(); t += 2) {
            const Vec3 a0 = touch.positions[touch.indices[t * 3]];
            const Vec3 n = normalize(triangleNormal(a0, touch.positions[touch.indices[t * 3 + 1]], touch.positions[touch.indices[t * 3 + 2]]));
            if (!(n.x > Real(0.99) && std::fabs(a0.x) < Real(0.05))) continue;  // the card's side toward the stick
            Real u0 = 1, u1 = 0, v0 = 1, v1 = 0;
            for (Index k = 0; k < 2; ++k) for (Index c = 0; c < 3; ++c) u0 = std::min(u0, touchUv.at(t + k, c)[0]), u1 = std::max(u1, touchUv.at(t + k, c)[0]), v0 = std::min(v0, touchUv.at(t + k, c)[1]), v1 = std::max(v1, touchUv.at(t + k, c)[1]);
            for (int y = int(v0 * Real(picture.height)); y < int(v1 * Real(picture.height)); ++y) {
                for (int x = int(u0 * Real(picture.width)); x < int(u1 * Real(picture.width)); ++x) {
                    Real texel[4];
                    picture.texelClamped(x, y, texel);
                    ++cardTexels;
                    redOnCard += texel[3] > Real(0.5) && texel[0] > Real(0.5);
                }
            }
        }
        CHECK(cardTexels > 0);
        CHECK_EQ(redOnCard, 0);
        int farEnd = 0;  // the stick's far end shows, on a quad that faces away from the card
        for (Index q = 0; q < touch.triangleCount(); q += 2) {
            const Vec3 a0 = touch.positions[touch.indices[q * 3]];
            farEnd += triangleNormal(a0, touch.positions[touch.indices[q * 3 + 1]], touch.positions[touch.indices[q * 3 + 2]]).x > 0 && a0.x > Real(0.9);
        }
        CHECK(farEnd > 0);
        for (Index q = 0; q < touch.triangleCount(); q += 2) {  // and no quad is kept that shows nothing
            Real u0 = 1, u1 = 0, v0 = 1, v1 = 0;
            for (Index k = 0; k < 2; ++k) for (Index c = 0; c < 3; ++c) u0 = std::min(u0, touchUv.at(q + k, c)[0]), u1 = std::max(u1, touchUv.at(q + k, c)[0]), v0 = std::min(v0, touchUv.at(q + k, c)[1]), v1 = std::max(v1, touchUv.at(q + k, c)[1]);
            bool any = false;
            for (int y = int(v0 * Real(picture.height)); y < int(v1 * Real(picture.height)) && !any; ++y) {
                for (int x = int(u0 * Real(picture.width)); x < int(u1 * Real(picture.width)) && !any; ++x) {
                    Real texel[4];
                    picture.texelClamped(x, y, texel);
                    any = texel[3] > Real(0.5);
                }
            }
            CHECK(any);
        }
    }
    {  // Without a tolerance it is chosen: tight for a solid, loose for leaves scattered in a ball.
        auto chosen = [&](const Mesh& m) {  // which of the four explicit tolerances gives the same cloud
            Mesh automatic;
            MeshLoadInfo info;
            std::string error;
            BillboardSettings choose;
            choose.size = 64;
            choose.cloud = 48;
            CHECK_MSG(bakeBillboards(m, lookFrom(red, {}), choose, automatic, info, error), error);
            for (Real share : {Real(0.005), Real(0.01), Real(0.02), Real(0.04)}) {
                Mesh fixed;
                BillboardSettings explicitly = choose;
                explicitly.tolerance = share;
                CHECK_MSG(bakeBillboards(m, lookFrom(red, {}), explicitly, fixed, info, error), error);
                if (fixed.positions == automatic.positions && fixed.indices == automatic.indices) return share;
            }
            return Real(0);
        };
        Mesh stick = boxMesh(Real(0.5), true);  // a closed rod
        for (Vec3& p : stick.positions) p = {p.x * Real(0.2), p.y * 2, p.z * Real(0.2)};
        stick.materials.assign(stick.triangleCount(), 0);
        Mesh leaves;
        Random rng(4);
        for (int i = 0; i < 300; ++i) {
            Mesh leaf = texturedSquare(1, 0, true);
            const Vec3 at = normalize(Vec3{rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)}) * rng.range(Real(0.3), 1);
            const Vec3 n = normalize(Vec3{rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)});
            const Vec3 u = normalize(cross(std::fabs(n.y) < Real(0.9) ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, n)), v = cross(n, u);
            for (Vec3& p : leaf.positions) p = at + (u * (p.x - Real(0.5)) + v * (p.y - Real(0.5))) * Real(0.08);
            leaf.materials.assign(leaf.triangleCount(), 0);
            CHECK(leaves.append(leaf));
        }
        const Real rod = chosen(stick), crown = chosen(leaves);
        CHECK(rod > 0 && crown > 0 && rod < crown);
    }
    // With one plane, what fits none goes to it and shows on it, however far: a blue square beside and behind a red one.
    Mesh two = texturedSquare(1, 0, true), far = two;
    for (Vec3& p : far.positions) p = {p.x + 2, p.y, 1};
    two.materials.assign(two.triangleCount(), 0);
    far.materials.assign(far.triangleCount(), 1);
    CHECK(two.append(far));
    Mesh one;
    MeshLoadInfo oneResult;
    std::string error;
    BillboardSettings single;
    single.size = 256;
    single.cloud = 1;
    CHECK_MSG(bakeBillboards(two, lookFrom(red, {}), single, one, oneResult, error), error);
    CHECK_EQ(one.triangleCount(), 4u);
    const Image both = combinedImage(oneResult, oneResult.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));
    int reds = 0, blues = 0;
    for (uint32_t y = 0; y < both.height; ++y) {
        for (uint32_t x = 0; x < both.width; ++x) {
            Real texel[4];
            both.texelClamped(int(x), int(y), texel);
            if (texel[3] > Real(0.5)) (texel[2] > Real(0.5) ? blues : reds)++;
        }
    }
    CHECK(reds > 100 && blues > 100);
}

// An impostor: the model from frames x frames directions, laid out by octahedral mapping, with what a runtime needs to
// find the frames: each listed direction must map back to its own frame by the mapping it states.
OPTIMA_TEST(pipeline, impostors_show_each_direction_in_its_frame) {
    Mesh model = smoothBall(), nub = boxMesh(Real(0.2), true);  // a blue nub on the side of +X
    for (Vec3& p : nub.positions) p = p + Vec3{Real(0.9), 0, 0};
    model.materials.assign(model.triangleCount(), 0);
    nub.materials.assign(nub.triangleCount(), 1);
    CHECK(model.append(nub));
    const GltfAppearance look = lookFrom(R"({"materials": [{"pbrMetallicRoughness": {"baseColorFactor": [1, 0, 0, 1]}},
        {"pbrMetallicRoughness": {"baseColorFactor": [0, 0, 1, 1]}}]})", {});
    for (const bool hemisphere : {true, false}) {
        ImpostorSettings settings;
        settings.frames = 8;
        settings.frameSize = 64;
        settings.hemisphere = hemisphere;
        Mesh quad;
        MeshLoadInfo result;
        Image normals, depth;
        Json description;
        std::string error;
        CHECK_MSG(bakeImpostor(model, look, settings, quad, result, normals, depth, description, error), error);
        CHECK_EQ(quad.triangleCount(), 2u);
        const Image colour = combinedImage(result, result.appearance->materials.items[0].find("pbrMetallicRoughness")->find("baseColorTexture"));
        CHECK(colour.width == 512 && colour.height == 512 && normals.width == 512 && depth.width == 512);
        const Json* views = description.find("views");
        CHECK(views && views->items.size() == 64);
        if (!views || views->items.size() != 64 || colour.width != 512) continue;
        const Real radius = Real(description.getNumber("radius", 0));
        CHECK_NEAR(radius, std::sqrt(1.05 * 1.05 + 0.08), 0.005);  // from the middle of the box to the far corners of the nub
        size_t towardsX = 0, awayX = 0;
        bool below = false;
        for (size_t k = 0; k < 64; ++k) {
            const Json& view = views->items[k];
            const Json* d = view.find("direction");
            const Vec3 dir{Real(d->items[0].number), Real(d->items[1].number), Real(d->items[2].number)};
            CHECK_NEAR(length(dir), 1, 1e-6);
            below |= dir.y < Real(-0.01);
            // Back to the square by the mapping the description states.
            const Vec3 p = dir * (Real(1) / (std::fabs(dir.x) + std::fabs(dir.y) + std::fabs(dir.z)));
            Real u, v;
            if (hemisphere) {
                u = p.x + p.z;
                v = p.x - p.z;
            } else if (p.y >= 0) {
                u = p.x;
                v = p.z;
            } else {
                u = (1 - std::fabs(p.z)) * (p.x < 0 ? -1 : 1);
                v = (1 - std::fabs(p.x)) * (p.z < 0 ? -1 : 1);
            }
            CHECK_EQ(int(std::floor((u + 1) / 2 * 8)), int(view.getNumber("column", -1)));
            CHECK_EQ(int(std::floor((v + 1) / 2 * 8)), int(view.getNumber("row", -1)));
            CHECK_EQ(size_t(view.getNumber("row", 0) * 8 + view.getNumber("column", 0)), k);
            const Json* first = views->items[towardsX].find("direction");
            const Json* last = views->items[awayX].find("direction");
            if (dir.x > first->items[0].number) towardsX = k;
            if (dir.x < last->items[0].number) awayX = k;
        }
        CHECK_EQ(below, !hemisphere);
        // The middle of a frame, and how much of it the model covers.
        auto at = [&](const Image& image, size_t k, Real x, Real y) {  // x, y in [-1, 1] across the frame, y upwards
            std::array<Real, 4> c{};
            const Real gutter = 2;
            const Real px = Real(k % 8) * 64 + gutter + (x + 1) / 2 * (64 - 2 * gutter), py = Real(k / 8) * 64 + gutter + (1 - y) / 2 * (64 - 2 * gutter);
            image.texelClamped(int(px), int(py), c.data());
            return c;
        };
        const std::array<Real, 4> nubSeen = at(colour, towardsX, 0, 0), ballSeen = at(colour, awayX, 0, 0);
        CHECK(nubSeen[2] > Real(0.5) && nubSeen[0] < Real(0.1));  // the nub faces this frame
        CHECK(ballSeen[0] > Real(0.5) && ballSeen[2] < Real(0.1));  // and is hidden behind the ball in that one
        size_t towardsZ = 0;  // seen from +Z, +X is on the right: not mirrored
        for (size_t k = 0; k < 64; ++k) towardsZ = views->items[k].find("direction")->items[2].number > views->items[towardsZ].find("direction")->items[2].number ? k : towardsZ;
        CHECK(at(colour, towardsZ, Real(0.92), 0)[2] > Real(0.5) && at(colour, towardsZ, Real(-0.92), 0)[0] > Real(0.5));  // the ball hides the nub up to 0.86
        for (const size_t k : {towardsX, awayX, size_t(27)}) {
            const Json* d = views->items[k].find("direction");
            const Vec3 dir{Real(d->items[0].number), Real(d->items[1].number), Real(d->items[2].number)};
            const std::array<Real, 4> n = at(normals, k, 0, 0);
            CHECK(dot(Vec3{n[0] * 2 - 1, n[1] * 2 - 1, n[2] * 2 - 1}, dir) > Real(0.95));  // facing the viewer, in the model's space
            CHECK(at(depth, k, 0, 0)[0] > Real(0.9));                                       // in front of the middle
            CHECK_EQ(at(colour, k, Real(0.97), Real(0.97))[3], Real(0));                    // the corners are empty
            double covered = 0;
            for (int j = 0; j < 40; ++j) {
                for (int i = 0; i < 40; ++i) covered += at(colour, k, (Real(i) + Real(0.5)) / 20 - 1, (Real(j) + Real(0.5)) / 20 - 1)[3];
            }
            if (k == 27) CHECK_NEAR(covered / 1600, 3.14159 / 4 / (radius * radius), 0.05);  // nearly the disc of the ball
        }
    }
    // A two-sided sheet facing +Z, seen from behind: its normals face the viewer there too.
    Mesh sheet = texturedSquare(2, 0, true);
    sheet.materials.assign(sheet.triangleCount(), 0);
    ImpostorSettings settings;
    settings.frames = 8;
    settings.frameSize = 32;
    Mesh quad;
    MeshLoadInfo result;
    Image normals, depth;
    Json description;
    std::string error;
    CHECK_MSG(bakeImpostor(sheet, lookFrom(R"({"materials": [{"doubleSided": true}]})", {}), settings, quad, result, normals, depth, description, error), error);
    const Json* views = description.find("views");
    size_t behind = 0;
    for (size_t k = 0; k < views->items.size(); ++k) behind = views->items[k].find("direction")->items[2].number < views->items[behind].find("direction")->items[2].number ? k : behind;
    Real n[4] = {};
    normals.texelClamped(int(behind % 8) * 32 + 16, int(behind / 8) * 32 + 16, n);
    CHECK(n[2] < Real(0.2));  // -Z, as seen from there
}

// Large models go in eight parts at once first. They must not lose to the whole way at once, and the parts depend on the
// model alone: the hash is the same on every machine and with any number of threads.
OPTIMA_TEST(pipeline, large_models_reduce_in_parts_without_more_error) {
    const Mesh ball = detailedSphere(330);
    CHECK(ball.triangleCount() >= 400000);
    MeshQuery original;
    original.build(ball);
    Real error[2] = {};
    Mesh outputs[2];
    for (bool parts : {false, true}) {
        SimplifySettings ss;
        ss.triangleRatio = Real(0.05);
        ss.inParts = parts;
        const SimplifyResult r = simplify(ball, outputs[parts], ss);
        CHECK(std::abs(int(r.trianglesAfter) - int(ball.triangleCount() / 20)) <= 2);
        CHECK_EQ(r.origin.size(), size_t(outputs[parts].vertexCount()));
        MeshQuery reduced;
        reduced.build(outputs[parts]);
        error[parts] = std::max(sampledHausdorff(ball, reduced), sampledHausdorff(outputs[parts], original));
    }
    CHECK_MSG(error[1] <= error[0] * Real(1.05), std::to_string(error[1]) + " in parts, " + std::to_string(error[0]) + " at once");
    uint64_t hash = 1469598103934665603ull;
    for (const Vec3& p : outputs[1].positions) for (Real x : {p.x, p.y, p.z}) { uint32_t b; std::memcpy(&b, &x, 4); hash = (hash ^ b) * 1099511628211ull; }
    for (Index i : outputs[1].indices) hash = (hash ^ i) * 1099511628211ull;
    CHECK_MSG(hash == 161049962434027810ull, "hash " + std::to_string(hash));
    // A small target goes the whole way at once: the locked borders would take most of it. And locks that are not to be
    // respected are not, also in parts.
    auto same = [&](const SimplifySettings& a, const SimplifySettings& b, const VertexInfluence* withA) {
        Mesh x, y;
        simplify(ball, x, a, withA);
        simplify(ball, y, b);
        return x.positions == y.positions && x.indices == y.indices;
    };
    SimplifySettings few;
    few.useTriangleRatio = false;
    few.useTriangleCount = true;
    few.triangleCount = 3000;
    SimplifySettings whole = few;
    whole.inParts = false;
    CHECK(same(few, whole, nullptr));
    SimplifySettings ignoring;
    ignoring.triangleRatio = Real(0.05);
    ignoring.respectVertexLocks = false;
    VertexInfluence everyThird;
    everyThird.locks.assign(ball.vertexCount(), 0);
    for (Index v = 0; v < ball.vertexCount(); v += 3) everyThird.locks[v] = 1;
    SimplifySettings plain;
    plain.triangleRatio = Real(0.05);
    CHECK(same(ignoring, plain, &everyThird));
}


using Key3 = std::array<Real, 3>;

OPTIMA_TEST(pipeline, cluster_lod_cuts_meet_without_cracks) {
    // A closed bumpy ball, the same far from the origin, a smooth one, an open wavy sheet with a seam of texture
    // coordinates down its middle, a flat one, where reducing moves nothing, and 400 small boxes, which hardly reduce.
    Mesh sheet;
    const int n = 40;
    for (int j = 0; j <= n; ++j) {
        for (int i = 0; i <= n; ++i) sheet.addVertex({Real(i) / n, Real(0.05) * Real(fp::sin(9.0 * i / n) * fp::cos(7.0 * j / n)), Real(j) / n});
    }
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const Index a = Index(j * (n + 1) + i), b = a + 1, d = Index((j + 1) * (n + 1) + i), c = d + 1;
            sheet.addTriangle(a, b, c);
            sheet.addTriangle(a, c, d);
        }
    }
    const int uv = sheet.requireAttribute(attr::kUv, 2);
    for (Index t = 0; t < sheet.triangleCount(); ++t) {
        for (uint32_t k = 0; k < 3; ++k) {
            const Vec3 p = sheet.positions[sheet.indices[size_t(t) * 3 + k]];
            Real* q = sheet.corner[size_t(uv)].at(t, k);
            q[0] = p.x + (t % (2 * n) < Index(n) ? Real(0) : Real(1));  // the right half lies elsewhere in the texture
            q[1] = p.z;
        }
    }
    Mesh flat = sheet;
    for (Vec3& p : flat.positions) p.y = 0;
    struct Model {
        const char* name;
        Mesh mesh;
    };
    Mesh far = detailedSphere(48), smooth = far, boxes;
    for (Vec3& p : far.positions) p = p + Vec3{10000, 10000, 10000};
    for (Vec3& p : smooth.positions) p = normalize(p);  // the same on every machine, unlike one made with std::cos
    for (int i = 0; i < 400; ++i) {
        Mesh box = boxMesh(Real(0.1), true);
        for (Vec3& p : box.positions) p = p + Vec3{Real(i % 20), 0, Real(i / 20)};
        boxes.append(box);
    }
    for (const Model& model : {Model{"ball", detailedSphere(48)}, Model{"far ball", far}, Model{"smooth ball", smooth},
                               Model{"sheet", sheet}, Model{"flat sheet", flat}, Model{"boxes", boxes}}) {
        ClusterSettings settings;
        settings.maxTriangles = 124;
        settings.maxVertices = 64;
        ClusterLod lod;
        std::string error;
        CHECK_MSG(buildClusterLod(model.mesh, settings, lod, error), error);
        Index atZero = 0, roots = 0, rootTriangles = 0;
        uint32_t deepest = 0;
        std::vector<Real> thresholds{0, std::numeric_limits<Real>::infinity()};
        for (const Cluster& c : lod.clusters) {
            CHECK(c.triangleCount >= 1 && c.triangleCount <= settings.maxTriangles);
            std::set<Index> vertices(&lod.mesh.indices[size_t(c.firstTriangle) * 3], &lod.mesh.indices[size_t(c.firstTriangle + c.triangleCount) * 3]);
            CHECK(vertices.size() <= settings.maxVertices);
            CHECK(c.error >= 0 && c.parentError >= c.error);
            if (c.level == 0) {
                CHECK_EQ(c.error, Real(0));
                atZero += c.triangleCount;
            }
            deepest = std::max(deepest, c.level);
            if (std::isinf(c.parentError)) {
                ++roots;
                rootTriangles += c.triangleCount;
            } else {  // the parent's sphere holds this one's
                CHECK_MSG(length(c.center - c.parentCenter) + c.radius <= c.parentRadius, model.name);
                thresholds.push_back(c.parentError);
                thresholds.push_back(std::nextafter(c.parentError, Real(0)));
                thresholds.push_back((c.error + c.parentError) / 2);
            }
            for (Index t = c.firstTriangle; t < c.firstTriangle + c.triangleCount; ++t) {  // a cluster lies in its sphere
                for (int k = 0; k < 3; ++k) CHECK(length(lod.mesh.positions[lod.mesh.indices[size_t(t) * 3 + size_t(k)]] - c.center) <= c.radius * Real(1.0001));
            }
        }
        CHECK_EQ(atZero, model.mesh.triangleCount());
        // The clusters made together share the error and the sphere their children see as their parent's, so that
        // the choice between them is one.
        for (const Cluster& c : lod.clusters) {
            CHECK(c.level == 0 || std::any_of(lod.clusters.begin(), lod.clusters.end(), [&](const Cluster& child) {
                      return child.parentError == c.error && child.parentCenter == c.center && child.parentRadius == c.radius;
                  }));
        }
        if (std::string(model.name) == "smooth ball") {  // reducing with much of a group locked does not fold the surface
            Index facingIn = 0;
            for (Index t = 0; t < lod.mesh.triangleCount(); ++t) {
                const Index* c = &lod.mesh.indices[size_t(t) * 3];
                const Vec3 a = lod.mesh.positions[c[0]], b = lod.mesh.positions[c[1]], d = lod.mesh.positions[c[2]];
                facingIn += dot(cross(b - a, d - a), a + b + d) < 0;
            }
            CHECK_MSG(facingIn == 0, std::to_string(facingIn) + " triangles face in");
        }
        CHECK_MSG(deepest >= 4, model.name);
        // Parts do not vanish: a box goes no lower than a tetrahedron.
        const Index coarsest = std::string(model.name) == "boxes" ? model.mesh.triangleCount() / 2 : model.mesh.triangleCount() / 8;
        CHECK_MSG(rootTriangles <= coarsest, std::string(model.name) + ": roots of " + std::to_string(rootTriangles));
        CHECK_MSG(lod.mesh.corner.size() == model.mesh.corner.size(), std::string(model.name) + " " + std::to_string(lod.mesh.corner.size()) + " " + std::to_string(lod.clusters.size()) + " " + std::to_string(deepest));
        // Every cut by an error: each edge in at most two triangles, and one only on the outline. Fewer triangles the
        // coarser the cut.
        const bool sheetLike = std::string(model.name).ends_with("sheet");
        std::sort(thresholds.begin(), thresholds.end());
        Index previous = std::numeric_limits<Index>::max();
        for (Real limit : thresholds) {
            std::map<std::pair<Key3, Key3>, int> uses;
            Index drawn = 0;
            for (const Cluster& c : lod.clusters) {
                if (!(c.error <= limit && limit < c.parentError)) continue;
                drawn += c.triangleCount;
                for (Index t = c.firstTriangle; t < c.firstTriangle + c.triangleCount; ++t) {
                    for (int k = 0; k < 3; ++k) {
                        const Vec3 a = lod.mesh.positions[lod.mesh.indices[size_t(t) * 3 + size_t(k)]];
                        const Vec3 b = lod.mesh.positions[lod.mesh.indices[size_t(t) * 3 + size_t((k + 1) % 3)]];
                        const Key3 ka{a.x, a.y, a.z}, kb{b.x, b.y, b.z};
                        ++uses[std::minmax(ka, kb)];
                    }
                }
            }
            CHECK(drawn <= previous);
            previous = drawn;
            int open = 0;
            for (const auto& [edge, count] : uses) {
                CHECK_MSG(count <= 2, model.name);
                // An open edge is a crack unless it lies on the model's own outline, the square's sides, which coarser
                // levels may move along a little.
                const auto onOutline = [](const Key3& p) {
                    return std::abs(p[0]) < Real(1e-3) || std::abs(p[0] - 1) < Real(1e-3) || std::abs(p[2]) < Real(1e-3) || std::abs(p[2] - 1) < Real(1e-3);
                };
                if (count == 1 && !(sheetLike && onOutline(edge.first) && onOutline(edge.second))) ++open;
            }
            CHECK_MSG(open == 0, std::string(model.name) + " cut at " + std::to_string(limit) + ": " + std::to_string(open) + " cracks");
        }
        ClusterLod again;
        CHECK(buildClusterLod(model.mesh, settings, again, error));
        CHECK(again.mesh.positions == lod.mesh.positions && again.mesh.indices == lod.mesh.indices && again.mesh.corner == lod.mesh.corner);
        std::printf("    %s: %zu clusters, %u levels, %u roots of %u triangles\n", model.name, lod.clusters.size(), deepest + 1, roots, rootTriangles);
    }
    ClusterLod none;
    std::string error;
    CHECK(!buildClusterLod(Mesh{}, {}, none, error) && !error.empty());
    Mesh broken = sheet;
    broken.indices[4] = broken.vertexCount();
    CHECK(!buildClusterLod(broken, {}, none, error) && !error.empty());
}
