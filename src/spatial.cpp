// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/spatial.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

#include "optima/platform.h"

namespace optima {

namespace {

constexpr Index kLeafBit = 0x80000000u;

// Strict total order on triangle indices: centroid along one axis, index as the tie-break.
// std::nth_element only fixes the partition with respect to this order, so with equal keys which
// side of the split a tied triangle lands on is decided by the standard library's algorithm, and
// the resulting tree decides query traversal order. A total order makes each split unique, so the
// tree depends on nothing but the mesh: neither on the library nor on how the build is scheduled.
struct ByCentroidAxis {
    const std::vector<Vec3>& centroids;
    int axis;
    bool operator()(Index i1, Index i2) const {
        const Real c1 = centroids[i1][axis];
        const Real c2 = centroids[i2][axis];
        return c1 < c2 || (c1 == c2 && i1 < i2);
    }
};

inline Real boxDistanceSq(Vec3 p, const AABB& b) {
    Real dx = p.x < b.mn.x ? b.mn.x - p.x : (p.x > b.mx.x ? p.x - b.mx.x : Real(0));
    Real dy = p.y < b.mn.y ? b.mn.y - p.y : (p.y > b.mx.y ? p.y - b.mx.y : Real(0));
    Real dz = p.z < b.mn.z ? b.mn.z - p.z : (p.z > b.mx.z ? p.z - b.mx.z : Real(0));
    return dx * dx + dy * dy + dz * dz;
}

constexpr Real kBoxRounding = Real(1) + Real(4) * std::numeric_limits<Real>::epsilon();  // of both products in the test

/// Positive infinity also for -0: the box test is written so that 0 * infinity, a ray in the plane of a side, keeps the
/// box. Negative infinity would reject it.
inline Vec3 inverseDirection(Vec3 dir) {
    auto inverse = [](Real d) { return std::fabs(d) > Real(1e-30) ? Real(1) / d : std::numeric_limits<Real>::infinity(); };
    return {inverse(dir.x), inverse(dir.y), inverse(dir.z)};
}

inline bool intersectRayBox(Vec3 origin, Vec3 invDir, const AABB& b, Real maxT, Real& tNear) {
    Real tmin = Real(0);
    Real tmax = maxT;
    for (int ax = 0; ax < 3; ++ax) {
        Real t0 = (b.mn[ax] - origin[ax]) * invDir[ax];
        Real t1 = (b.mx[ax] - origin[ax]) * invDir[ax];
        if (t0 > t1) std::swap(t0, t1);
        tmin = std::max(tmin, t0);
        tmax = std::min(tmax, t1 * kBoxRounding);
        if (tmin > tmax) return false;
    }
    tNear = tmin;
    return true;
}

struct SubtreeBuf {
    std::vector<AABB> bounds;
    std::vector<Index> children;
    std::vector<Index> starts;
    std::vector<Index> counts;
};

struct BuildCtx {
    const std::vector<AABB>& triBoxes;
    const std::vector<Vec3>& centroids;
    std::vector<Index>& order;
    uint32_t leafSize;

