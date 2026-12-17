// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <vector>

#include "optima/optima.h"

using namespace optima;

namespace {

constexpr int kReps = 7;

struct Samples {
    double v[kReps];
    double min() const { return *std::min_element(v, v + kReps); }
    double median() const {
        double s[kReps];
        std::copy(v, v + kReps, s);
        std::sort(s, s + kReps);
        return s[kReps / 2];
    }
};

Mesh makeSphere(int rings, int segs) {
    Mesh m;
    constexpr Real kPi = Real(3.14159265358979323846);
    Index north = m.addVertex({0, 1, 0});
    Index south = m.addVertex({0, -1, 0});
    std::vector<std::vector<Index>> ring(rings - 1, std::vector<Index>(segs));
    for (int r = 1; r < rings; ++r) {
        Real phi = kPi * Real(r) / Real(rings);
        Real y = std::cos(phi), sr = std::sin(phi);
        for (int s = 0; s < segs; ++s) {
            Real th = Real(2) * kPi * Real(s) / Real(segs);
            ring[r - 1][s] = m.addVertex({sr * std::cos(th), y, sr * std::sin(th)});
        }
    }
    for (int s = 0; s < segs; ++s) {
        int sn = (s + 1) % segs;
        m.addTriangle(north, ring[0][sn], ring[0][s]);
        m.addTriangle(south, ring[rings - 2][s], ring[rings - 2][sn]);
    }
    for (int r = 0; r + 1 < rings - 1; ++r)
        for (int s = 0; s < segs; ++s) {
            int sn = (s + 1) % segs;
            m.addTriangle(ring[r][s], ring[r][sn], ring[r + 1][sn]);
            m.addTriangle(ring[r][s], ring[r + 1][sn], ring[r + 1][s]);
        }
    return m;
}

/// n pushes, n/2 lazy re-costs, then a full drain: 2.5n queue operations through the lazy policy.
template <class Q>
double benchQueue(uint32_t n, PriorityQueueBackend backend, uint32_t& popped) {
    double t0 = platform::nowSeconds();
    Q q(n, backend);
    for (uint32_t i = 0; i < n; ++i) q.push(i, uint64_t(i * 2654435761u));
    for (uint32_t i = 0; i < n; i += 2) q.push(i, uint64_t(i));
    uint32_t id = 0;
    uint64_t key = 0;
    popped = 0;
    uint64_t prev = 0;
    while (q.pop(id, key)) {
        if (key < prev) std::fprintf(stderr, "ERROR: queue returned keys out of order\n");
        prev = key;
        ++popped;
    }
    return platform::nowSeconds() - t0;
}

double benchPool(platform::ThreadPool& pool, const MeshQuery& bvh) {
    double sink = 0.0;
    double t0 = platform::nowSeconds();
    pool.parallelFor(40000, 256, [&](uint64_t b, uint64_t e) {
        double acc = 0.0;
        for (uint64_t i = b; i < e; ++i) {
            Real a = Real(i) * Real(0.07);
            acc += bvh.distanceToPoint({std::cos(a) * Real(1.3), std::sin(a * Real(0.5)), std::sin(a) * Real(1.3)});
        }
        if (acc < -1.0) sink = acc;
    });
    (void)sink;
    return platform::nowSeconds() - t0;
}

}  // namespace

