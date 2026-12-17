// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <vector>

#include "optima/mesh.h"

namespace optima {

/// Bounding-volume hierarchy over the triangles of a mesh (static, shared by all queries).
///
/// Interior nodes store two child bounds in a single AABB pair ("wide" node), leaves hold a
/// small run of triangle ids. Build is median-split on the longest axis and runs in parallel
/// above a grain size; queries are read-only and therefore safe to run from many threads.
class MeshQuery {
public:
    /// `threads` = 0 uses `platform::hardwareThreads()`. It only decides how many subtrees are
    /// built concurrently: median splits order triangles by (centroid, index), a total order, so the
    /// tree is a function of the mesh and `leafSize` alone.
    void build(const Mesh& mesh, uint32_t leafSize = 4, uint32_t threads = 0);
    bool empty() const { return triangles_.empty(); }
    Index triangleCount() const { return Index(triangles_.size()); }

    /// The tree as a canonical sequence, for reproducibility checks: leaves in depth-first order,
    /// each as its triangle count followed by its triangle ids sorted ascending. Two trees with
    /// equal sequences partition the triangles identically and are traversed in the same order.
    std::vector<Index> leafLayout() const;

    /// Closest point on the surface to `p`. Returns the distance (or `maxDistance` when nothing is
    /// nearer) and fills the triangle id and barycentric coordinates of the closest point. With `facing`,
    /// only triangles whose normal points that way count.
    Real closestPoint(Vec3 p, Index& triangle, Real& u, Real& v, Real maxDistance, const Vec3* facing = nullptr) const;
    Real distanceToPoint(Vec3 p, Real maxDistance = std::numeric_limits<Real>::infinity()) const {
        Index t;
        Real u, v;
        return closestPoint(p, t, u, v, maxDistance);
    }

    /// First intersection along the ray (direction need not be normalised; `hit.t` is the
    /// parameter in units of the direction length). Returns false when there is no hit. A finite `hit.t`
    /// on entry limits the distance, so use a new SurfaceHit for every ray that should not be limited.
    bool raycast(Vec3 origin, Vec3 dir, SurfaceHit& hit, bool cullBackfaces = false) const;

    /// Visits exactly the triangles whose bounding box the segment [origin, origin + dir]
    /// intersects (up to floating-point rounding right at a box boundary). `fn(triangle)` may
    /// return false to stop early.
    template <class Fn>
    void forEachCandidate(Vec3 origin, Vec3 dir, Fn&& fn) const {
        if (empty()) return;
        auto hitBox = [&](const AABB& b) -> bool {
            Real tmin = Real(0), tmax = Real(1);
            for (int ax = 0; ax < 3; ++ax) {
                Real o = origin[ax], d = dir[ax];
                if (std::fabs(d) <= Real(1e-30)) {
                    if (o < b.mn[ax] || o > b.mx[ax]) return false;
                    continue;
                }
                Real t0 = (b.mn[ax] - o) / d;
                Real t1 = (b.mx[ax] - o) / d;
                if (t0 > t1) std::swap(t0, t1);
                tmin = std::max(tmin, t0);
                tmax = std::min(tmax, t1);
                if (tmin > tmax) return false;
            }
            return true;
        };
        auto visitLeaf = [&](Index leaf) -> bool {
            const Index start = starts_[leaf];
            const Index count = counts_[leaf];
            for (Index i = 0; i < count; ++i) {
                const Index t = triangles_[start + i];
                AABB tb;
                tb.expand(a_[t]);
                tb.expand(b_[t]);
                tb.expand(c_[t]);
                if (!hitBox(tb)) continue;
                if (!fn(t)) return false;
            }
            return true;
        };
        if (bounds_.empty()) {
            visitLeaf(0);
            return;
        }
        constexpr Index kLeafBit = 0x80000000u;
        Index stack[128];
        int sp = 0;
        stack[sp++] = 0;
        while (sp > 0) {
            const Index node = stack[--sp];
            for (int c = 0; c < 2; ++c) {
                const AABB& box = bounds_[size_t(node) * 2 + c];
                if (box.empty() || !hitBox(box)) continue;
                const Index child = children_[size_t(node) * 2 + c];
                if (child == kInvalidIndex) continue;
                if (child & kLeafBit) {
                    if (!visitLeaf(child & ~kLeafBit)) return;
                } else if (sp < 128) {
                    stack[sp++] = child;
                }
            }
        }
    }

    /// Separating-axis overlap test of a triangle with an oriented box (used by voxelisation).
    static bool triangleOverlapsBox(Vec3 a, Vec3 b, Vec3 c, const AABB& box);

    size_t nodeCount() const { return bounds_.size() / 2; }

private:
    std::vector<AABB> bounds_;        ///< 2 per interior node
    std::vector<Index> children_;     ///< 2 per interior node: child index or 0x8000_0000 | leaf
    std::vector<Index> starts_;       ///< per leaf: first triangle run index
    std::vector<Index> counts_;       ///< per leaf: run length
    std::vector<Index> triangles_;    ///< triangle ids, grouped by leaf
    std::vector<Vec3> a_, b_, c_;     ///< triangle corners, indexed by triangle id

    friend class OcclusionQuery;
};

/// Answers only whether anything is in the way up to and including `maxT`. Finds what `MeshQuery::raycast` finds, in half to
/// two thirds of the time: it stops at the first hit and tests four boxes at once. For very many rays against one mesh.
/// A `maxT` that is not a number, or negative, means no hit. With `fromBehind`, only triangles that the ray leaves through
/// their back count, as seen by a viewer at its end. Refers to the query it is made from.
class OcclusionQuery {
public:
    explicit OcclusionQuery(const MeshQuery& query);
    bool occluded(Vec3 origin, Vec3 dir, Real maxT = std::numeric_limits<Real>::infinity(), bool fromBehind = false) const;

private:
    struct Node {
        Real mn[3][4], mx[3][4];  ///< four boxes, axis by axis
        Index child[4];           ///< as in MeshQuery; those that are missing come last
    };
    const MeshQuery& query_;
    std::vector<Node> nodes_;
};

Real sampledHausdorff(const Mesh& from, const MeshQuery& to, Real maxDistance = std::numeric_limits<Real>::infinity());

}  // namespace optima