    Index buildRange(Index begin, Index end, AABB& outBox, SubtreeBuf& buf) {
        AABB box;
        AABB cbox;
        for (Index i = begin; i < end; ++i) {
            Index t = order[i];
            box.expand(triBoxes[t]);
            cbox.expand(centroids[t]);
        }
        outBox = box;

        const Index count = end - begin;
        if (count <= leafSize) {
            Index leaf = static_cast<Index>(buf.starts.size());
            buf.starts.push_back(begin);
            buf.counts.push_back(count);
            return kLeafBit | leaf;
        }

        Vec3 ext = cbox.size();
        int axis = 0;
        if (ext.y > ext.x && ext.y >= ext.z) axis = 1;
        else if (ext.z > ext.x && ext.z >= ext.y) axis = 2;

        Index mid = begin + count / 2;
        if (ext[axis] > Real(1e-20)) {
            std::nth_element(order.begin() + begin, order.begin() + mid, order.begin() + end,
                             ByCentroidAxis{centroids, axis});
        }

        Index node = static_cast<Index>(buf.bounds.size() / 2);
        buf.bounds.resize(size_t(node + 1) * 2);
        buf.children.resize(size_t(node + 1) * 2, kInvalidIndex);

        AABB lb, rb;
        Index lc = buildRange(begin, mid, lb, buf);
        Index rc = buildRange(mid, end, rb, buf);
        buf.bounds[size_t(node) * 2] = lb;
        buf.bounds[size_t(node) * 2 + 1] = rb;
        buf.children[size_t(node) * 2] = lc;
        buf.children[size_t(node) * 2 + 1] = rc;
        return node;
    }
};

}  // namespace

void MeshQuery::build(const Mesh& mesh, uint32_t leafSize, uint32_t threads) {
    bounds_.clear();
    children_.clear();
    starts_.clear();
    counts_.clear();
    triangles_.clear();
    a_.clear();
    b_.clear();
    c_.clear();

    const Index tCount = mesh.triangleCount();
    if (tCount == 0) return;
    if (leafSize < 1) leafSize = 1;

    a_.resize(tCount);
    b_.resize(tCount);
    c_.resize(tCount);
    std::vector<AABB> triBoxes(tCount);
    std::vector<Vec3> centroids(tCount);
    triangles_.resize(tCount);
    std::iota(triangles_.begin(), triangles_.end(), Index{0});

    for (Index t = 0; t < tCount; ++t) {
        Index i0 = mesh.indices[t * 3];
        Index i1 = mesh.indices[t * 3 + 1];
        Index i2 = mesh.indices[t * 3 + 2];
        Vec3 p0 = i0 < mesh.positions.size() ? mesh.positions[i0] : Vec3::zero();
        Vec3 p1 = i1 < mesh.positions.size() ? mesh.positions[i1] : Vec3::zero();
        Vec3 p2 = i2 < mesh.positions.size() ? mesh.positions[i2] : Vec3::zero();
        a_[t] = p0;
        b_[t] = p1;
        c_[t] = p2;
        AABB tb;
        tb.expand(p0);
        tb.expand(p1);
        tb.expand(p2);
        triBoxes[t] = tb;
        centroids[t] = (p0 + p1 + p2) * Real(1.0 / 3.0);
    }

    if (tCount <= leafSize) {
        starts_.push_back(0);
        counts_.push_back(tCount);
        return;
    }

    BuildCtx ctx{triBoxes, centroids, triangles_, leafSize};
    const uint32_t hw = threads > 0 ? threads : platform::hardwareThreads();

    // Parallel top-down build for medium/large meshes: partition sequentially into ~2*hw independent
    // subtrees, build each subtree into its own buffer in parallel, then concatenate and rebase.
    if (tCount >= 8192 && hw > 1) {
        struct Task {
            Index parentNode;
            int childSlot;
            Index begin, end;
        };
        const uint32_t targetTasks = std::min<uint32_t>(hw * 2, 32);
        std::vector<Task> frontier;
        std::vector<Task> leaves;

        // Create root split first.
        AABB rootCBox;
        for (Index t = 0; t < tCount; ++t) rootCBox.expand(centroids[t]);
        Vec3 ext = rootCBox.size();
        int axis = (ext.y > ext.x && ext.y >= ext.z) ? 1 : ((ext.z > ext.x && ext.z >= ext.y) ? 2 : 0);
        Index mid = tCount / 2;
        if (ext[axis] > Real(1e-20)) {
            std::nth_element(triangles_.begin(), triangles_.begin() + mid, triangles_.end(),
                             ByCentroidAxis{centroids, axis});
        }
        bounds_.resize(2);
        children_.resize(2, kInvalidIndex);
        frontier.push_back({0, 0, 0, mid});
        frontier.push_back({0, 1, mid, tCount});

        while (frontier.size() + leaves.size() < targetTasks && !frontier.empty()) {
            std::vector<Task> next;
            for (const Task& tk : frontier) {
                Index cnt = tk.end - tk.begin;
                if (cnt <= leafSize * 8 || frontier.size() + leaves.size() + next.size() >= targetTasks) {
                    leaves.push_back(tk);
                    continue;
                }
                AABB cb;
                for (Index i = tk.begin; i < tk.end; ++i) cb.expand(centroids[triangles_[i]]);
                Vec3 e = cb.size();
                int ax = (e.y > e.x && e.y >= e.z) ? 1 : ((e.z > e.x && e.z >= e.y) ? 2 : 0);
                Index m = tk.begin + cnt / 2;
                if (e[ax] > Real(1e-20)) {
                    std::nth_element(triangles_.begin() + tk.begin, triangles_.begin() + m,
                                     triangles_.begin() + tk.end, ByCentroidAxis{centroids, ax});
                }
                Index node = static_cast<Index>(bounds_.size() / 2);
                bounds_.resize(size_t(node + 1) * 2);
                children_.resize(size_t(node + 1) * 2, kInvalidIndex);
                children_[size_t(tk.parentNode) * 2 + tk.childSlot] = node;
                next.push_back({node, 0, tk.begin, m});
                next.push_back({node, 1, m, tk.end});
            }
            frontier = std::move(next);
        }
        for (const Task& tk : frontier) leaves.push_back(tk);

        std::vector<SubtreeBuf> bufs(leaves.size());
        std::vector<AABB> subBoxes(leaves.size());
        std::vector<Index> subRoots(leaves.size());

        platform::ThreadPool pool(hw);
        pool.parallelRegions(static_cast<uint32_t>(leaves.size()), [&](uint32_t idx) {
            const Task& tk = leaves[idx];
            subRoots[idx] = ctx.buildRange(tk.begin, tk.end, subBoxes[idx], bufs[idx]);
        });

        for (size_t idx = 0; idx < leaves.size(); ++idx) {
            const Index nodeBase = static_cast<Index>(bounds_.size() / 2);
            const Index leafBase = static_cast<Index>(starts_.size());
            const SubtreeBuf& sb = bufs[idx];

            bounds_.insert(bounds_.end(), sb.bounds.begin(), sb.bounds.end());
            children_.reserve(children_.size() + sb.children.size());
            for (Index ch : sb.children) {
                if (ch == kInvalidIndex) children_.push_back(kInvalidIndex);
                else if (ch & kLeafBit) children_.push_back(kLeafBit | ((ch & ~kLeafBit) + leafBase));
                else children_.push_back(ch + nodeBase);
            }
            starts_.insert(starts_.end(), sb.starts.begin(), sb.starts.end());
            counts_.insert(counts_.end(), sb.counts.begin(), sb.counts.end());

            Index r = subRoots[idx];
            if (r & kLeafBit) r = kLeafBit | ((r & ~kLeafBit) + leafBase);
            else r = r + nodeBase;
            const Task& tk = leaves[idx];
            bounds_[size_t(tk.parentNode) * 2 + tk.childSlot] = subBoxes[idx];
            children_[size_t(tk.parentNode) * 2 + tk.childSlot] = r;
        }

        // Propagate upper-tree boxes bottom-up (upper nodes were allocated in parent-before-child order).
        const Index upperNodes = static_cast<Index>(leaves.size() > 0 ? 0 : 0);
        (void)upperNodes;
        // Recompute boxes for all interior nodes from back to front (guaranteed children > parent in upper tree).
        for (size_t n = bounds_.size() / 2; n-- > 0;) {
            for (int c = 0; c < 2; ++c) {
                Index ch = children_[n * 2 + c];
                if (ch != kInvalidIndex && !(ch & kLeafBit)) {
                    AABB merged;
                    merged.expand(bounds_[size_t(ch) * 2]);
                    merged.expand(bounds_[size_t(ch) * 2 + 1]);
                    bounds_[n * 2 + c] = merged;
                }
            }
        }
        return;
    }

    SubtreeBuf buf;
    AABB rootBox;
    Index root = ctx.buildRange(0, tCount, rootBox, buf);
    (void)root;
    bounds_ = std::move(buf.bounds);
    children_ = std::move(buf.children);
    starts_ = std::move(buf.starts);
    counts_ = std::move(buf.counts);
}

std::vector<Index> MeshQuery::leafLayout() const {
    std::vector<Index> out;
    if (triangles_.empty()) return out;
    out.reserve(triangles_.size() + triangles_.size() / 4);

    auto appendLeaf = [&](Index leaf) {
        const Index start = starts_[leaf];
        std::vector<Index> run(triangles_.begin() + start, triangles_.begin() + start + counts_[leaf]);
        std::sort(run.begin(), run.end());
        out.push_back(Index(run.size()));
        out.insert(out.end(), run.begin(), run.end());
    };

    if (bounds_.empty()) {
        appendLeaf(0);
        return out;
    }
    // Node numbers differ between the sequential and the parallel construction, so walk the links.
    std::vector<Index> stack{0};
    while (!stack.empty()) {
        const Index ch = stack.back();
        stack.pop_back();
        if (ch & kLeafBit) {
            appendLeaf(ch & ~kLeafBit);
            continue;
        }
        for (int c = 1; c >= 0; --c) {  // child 0 ends up on top, so it is visited first
            const Index grandchild = children_[size_t(ch) * 2 + c];
            if (grandchild != kInvalidIndex) stack.push_back(grandchild);
        }
    }
    return out;
}

Real MeshQuery::closestPoint(Vec3 p, Index& triangle, Real& u, Real& v, Real maxDistance, const Vec3* facing) const {
    triangle = kInvalidIndex;
    u = Real(0);
    v = Real(0);
    if (empty()) return maxDistance;

    Real bestDistSq = std::isfinite(maxDistance) ? maxDistance * maxDistance
                                                 : std::numeric_limits<Real>::infinity();

    auto testLeaf = [&](Index leaf) {
        const Index start = starts_[leaf];
        const Index count = counts_[leaf];
        for (Index i = 0; i < count; ++i) {
            const Index t = triangles_[start + i];
            if (facing && !(dot(cross(b_[t] - a_[t], c_[t] - a_[t]), *facing) > Real(0))) continue;
            Real wa, ub, vc;
            Real d2 = closestPointOnTriangle(p, a_[t], b_[t], c_[t], wa, ub, vc);
            // Exact ties go to the lowest triangle index, not to whichever leaf the traversal met first.
            if (d2 < bestDistSq || (d2 == bestDistSq && t < triangle)) {
                bestDistSq = d2;
                triangle = t;
                u = ub;
                v = vc;
            }
        }
    };

    if (bounds_.empty()) {
        testLeaf(0);
        return triangle != kInvalidIndex ? std::sqrt(bestDistSq) : maxDistance;
    }

    struct StackItem {
        Index node;
        Real distSq;
    };
    StackItem stack[128];
    int sp = 0;
    stack[sp++] = {0, Real(0)};

    while (sp > 0) {
        StackItem cur = stack[--sp];
        if (cur.distSq >= bestDistSq) continue;
        if (cur.node & kLeafBit) {
            testLeaf(cur.node & ~kLeafBit);
            continue;
        }

        const Index n = cur.node;
        const Real d0 = boxDistanceSq(p, bounds_[size_t(n) * 2]);
        const Real d1 = boxDistanceSq(p, bounds_[size_t(n) * 2 + 1]);
        const Index c0 = children_[size_t(n) * 2];
        const Index c1 = children_[size_t(n) * 2 + 1];

        // Visit nearer child first (push farther child first onto LIFO stack).
        if (d0 <= d1) {
            if (c1 != kInvalidIndex && d1 < bestDistSq && sp < 128) stack[sp++] = {c1, d1};
            if (c0 != kInvalidIndex && d0 < bestDistSq && sp < 128) stack[sp++] = {c0, d0};
        } else {
            if (c0 != kInvalidIndex && d0 < bestDistSq && sp < 128) stack[sp++] = {c0, d0};
            if (c1 != kInvalidIndex && d1 < bestDistSq && sp < 128) stack[sp++] = {c1, d1};
        }
    }

    return triangle != kInvalidIndex ? std::sqrt(bestDistSq) : maxDistance;
}

bool MeshQuery::raycast(Vec3 origin, Vec3 dir, SurfaceHit& hit, bool cullBackfaces) const {
    if (empty()) return false;
    Real bestT = std::isfinite(hit.t) ? hit.t : std::numeric_limits<Real>::infinity();
    Index bestTri = kInvalidIndex;  // lowest index among exactly tied hits, as in closestPoint
    bool found = false;

    auto testLeaf = [&](Index leaf) {
        const Index start = starts_[leaf];
        const Index count = counts_[leaf];
        for (Index i = 0; i < count; ++i) {
            const Index t = triangles_[start + i];
            Real rt, ru, rv;
            if (intersectRayTriangle(origin, dir, a_[t], b_[t], c_[t], rt, ru, rv, cullBackfaces) &&
                (rt < bestT || (rt == bestT && t < bestTri))) {
                bestT = rt;
                bestTri = t;
                hit.t = rt;
                hit.triangle = t;
                hit.u = ru;
                hit.v = rv;
                found = true;
            }
        }
    };

    if (bounds_.empty()) {
        testLeaf(0);
        return found;
    }

    const Vec3 invDir = inverseDirection(dir);

    struct StackItem {
        Index node;
        Real tNear;
    };
    StackItem stack[128];
    int sp = 0;
    stack[sp++] = {0, Real(0)};

    while (sp > 0) {
        StackItem cur = stack[--sp];
        if (cur.tNear >= bestT) continue;
        if (cur.node & kLeafBit) {
            testLeaf(cur.node & ~kLeafBit);
            continue;
        }
        const Index n = cur.node;
        Real t0 = 0, t1 = 0;
        const Index c0 = children_[size_t(n) * 2];
        const Index c1 = children_[size_t(n) * 2 + 1];
        bool h0 = (c0 != kInvalidIndex) && intersectRayBox(origin, invDir, bounds_[size_t(n) * 2], bestT, t0);
        bool h1 = (c1 != kInvalidIndex) && intersectRayBox(origin, invDir, bounds_[size_t(n) * 2 + 1], bestT, t1);

        if (h0 && h1) {
            if (t0 <= t1) {
                if (sp < 128) stack[sp++] = {c1, t1};
                if (sp < 128) stack[sp++] = {c0, t0};
            } else {
                if (sp < 128) stack[sp++] = {c0, t0};
                if (sp < 128) stack[sp++] = {c1, t1};
            }
        } else if (h0) {
            if (sp < 128) stack[sp++] = {c0, t0};
        } else if (h1) {
            if (sp < 128) stack[sp++] = {c1, t1};
        }
    }
    return found;
}

bool MeshQuery::triangleOverlapsBox(Vec3 a, Vec3 b, Vec3 c, const AABB& box) {
    // Akenine-Möller (2001) 13-axis separating axis test.
    const Vec3 center = box.center();
    const Vec3 half = box.size() * Real(0.5);
    const Vec3 v0 = a - center;
    const Vec3 v1 = b - center;
    const Vec3 v2 = c - center;

    // 1. Box face normals (3 axes).
    for (int ax = 0; ax < 3; ++ax) {
        Real mn = std::min({v0[ax], v1[ax], v2[ax]});
        Real mx = std::max({v0[ax], v1[ax], v2[ax]});
        if (mn > half[ax] || mx < -half[ax]) return false;
    }

    // 2. Triangle edges and plane normal.
    const Vec3 e0 = v1 - v0;
    const Vec3 e1 = v2 - v1;
    const Vec3 e2 = v0 - v2;
    const Vec3 n = cross(e0, e1);
    {
        Real r = half.x * std::fabs(n.x) + half.y * std::fabs(n.y) + half.z * std::fabs(n.z);
        Real d = dot(n, v0);
        if (std::fabs(d) > r) return false;
    }

    // 3. Nine cross products of triangle edges with coordinate axes.
    auto testAxis = [&](Vec3 axis) -> bool {
        Real p0 = dot(v0, axis);
        Real p1 = dot(v1, axis);
        Real p2 = dot(v2, axis);
        Real mn = std::min({p0, p1, p2});
        Real mx = std::max({p0, p1, p2});
        Real r = half.x * std::fabs(axis.x) + half.y * std::fabs(axis.y) + half.z * std::fabs(axis.z);
        return !(mn > r || mx < -r);
    };

    const Vec3 edges[3] = {e0, e1, e2};
    for (const Vec3& e : edges) {
        if (!testAxis({0, -e.z, e.y})) return false;
        if (!testAxis({e.z, 0, -e.x})) return false;
        if (!testAxis({-e.y, e.x, 0})) return false;
    }
    return true;
}

namespace {

// Four numbers at once. GCC and Clang make single instructions of the first form, on ARM and x86 alike, and do not find
// them by themselves. The second does the same one by one.
#if defined(__GNUC__)
typedef Real Four __attribute__((vector_size(16)));
inline Four lower(Four a, Four b) { return b < a ? b : a; }
inline Four higher(Four a, Four b) { return a < b ? b : a; }
#else
struct Four { Real v[4]; };
template <class Fn>
inline Four each(Fn fn) { return {{fn(0), fn(1), fn(2), fn(3)}}; }
inline Four operator-(Four a, Four b) { return each([&](int k) { return a.v[k] - b.v[k]; }); }
inline Four operator*(Four a, Four b) { return each([&](int k) { return a.v[k] * b.v[k]; }); }
inline Four lower(Four a, Four b) { return each([&](int k) { return b.v[k] < a.v[k] ? b.v[k] : a.v[k]; }); }
inline Four higher(Four a, Four b) { return each([&](int k) { return a.v[k] < b.v[k] ? b.v[k] : a.v[k]; }); }
#endif
inline Four load(const Real (&from)[4]) {
    Four f;
    std::memcpy(&f, from, sizeof f);
    return f;
}
inline Four all(Real x) { return load({x, x, x, x}); }

}  // namespace

// Takes every other level out of the binary tree: the children of a node are its grandchildren there, and leaves that come
// sooner.
OcclusionQuery::OcclusionQuery(const MeshQuery& query) : query_(query) {
    if (query.empty()) return;
    std::vector<Index> from{0};  // the node of the binary tree that each one here is made from
    from.reserve(query.bounds_.size() / 3 + 1);
    nodes_.reserve(query.bounds_.size() / 3 + 1);
    for (size_t at = 0; at < from.size(); ++at) {
        Node node{};
        std::fill_n(node.child, 4, kInvalidIndex);
        size_t n = 0;
        auto take = [&](const AABB& box, Index child) {
            for (int axis = 0; axis < 3; ++axis) {
                node.mn[axis][n] = box.mn[axis];
                node.mx[axis][n] = box.mx[axis];
            }
            node.child[n++] = child;
        };
        if (query.bounds_.empty()) {  // a single leaf
            constexpr Real everywhere = std::numeric_limits<Real>::infinity();
            AABB box;
            box.mn = Vec3(-everywhere);
            box.mx = Vec3(everywhere);
            take(box, kLeafBit);
        } else {
            for (size_t slot : {size_t(from[at]) * 2, size_t(from[at]) * 2 + 1}) {
                const Index child = query.children_[slot];
                if (child == kInvalidIndex) continue;
                if (child & kLeafBit) {
                    take(query.bounds_[slot], child);
                    continue;
                }
                for (size_t below : {size_t(child) * 2, size_t(child) * 2 + 1}) {
                    if (query.children_[below] != kInvalidIndex) take(query.bounds_[below], query.children_[below]);
                }
            }
        }
        for (size_t k = 0; k < n; ++k) {
            if (node.child[k] & kLeafBit) continue;
            from.push_back(node.child[k]);
            node.child[k] = Index(from.size() - 1);
        }
        nodes_.push_back(node);
    }
}

bool OcclusionQuery::occluded(Vec3 origin, Vec3 dir, Real maxT, bool fromBehind) const {
    if (nodes_.empty()) return false;
    const Vec3 inverse = inverseDirection(dir);
    const Four most = all(maxT * kBoxRounding);  // a box is not to be lost when the ray ends at what it contains
    Index stack[128];  // three more for each of at most 16 levels
    int sp = 0;
    stack[sp++] = 0;
    while (sp > 0) {
        const Index at = stack[--sp];
        if (at & kLeafBit) {
            const Index start = query_.starts_[at & ~kLeafBit], count = query_.counts_[at & ~kLeafBit];
            for (Index i = start; i < start + count; ++i) {
                const Index t = query_.triangles_[i];
                const Vec3 a = query_.a_[t], b = query_.b_[t], c = query_.c_[t];
                Real rt, ru, rv;
                if (intersectRayTriangle(origin, dir, a, b, c, rt, ru, rv) && rt <= maxT && (!fromBehind || dot(cross(b - a, c - a), dir) > Real(0))) return true;
            }
            continue;
        }
        // The same test as for one box in intersectRayBox.
        const Node& node = nodes_[at];
        Four enter = all(0), leave = most;
        for (int axis = 0; axis < 3; ++axis) {
            const Four o = all(origin[axis]), d = all(inverse[axis]);
            const Four t0 = (load(node.mn[axis]) - o) * d, t1 = (load(node.mx[axis]) - o) * d;
            enter = higher(enter, lower(t0, t1));
            leave = lower(leave, higher(t1, t0) * all(kBoxRounding));
        }
        Real in[4], out[4];
        std::memcpy(in, &enter, sizeof in);
        std::memcpy(out, &leave, sizeof out);
        for (size_t k = 0; k < 4 && node.child[k] != kInvalidIndex; ++k) {
            if (in[k] <= out[k]) stack[sp++] = node.child[k];
        }
    }
    return false;
}

Real sampledHausdorff(const Mesh& from, const MeshQuery& to, Real maxDistance) {
    if (from.empty() || to.empty()) return Real(0);
    const Index tCount = from.triangleCount();
    const uint32_t threads = platform::hardwareThreads();
    if (tCount < 1024 || threads <= 1) {
        Real worst = Real(0);
        for (Index t = 0; t < tCount; ++t) {
            const Vec3& p0 = from.positions[from.indices[t * 3]];
            const Vec3& p1 = from.positions[from.indices[t * 3 + 1]];
            const Vec3& p2 = from.positions[from.indices[t * 3 + 2]];
            const Vec3 c = (p0 + p1 + p2) * Real(1.0 / 3.0);
            worst = std::max(worst, to.distanceToPoint(p0, maxDistance));
            worst = std::max(worst, to.distanceToPoint(p1, maxDistance));
            worst = std::max(worst, to.distanceToPoint(p2, maxDistance));
            worst = std::max(worst, to.distanceToPoint(c, maxDistance));
        }
        return worst;
    }

    platform::ThreadPool pool(threads);
    std::vector<Real> locals(pool.threadCount(), Real(0));
    pool.parallelFor(tCount, 256, [&](uint64_t begin, uint64_t end) {
        Real localMax = Real(0);
        for (uint64_t t = begin; t < end; ++t) {
            const Vec3& p0 = from.positions[from.indices[t * 3]];
            const Vec3& p1 = from.positions[from.indices[t * 3 + 1]];
            const Vec3& p2 = from.positions[from.indices[t * 3 + 2]];
            const Vec3 c = (p0 + p1 + p2) * Real(1.0 / 3.0);
            localMax = std::max(localMax, to.distanceToPoint(p0, maxDistance));
            localMax = std::max(localMax, to.distanceToPoint(p1, maxDistance));
            localMax = std::max(localMax, to.distanceToPoint(p2, maxDistance));
            localMax = std::max(localMax, to.distanceToPoint(c, maxDistance));
        }
        uint32_t w = pool.workerIndex();
        if (w < locals.size()) locals[w] = std::max(locals[w], localMax);
    });
    Real worst = Real(0);
    for (Real r : locals) worst = std::max(worst, r);
    return worst;
}

}  // namespace optima