int main() {
    std::printf("=== optima benchmark (%d repetitions per measurement; min / median) ===\n", kReps);
    std::cout << platformJson() << "\n";

    // 0. One-time cost of bringing up the heap runtime (Lean runtime initialisation in
    //    Lean-enabled builds; a few microseconds for the native heap).
    {
        setDefaultPriorityQueueBackend(PriorityQueueBackend::Default);
        double t0 = platform::nowSeconds();
        {
            PriorityQueue q(16);
            uint32_t id = 0;
            uint64_t key = 0;
            q.push(1, 1);
            q.pop(id, key);
        }
        std::printf("First-use runtime init (%s): %.2f ms\n", priorityQueueBackendName(PriorityQueueBackend::Default),
                    (platform::nowSeconds() - t0) * 1e3);
    }

    // 1. Priority queue, both backends interleaved in this process.
    for (uint32_t n : {50000u, 200000u}) {
        Samples tl, tn;
        uint32_t pl = 0, pn = 0;
        for (int r = 0; r < kReps; ++r) {
            tl.v[r] = benchQueue<PriorityQueue>(n, PriorityQueueBackend::Default, pl);
            tn.v[r] = benchQueue<PriorityQueue>(n, PriorityQueueBackend::Native, pn);
        }
        if (pl != n || pn != n) std::fprintf(stderr, "ERROR: popped %u / %u, expected %u\n", pl, pn, n);
        const double ops = 2.5 * double(n);
        std::printf("Queue %7u ids (%.0f ops): %-14s min %7.4fs (%5.2f M ops/s) med %7.4fs | %-14s min %7.4fs (%5.2f M ops/s) med %7.4fs | min ratio %.2fx\n",
                    n, ops, priorityQueueBackendName(PriorityQueueBackend::Default), tl.min(), ops / tl.min() / 1e6,
                    tl.median(), "native", tn.min(), ops / tn.min() / 1e6, tn.median(), tl.min() / tn.min());
    }

    // 2. BVH.
    Mesh m50k = makeSphere(160, 160);
    double t0 = platform::nowSeconds();
    MeshQuery bvh;
    bvh.build(m50k);
    double bvhBuild = platform::nowSeconds() - t0;
    Samples q;
    double distSum = 0.0;
    for (int r = 0; r < kReps; ++r) {
        t0 = platform::nowSeconds();
        for (int i = 0; i < 50000; ++i) {
            Real a = Real(i) * Real(0.13);
            distSum += bvh.distanceToPoint({std::cos(a) * Real(1.2), std::sin(a * Real(0.7)), std::sin(a) * Real(1.2)});
        }
        q.v[r] = platform::nowSeconds() - t0;
    }
    std::printf("BVH (%u tris): build %.4fs | 50k closestPoint min %.4fs (%.0f kQ/s) med %.4fs (checksum %.1f)\n",
                m50k.triangleCount(), bvhBuild, q.min(), 50.0 / q.min(), q.median(), distSum);

    // 3. QEM simplifier, both backends interleaved in this process.
    for (auto [rings, segs] : std::vector<std::pair<int, int>>{{72, 72}, {160, 160}}) {
        Mesh src = makeSphere(rings, segs);
        SimplifySettings ss;
        ss.useTriangleRatio = true;
        ss.triangleRatio = Real(0.25);
        Samples tl, tn;
        Index trisL = 0, trisN = 0;
        size_t colL = 0, colN = 0;
        for (int r = 0; r < kReps; ++r) {
            Mesh dst;
            setDefaultPriorityQueueBackend(PriorityQueueBackend::Default);
            auto a = simplify(src, dst, ss);
            tl.v[r] = a.seconds;
            trisL = a.trianglesAfter;
            colL = a.collapses;
            dst = Mesh();
            setDefaultPriorityQueueBackend(PriorityQueueBackend::Native);
            auto b = simplify(src, dst, ss);
            tn.v[r] = b.seconds;
            trisN = b.trianglesAfter;
            colN = b.collapses;
        }
        setDefaultPriorityQueueBackend(PriorityQueueBackend::Default);
        std::printf("Simplify %u -> %u tris (%zu collapses): %-14s min %7.4fs (%6.1fk coll/s) med %7.4fs | %-14s min %7.4fs (%6.1fk coll/s) med %7.4fs | min ratio %.2fx | output %u vs %u tris\n",
                    src.triangleCount(), trisN, colL, priorityQueueBackendName(PriorityQueueBackend::Default), tl.min(),
                    double(colL) / tl.min() / 1e3, tl.median(), "native", tn.min(), double(colN) / tn.min() / 1e3,
                    tn.median(), tl.min() / tn.min(), trisL, trisN);
    }

    // 4. Voxel remesher.
    {
        Mesh src = makeSphere(40, 40);
        RemeshSettings rs;
        rs.onScreenSize = 48;
        rs.holeFilling = HoleFilling::Medium;
        Samples rr;
        RemeshResult last{};
        for (int r = 0; r < kReps; ++r) {
            Mesh dst;
            last = remesh(src, dst, rs);
            rr.v[r] = last.seconds;
        }
        std::printf("Remesh (grid %ux%ux%u): extracted %u -> final %u tris, min %.4fs med %.4fs\n", last.gridSize[0],
                    last.gridSize[1], last.gridSize[2], last.trianglesExtracted, last.trianglesAfterReduction,
                    rr.min(), rr.median());
    }

    // 5. Atlas, mapping image and bakers.
    {
        Mesh high = makeSphere(48, 48);
        Mesh low;
        SimplifySettings ss;
        ss.useTriangleRatio = true;
        ss.triangleRatio = Real(0.2);
        simplify(high, low, ss);
        AtlasSettings as;
        as.width = 256;
        as.height = 256;
        as.mode = ChartMode::Regenerate;
        Samples sa, sm, sn, so;
        AtlasResult ar{};
        size_t mapped = 0;
        for (int r = 0; r < kReps; ++r) {
            Mesh work = low;
            t0 = platform::nowSeconds();
            ar = generateAtlas(work, as);
            sa.v[r] = platform::nowSeconds() - t0;
            MeshQuery highQ;
            highQ.build(high);
            MappingImage map(256, 256);
            t0 = platform::nowSeconds();
            buildMappingImage(work, high, highQ, {}, map);
            sm.v[r] = platform::nowSeconds() - t0;
            mapped = map.mappedCount();
            Image img;
            t0 = platform::nowSeconds();
            bakeNormals(high, work, map, {}, img);
            sn.v[r] = platform::nowSeconds() - t0;
            t0 = platform::nowSeconds();
            bakeAmbientOcclusion(high, highQ, map, 32, Real(0.5), {}, img);
            so.v[r] = platform::nowSeconds() - t0;
        }
        std::printf("Atlas (%u charts, fill %.2f, max stretch %.2f): min %.4fs | Map 256^2 (%zu texels): min %.4fs | Normals: min %.4fs | AO 32 rays: min %.4fs\n",
                    ar.charts, double(ar.fillRatio), double(ar.maxStretch), sa.min(), mapped, sm.min(), sn.min(), so.min());
    }

    // 6. Thread pool scaling on BVH queries.
    {
        uint32_t hw = platform::hardwareThreads();
        std::vector<uint32_t> counts = {1};
        if (hw >= 2) counts.push_back(2);
        if (hw >= 4) counts.push_back(4);
        if (hw > 4) counts.push_back(hw);
        double base = 0.0;
        for (uint32_t th : counts) {
            platform::ThreadPool pool(th);
            Samples s;
            for (int r = 0; r < kReps; ++r) s.v[r] = benchPool(pool, bvh);
            if (th == 1) base = s.min();
            std::printf("ThreadPool (%2u threads, 40k BVH queries): min %.4fs (%.2fx) med %.4fs\n", th, s.min(), base / s.min(),
                        s.median());
        }
    }

    auto mem = platform::processMemory();
    std::printf("Peak RSS: %.1f MiB\n", double(mem.peakBytes) / (1024.0 * 1024.0));
    return 0;
}
