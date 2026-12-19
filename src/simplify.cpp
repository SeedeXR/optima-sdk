// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/simplify.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <utility>

#include "cards.h"
#include "flat_map.h"
#include "optima/platform.h"
#include "optima/report.h"
#include "optima/spatial.h"

namespace optima {

uint64_t priorityKeyOf(double value) {
    if (std::isnan(value)) return std::numeric_limits<uint64_t>::max();
    if (value == 0.0) value = 0.0;  // canonicalise -0.0 to +0.0
    uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(uint64_t));
    if (bits & (1ULL << 63)) {
        return ~bits;
    }
    return bits ^ (1ULL << 63);
}

Real SimplifySettings::deviationLimit(const Mesh& mesh) const {
    Real limA = (useMaxDeviation && maxDeviation > Real(0)) ? maxDeviation : Real(0);
    Real limB = Real(0);
    if (useOnScreenSize && onScreenSize > 0) {
        Real diag = mesh.bounds().diagonal();
        if (diag > Real(0)) limB = diag / Real(onScreenSize);
    }
    if (limA > Real(0) && limB > Real(0)) {
        return stopCondition == StopCondition::Any ? std::min(limA, limB) : std::max(limA, limB);
    }
    return std::max(limA, limB);
}

uint32_t SimplifySettings::triangleTarget(const Mesh& mesh) const {
    const uint32_t total = mesh.triangleCount();
    uint32_t tA = 0;
    bool hasA = false;
    if (useTriangleRatio) {
        Real r = std::clamp(triangleRatio, Real(0), Real(1));
        tA = static_cast<uint32_t>(std::lround(double(total) * double(r)));
        hasA = true;
    }
    uint32_t tB = 0;
    bool hasB = false;
    if (useTriangleCount) {
        tB = triangleCount;
        hasB = true;
    }
    if (hasA && hasB) {
        return stopCondition == StopCondition::Any ? std::max(tA, tB) : std::min(tA, tB);
    }
    return hasA ? tA : (hasB ? tB : 0);
}

namespace {

inline uint64_t edgeKey(Index a, Index b) {
    if (a > b) std::swap(a, b);
    return (uint64_t(a) << 32) | uint64_t(b);
}

struct TriRec {
    Index v[3];
    Index mat = 0;
    Vec3 normal;
    bool alive = true;
};

struct EdgeRec {
    Index u = kInvalidIndex;
    Index v = kInvalidIndex;
    Vec3 targetPos;
    double cost = 0.0;
    bool alive = false;
    bool keepSecond = false;  // when true, collapse u -> v instead of v -> u
    bool unpairs = false;     // collapses alone: its vertices lose their mirrored partners
};

/// The quadric seen in the mirror x[axis] = offset: its error at p is that of `q` at the mirrored p.
Quadric mirrored(const Quadric& q, int axis, double offset) {
    const double s = 2 * offset;
    Quadric m = q;
    double* diagonal[3] = {&m.a00, &m.a11, &m.a22};
    double* linear[3] = {&m.b0, &m.b1, &m.b2};
    double* mixed[3] = {&m.a12, &m.a02, &m.a01};  // the one without the axis of its index
    const int j = (axis + 1) % 3, k = (axis + 2) % 3;
    m.c += s * (s * *diagonal[axis] + 2 * *linear[axis]);
    *linear[axis] = -(*linear[axis] + s * *diagonal[axis]);
    *linear[j] += s * *mixed[k];
    *linear[k] += s * *mixed[j];
    *mixed[j] = -*mixed[j];
    *mixed[k] = -*mixed[k];
    return m;
}

/// Finds the axis-aligned plane about which most vertices have a partner.
class MirrorFinder {
public:
    MirrorFinder(const Mesh& mesh, Real tolerance)
        : pos_(mesh.positions), around_(pos_.size()), tolerance_(tolerance), perCell_(1.0 / double(std::max(tolerance, Real(1e-9)))) {
        for (size_t c = 0; c < mesh.indices.size(); ++c) {
            const size_t t = c / 3 * 3;
            const Index v = mesh.indices[c], x = mesh.indices[t + (c + 1) % 3], y = mesh.indices[t + (c + 2) % 3];
            if (std::max({v, x, y}) >= pos_.size()) continue;
            const Vec3 a = normalize(pos_[x] - pos_[v]), b = normalize(pos_[y] - pos_[v]);
            const Real sum = length(a + b);
            if (sum > Real(1e-6)) around_[v] = around_[v] + (a + b) * (length(a - b) / sum);
        }
        grid_.reserve(pos_.size());
        for (Index i = 0; i < pos_.size(); ++i) grid_[cellOf(pos_[i])].push_back(i);
    }

    /// How many of every `stride`-th vertex have another at their mirrored position. Vertices on the plane
    /// are their own partners; they only count `withOwn`, or a flat panel would be its own best mirror.
    size_t count(int axis, Real offset, size_t stride, std::vector<Index>* partner = nullptr, bool withOwn = false) const {
        if (partner) partner->assign(pos_.size(), kInvalidIndex);
        size_t matched = 0;
        for (size_t i = 0; i < pos_.size(); i += stride) {
            Vec3 m = pos_[i];
            m[axis] = Real(2) * offset - m[axis];
            const Cell c = cellOf(m);
            // The nearest one. Along a seam, several lie at one place: then the one with its surface on the mirrored
            // side. A hundredth of the tolerance in place outweighs any difference in side.
            Vec3 side = around_[i];
            side[axis] = -side[axis];
            Index best = kInvalidIndex;
            Real nearest = std::numeric_limits<Real>::infinity();
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const auto it = grid_.find(Cell{c.x + dx, c.y + dy, c.z + dz});
                        if (it == grid_.end()) continue;
                        for (Index j : it->second) {
                            const Vec3 d = pos_[j] - m, e = around_[j] - side;
                            const Real score = Real(1000) * length(d) / tolerance_ + dot(e, e);
                            if (dot(d, d) > tolerance_ * tolerance_ || score >= nearest) continue;
                            nearest = score;
                            best = j;
                        }
                    }
                }
            }
            if (best == kInvalidIndex) continue;
            if (withOwn || std::fabs(m[axis] - pos_[i][axis]) > tolerance_) ++matched;
            if (partner) (*partner)[i] = best;
        }
        return matched;
    }

    /// The centre of the bounding box is right for a symmetric model, but one part on one side moves it. So
    /// the vertices vote as well, and all candidates are counted. The centre wins a draw.
    size_t find(Vec3 centre, int& axis, Real& offset, std::vector<Index>& partner) const {
        struct Plane {
            int axis;
            Real offset;
            size_t matched;
        };
        std::vector<Plane> planes;
        const size_t stride = std::max<size_t>(1, pos_.size() / 4096);
        for (int a = 0; a < 3; ++a) {
            planes.push_back({a, centre[a], count(a, centre[a], stride)});
            if (planes.back().matched > 0 && count(a, centre[a], stride, nullptr, true) * stride >= pos_.size() &&
                count(a, centre[a], 1, &partner, true) == pos_.size() && mutual(partner) == pos_.size()) {
                axis = a;
                offset = centre[a];
                return pos_.size();
            }
        }
        for (int a = 0; a < 3; ++a) {
            for (Real o : votes(a)) planes.push_back({a, o, count(a, o, stride)});
        }
        std::stable_sort(planes.begin(), planes.end(), [](const Plane& x, const Plane& y) { return x.matched > y.matched; });
        planes.resize(std::min<size_t>(planes.size(), 4));
        // On a regular grid the planes next to the right one match nearly as many: these are counted in full.
        size_t most = 0;
        std::vector<Index> candidate;
        for (const Plane& p : planes) {
            if (count(p.axis, p.offset, 1, &candidate) < pos_.size() / 2) continue;
            const size_t matched = mutual(candidate);  // a seam on one side has two vertices for one on the other
            if (matched <= most) continue;
            most = matched;
            axis = p.axis;
            offset = p.offset;
            partner.swap(candidate);
        }
        return most;
    }

private:
    static size_t mutual(const std::vector<Index>& partner) {
        size_t n = 0;
        for (Index i = 0; i < partner.size(); ++i) n += partner[i] != kInvalidIndex && partner[partner[i]] == i;
        return n;
    }
    struct Cell {
        int64_t x, y, z;
        bool operator==(const Cell& o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct CellHash {
        size_t operator()(const Cell& k) const noexcept {
            return static_cast<size_t>(uint64_t(k.x) * 73856093ULL ^ uint64_t(k.y) * 19349663ULL ^ uint64_t(k.z) * 83492791ULL);
        }
    };
    const std::vector<Vec3>& pos_;
    // On which side of each vertex the surface lies: all directions in its triangles, added up. The same for any
    // way to divide a flat polygon into triangles; about zero except at borders, seams and tips.
    std::vector<Vec3> around_;
    Real tolerance_;
    double perCell_;
    std::unordered_map<Cell, std::vector<Index>, CellHash> grid_;  // looked up, never iterated

    Cell cellOf(Vec3 p) const {
        return {int64_t(std::floor(p.x * perCell_)), int64_t(std::floor(p.y * perCell_)), int64_t(std::floor(p.z * perCell_))};
    }

    /// The offsets with the most votes: two vertices that differ only along the axis vote for the middle
    /// between them, and each vertex for its own place.
    std::vector<Real> votes(int axis) const {
        constexpr size_t kGroup = 32, kVertices = 65536, kOffsets = 4;
        struct Line {
            int64_t a, b;
            Index vertex;
        };
        const int j = (axis + 1) % 3, k = (axis + 2) % 3;
        std::vector<Line> lines;
        const size_t share = pos_.size() / kVertices + 1;  // of a large model, some lines vote, each as a whole
        for (Index i = 0; i < pos_.size(); ++i) {  // wider cells than above: few partners fall into two
            const Line l{int64_t(std::floor(pos_[i][j] * perCell_ / 16)), int64_t(std::floor(pos_[i][k] * perCell_ / 16)), i};
            if ((CellHash{}({l.a, l.b, 0}) * 0x9E3779B97F4A7C15ULL >> 32) % share == 0) lines.push_back(l);
        }
        std::sort(lines.begin(), lines.end(), [](const Line& x, const Line& y) {
            return x.a != y.a ? x.a < y.a : (x.b != y.b ? x.b < y.b : x.vertex < y.vertex);
        });
        std::vector<Real> middle;
        for (size_t i = 0, n = 0; i < lines.size(); i += n) {
            for (n = 1; i + n < lines.size() && lines[i + n].a == lines[i].a && lines[i + n].b == lines[i].b;) ++n;
            if (n > kGroup) {  // of a long line, both ends: the first ones alone may lie on one side of the plane
                std::sort(lines.begin() + i, lines.begin() + i + n, [&](const Line& x, const Line& y) {
                    const Real px = pos_[x.vertex][axis], py = pos_[y.vertex][axis];
                    return px != py ? px < py : x.vertex < y.vertex;
                });
                std::copy(lines.begin() + i + n - kGroup / 2, lines.begin() + i + n, lines.begin() + i + kGroup / 2);
            }
            for (size_t x = i; x < i + std::min(n, kGroup); ++x) {
                for (size_t y = i; y <= x; ++y) middle.push_back((pos_[lines[x].vertex][axis] + pos_[lines[y].vertex][axis]) * Real(0.5));
            }
        }
        std::sort(middle.begin(), middle.end());

        std::vector<std::pair<size_t, Real>> best;  // votes within the tolerance, and their median
        for (size_t i = 0, n = 0; i < middle.size(); i += n) {
            for (n = 1; i + n < middle.size() && middle[i + n] - middle[i] <= tolerance_;) ++n;
            best.push_back({n, middle[i + n / 2]});
        }
        std::stable_sort(best.begin(), best.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
        std::vector<Real> offsets;
        for (size_t i = 0; i < std::min(best.size(), kOffsets); ++i) offsets.push_back(best[i].second);
        return offsets;
    }
};

/// Whether an attribute runs on from one corner to another, rounding aside.
bool sameValue(const Real* a, const Real* b, uint32_t dim) {
    for (uint32_t j = 0; j < dim; ++j) {
        if (std::fabs(a[j] - b[j]) > Real(1e-5) * (Real(1) + std::fabs(a[j]))) return false;
    }
    return true;
}

struct TriKey {
    Index a, b, c;
    bool operator==(const TriKey& o) const { return a == o.a && b == o.b && c == o.c; }
};

inline uint64_t mixed(uint64_t h) {  // neighbours in the mesh have similar keys: spread all bits
    h = (h ^ (h >> 32)) * 0x9E3779B97F4A7C15ULL;
    return h ^ (h >> 29);
}
struct KeyHash {
    uint64_t operator()(uint64_t edge) const { return mixed(edge); }
    uint64_t operator()(const TriKey& k) const { return mixed(((uint64_t(k.a) << 32) | k.b) ^ (uint64_t(k.c) * 0xC2B2AE3D27D4EB4FULL)); }
};

inline TriKey makeTriKey(Index a, Index b, Index c) {
    if (a > b) std::swap(a, b);
    if (b > c) std::swap(b, c);
    if (a > b) std::swap(a, b);
    return {a, b, c};
}

}  // namespace

static SimplifyResult simplifyWhole(const Mesh& input, Mesh& output, const SimplifySettings& settings,
                                    const VertexInfluence* influence) {
    const double t0 = platform::nowSeconds();
    SimplifyResult res{};
    res.verticesBefore = input.vertexCount();
    res.trianglesBefore = input.triangleCount();

    output.clear();
    if (input.empty()) {
        res.seconds = platform::nowSeconds() - t0;
        return res;
    }

    const Index vCount = input.vertexCount();
    const Index tCount = input.triangleCount();
    const Real diag = std::max(input.bounds().diagonal(), Real(1e-12));
    Real devLimit = settings.deviationLimit(input);
    if (!std::isfinite(devLimit)) devLimit = Real(0);  // an infinite limit is none
    const double freeDistance2 = 1e-12 * double(diag) * double(diag);
    const uint32_t triTarget = settings.triangleTarget(input);

    // Optional BVH on original surface for exact deviation measurement.
    MeshQuery origQuery;
    if (devLimit > Real(0) && settings.deviationMode != DeviationMode::QuadricEstimate) {
        origQuery.build(input);
    }

    // Per-vertex state.
    std::vector<Vec3> pos = input.positions;
    std::vector<Quadric> quad(vCount);
    std::vector<double> areaWeightSum(vCount, 0.0);
    std::vector<uint8_t> vAlive(vCount, 1);
    std::vector<uint8_t> vLocked(vCount, 0);
    std::vector<uint8_t> startless(settings.noFolds ? tCount : 0, 0);  // with noFolds: began without a normal
    std::vector<uint8_t> vBoundary(vCount, 0);
    std::vector<double> vWeight(vCount, 1.0);
    std::vector<Index> vOrigin(vCount);
    std::vector<std::vector<Index>> vTris(vCount);
    for (Index i = 0; i < vCount; ++i) vOrigin[i] = i;

    if (influence) {
        if (settings.respectVertexLocks && influence->locks.size() == vCount) {
            vLocked = influence->locks;
        }
        if (influence->weights.size() == vCount) {
            for (Index i = 0; i < vCount; ++i) {
                vWeight[i] = std::max(1e-3, double(influence->weights[i]));
            }
        }
    }

    // Per-triangle state and mutable copy of corner attributes.
    std::vector<TriRec> tris(tCount);
    std::vector<CornerAttribute> cornerAttrs = input.corner;
    const bool hasMats = input.materials.size() == tCount;

    // Edges in the order of their first triangle and corner: numbers, the order in the queue and sums must
    // depend on the mesh alone.
    struct EdgeUse {
        uint64_t key;
        Index count, first, second;  // triangles: how many, and the first two
    };
    std::vector<EdgeUse> edgeUses;
    edgeUses.reserve(size_t(tCount) * 3 / 2 + 1);
    constexpr uint64_t kNoEdge = ~uint64_t(0);
    FlatMap<uint64_t, Index, KeyHash> edgeMap(size_t(tCount) * 3 / 2 + 1, kNoEdge);  // edge number
    FlatMap<TriKey, char, KeyHash> liveTriSet(tCount, TriKey{kInvalidIndex, kInvalidIndex, kInvalidIndex});

    uint32_t liveTris = 0;
    for (Index t = 0; t < tCount; ++t) {
        Index a = input.indices[t * 3];
        Index b = input.indices[t * 3 + 1];
        Index c = input.indices[t * 3 + 2];
        tris[t].v[0] = a;
        tris[t].v[1] = b;
        tris[t].v[2] = c;
        tris[t].mat = hasMats ? input.materials[t] : 0;
        if (a >= vCount || b >= vCount || c >= vCount || a == b || b == c || c == a) {
            tris[t].alive = false;
            continue;
        }
        Vec3 rawN = triangleNormal(pos[a], pos[b], pos[c]);
        Real len = length(rawN);
        Real area = Real(0.5) * len;
        Vec3 n = len > Real(1e-30) ? rawN / len : Vec3{0, 0, 1};
        tris[t].normal = n;
        if (settings.noFolds && !(len > Real(1e-30))) startless[t] = 1;
        tris[t].alive = true;
        ++liveTris;

        double d = double(dot(n, pos[a]));
        double w = double(std::max(settings.geometryImportance, Real(1e-4))) *
                   std::max(double(area), 1e-12 * double(diag) * double(diag));
        Quadric q = Quadric::plane(n, d, w);
        for (int k = 0; k < 3; ++k) {
            Index vi = tris[t].v[k];
            quad[vi] += q;
            areaWeightSum[vi] += w;
            vTris[vi].push_back(t);
            const uint64_t key = edgeKey(tris[t].v[k], tris[t].v[(k + 1) % 3]);
            const auto [place, inserted] = edgeMap.insert(key, Index(edgeUses.size()));
            if (inserted) edgeUses.push_back({key, 1, t, kInvalidIndex});
            else if (EdgeUse& use = edgeUses[*place]; ++use.count == 2) use.second = t;
        }
        liveTriSet.insert(makeTriKey(a, b, c), 1);
    }

    // Dense models are often shaded flat and look smooth all the same, because each step between two faces is tiny.
    // Kept as they are, these normals would show every face of the reduced model. So where normals turn by less than
    // ten degrees across an edge, the surface is one and gets their mean; real edges stay sharp.
    const int givenNormals = settings.recomputeNormals ? -1 : input.findAttribute(attr::kNormal);
    const bool keepNormals = givenNormals >= 0 && cornerAttrs[size_t(givenNormals)].dim == 3 && cornerAttrs[size_t(givenNormals)].data.size() == size_t(tCount) * 9;
    if (keepNormals) {
        CornerAttribute& normals = cornerAttrs[size_t(givenNormals)];
        auto at = [&](size_t corner) { const Real* n = &normals.data[corner * 3]; return Vec3{n[0], n[1], n[2]}; };
        Mesh computed;  // for corners that came without a usable one
        for (size_t c = 0; c < size_t(tCount) * 3; ++c) {
            Vec3 n = normalize(at(c));
            if (!(dot(n, n) > Real(0.5))) {
                if (computed.empty()) {
                    computed.positions = input.positions;
                    computed.indices = input.indices;
                    NormalSettings ns;
                    ns.hardAngleDegrees = settings.hardAngleDegrees;
                    computeNormals(computed, ns);
                }
                const Real* p = &computed.corner[0].data[c * 3];
                n = {p[0], p[1], p[2]};
            }
            std::copy_n(&n.x, 3, &normals.data[c * 3]);
        }
        std::vector<uint32_t> group(normals.data.size() / 3);
        std::iota(group.begin(), group.end(), 0u);
        auto find = [&](uint32_t x) {
            while (group[x] != x) x = group[x] = group[group[x]];
            return x;
        };
        constexpr Real kTenDegrees = Real(0.9848);
        bool steps = false;
        for (const EdgeUse& use : edgeUses) {
            if (use.count != 2) continue;
            for (Index end : {Index(use.key >> 32), Index(use.key & 0xFFFFFFFFu)}) {
                auto cornerOf = [&](Index t) { return t * 3 + (tris[t].v[0] == end ? 0u : tris[t].v[1] == end ? 1u : 2u); };
                const uint32_t a = cornerOf(use.first), b = cornerOf(use.second);
                const Real cosine = dot(at(a), at(b));
                if (cosine < kTenDegrees) continue;
                steps = steps || !sameValue(&normals.data[size_t(a) * 3], &normals.data[size_t(b) * 3], 3);
                group[find(a)] = find(b);
            }
        }
        if (steps) {
            std::vector<Vec3> sum(group.size());
            for (uint32_t c = 0; c < group.size(); ++c) {
                const Index* v = tris[c / 3].v;
                if (tris[c / 3].alive) sum[find(c)] = sum[find(c)] + at(c) * length(triangleNormal(pos[v[0]], pos[v[1]], pos[v[2]]));
            }
            for (uint32_t c = 0; c < group.size(); ++c) {
                const Vec3 n = normalize(sum[find(c)]);
                if (dot(n, at(c)) >= kTenDegrees) std::copy_n(&n.x, 3, &normals.data[size_t(c) * 3]);  // not where small steps add up, as at the tip of a cone
            }
        }
    }

    // Add preservation planes along boundaries, between materials, and where the texture or the colours start anew.
    auto isSeam = [&](const EdgeUse& use) {
        if (hasMats && tris[use.first].mat != tris[use.second].mat) return true;
        for (const CornerAttribute& attribute : cornerAttrs) {
            const Real importance = attribute.name == attr::kUv ? settings.textureImportance : attribute.name == attr::kColor ? settings.colorImportance : Real(0);
            if (!(importance > Real(0)) || attribute.data.size() < size_t(tCount) * 3 * attribute.dim) continue;
            for (Index end : {Index(use.key >> 32), Index(use.key & 0xFFFFFFFFu)}) {
                auto at = [&](Index t) { return attribute.at(t, tris[t].v[0] == end ? 0 : tris[t].v[1] == end ? 1 : 2); };
                if (!sameValue(at(use.first), at(use.second), attribute.dim)) return true;
            }
        }
        return false;
    };
    std::vector<uint8_t> vMatSeam(vCount, 0);
    for (const EdgeUse& use : edgeUses) {
        Index a = static_cast<Index>(use.key >> 32);
        Index b = static_cast<Index>(use.key & 0xFFFFFFFFu);
        Vec3 eVec = pos[b] - pos[a];
        double eLen = double(length(eVec));
        if (use.count == 1) {
            vBoundary[a] = 1;
            vBoundary[b] = 1;
            if (settings.preserveBoundary && eLen > 1e-15) {
                Vec3 wallN = normalize(cross(eVec, tris[use.first].normal));
                if (dot(wallN, wallN) > Real(0.5)) {
                    double d = double(dot(wallN, pos[a]));
                    double w = 100.0 * double(std::max(settings.geometryImportance, Real(1e-4))) * eLen * eLen;
                    Quadric bq = Quadric::plane(wallN, d, w);
                    quad[a] += bq;
                    quad[b] += bq;
                }
            }
        } else if (use.count == 2 && isSeam(use)) {
            vMatSeam[a] = 1;
            vMatSeam[b] = 1;
            if (eLen > 1e-15) {
                Vec3 wallN = normalize(cross(eVec, tris[use.first].normal));
                if (dot(wallN, wallN) > Real(0.5)) {
                    double d = double(dot(wallN, pos[a]));
                    // A border of materials shows when it moves. A texture seam has the same texture on both sides, and a
                    // model can be full of them: a light hand keeps the texture as well in place and costs no shape.
                    const bool border = hasMats && tris[use.first].mat != tris[use.second].mat;
                    double w = (border ? 10.0 : 0.1) * double(std::max(settings.geometryImportance, Real(1e-4))) * eLen * eLen;
                    Quadric sq = Quadric::plane(wallN, d, w);
                    quad[a] += sq;
                    quad[b] += sq;
                }
            }
        }
    }

    // Optional symmetry detection (vertex mirror map).
    std::vector<uint8_t> userLocks;
    std::vector<Index> mirrorVert(vCount, kInvalidIndex);
    int symAxis = -1;
    Real symOffset = Real(0), symTolerance = Real(0);
    if (settings.symmetry.keep) {
        symTolerance = std::max(settings.symmetry.tolerance, Real(1e-6)) * diag;
        const MirrorFinder finder(input, symTolerance);
        if (settings.symmetry.autoDetect || settings.symmetry.axis < 0 || settings.symmetry.axis > 2) {
            if (finder.find(input.bounds().center(), symAxis, symOffset, mirrorVert) == 0) {
                symAxis = -1;
                mirrorVert.assign(vCount, kInvalidIndex);
            }
        } else {
            symAxis = settings.symmetry.axis;
            symOffset = settings.symmetry.offset;
            finder.count(symAxis, symOffset, 1, &mirrorVert);
        }
        // Only mutual partners count. From here on a vertex and its partner live, move and go together;
        // a vertex that is its own partner lies on the mirror plane and stays there.
        const std::vector<Index> nearest = mirrorVert;
        userLocks = vLocked;
        for (Index i = 0; i < vCount; ++i) {
            const Index m = nearest[i];
            if (m == kInvalidIndex || nearest[m] != i) mirrorVert[i] = kInvalidIndex;
            else if (vLocked[i]) vLocked[m] = 1;
        }
    }
    // Where every vertex has its mirror image, a one-sided change would be the visible flaw: there, a pair is
    // only divided when the others would move the surface by about 3% of the model, which costs whole limbs.
    bool fullySymmetric = symAxis >= 0;
    for (Index i = 0; i < vCount && fullySymmetric; ++i) fullySymmetric = mirrorVert[i] != kInvalidIndex || vTris[i].empty();
    auto onPlane = [&](Index i) { return symAxis >= 0 && mirrorVert[i] == i; };
    std::vector<uint8_t> inPlane(symAxis >= 0 ? vCount : 0, 0);  // these stay in the mirror plane, also where a seam runs along it
    for (Index i = 0; i < inPlane.size(); ++i) {
        const Index m = mirrorVert[i];
        inPlane[i] = m != kInvalidIndex && (m == i || std::fabs(pos[i][symAxis] - symOffset) <= symTolerance);
    }

    // Edge registry + Lean-verified PriorityQueue with reusable edge IDs.
    std::vector<EdgeRec> edges;
    edges.reserve(edgeUses.size() + 16);
    std::vector<std::vector<Index>> vEdges(vCount);
    std::vector<Index> freeEdgeIds;

    PriorityQueue pq(static_cast<uint32_t>(edgeUses.size() + 64));

    // What a collapse does to the attributes, in the unit of the quadrics: area times distance squared. Each
    // triangle around u and v says which value it would have at the new place, and the sheet it belongs to which one
    // it gets (see moveAttributes). A texture that slips counts by how far it slips along the surface; a
    // change of normal or colour by 1 counts as a fixed share of the size of the model.
    struct Judged {
        const CornerAttribute* attribute;
        double scale;
        bool isUv;
    };
    std::vector<Judged> judged;
    for (const CornerAttribute& attribute : cornerAttrs) {
        if (attribute.dim > 4 || attribute.data.size() < size_t(tCount) * 3 * attribute.dim) continue;
        // Chosen by measuring shape, texture, normals and colours at equal triangle count: a normal turned by one
        // radian counts as 0.2% of the model, a full change of colour as 0.5%, slipped texture as a third of its way.
        const double size2 = double(diag) * double(diag);
        if (attribute.name == attr::kUv && attribute.dim >= 2) judged.push_back({&attribute, 0.1 * double(settings.textureImportance), true});
        if (attribute.name == attr::kNormal) judged.push_back({&attribute, 3e-6 * size2 * double(settings.normalImportance), false});
        if (attribute.name == attr::kColor) judged.push_back({&attribute, 3e-5 * size2 * double(settings.colorImportance), false});
    }
    std::erase_if(judged, [](const Judged& x) { return !(x.scale > 0); });
    struct Around {
        Index triangle;
        uint32_t corner;  // at `u` or `v`
        bool atU;
        double w1, w2, area;
    };
    std::vector<Around> ringTriangles;
    auto attributeDamage = [&](Index u, Index v, Vec3 target) -> double {
        if (judged.empty()) return 0;
        // Where the new place lies in the plane of each triangle, as weights of its corners.
        ringTriangles.clear();
        Index edgeTriangles[2] = {kInvalidIndex, kInvalidIndex};
        int count = 0;
        for (Index center : {u, v}) {
            for (Index t : vTris[center]) {
                const Index* c = tris[t].v;
                if (!tris[t].alive) continue;
                const Index other = center == u ? v : u;
                if (c[0] == other || c[1] == other || c[2] == other) {
                    if (center == v) continue;
                    if (count < 2) edgeTriangles[count++] = t;
                }
                const Vec3 a = pos[c[0]], e1 = pos[c[1]] - a, e2 = pos[c[2]] - a, p = target - a;
                const double d00 = dot(e1, e1), d01 = dot(e1, e2), d11 = dot(e2, e2), d20 = dot(p, e1), d21 = dot(p, e2);
                const double square = d00 * d11 - d01 * d01;  // of twice the area
                if (!(square > 1e-12 * d00 * d11)) continue;
                ringTriangles.push_back({t, c[0] == center ? 0u : c[1] == center ? 1u : 2u, center == u, std::clamp((d11 * d20 - d01 * d21) / square, -2.0, 3.0),
                                         std::clamp((d00 * d21 - d01 * d20) / square, -2.0, 3.0), 0.5 * std::sqrt(square)});
            }
        }
        const Vec3 along = pos[v] - pos[u];
        const double length2 = double(dot(along, along));
        const double way = length2 > 0 ? std::clamp(double(dot(target - pos[u], along)) / length2, 0.0, 1.0) : 0.0;
        double damage = 0;
        for (const Judged& x : judged) {
            const CornerAttribute& attribute = *x.attribute;
            const uint32_t d = attribute.dim;
            // The sheets along the edge, one or two: their values at u, at v and at the new place.
            const Real *atU[2], *atV[2];
            double value[2][4];
            for (int n = 0; n < count; ++n) {
                const Index* c = tris[edgeTriangles[n]].v;
                atU[n] = attribute.at(edgeTriangles[n], c[0] == u ? 0 : c[1] == u ? 1 : 2);
                atV[n] = attribute.at(edgeTriangles[n], c[0] == v ? 0 : c[1] == v ? 1 : 2);
                for (uint32_t j = 0; j < d; ++j) value[n][j] = double(atU[n][j]) + way * (double(atV[n][j]) - double(atU[n][j]));
            }
            for (const Around& r : ringTriangles) {
                const Real *s0 = attribute.at(r.triangle, 0), *s1 = attribute.at(r.triangle, 1), *s2 = attribute.at(r.triangle, 2);
                const Real* own = attribute.at(r.triangle, r.corner);
                const double* gets = nullptr;
                for (int n = 0; n < count && !gets; ++n) {
                    if (sameValue(own, r.atU ? atU[n] : atV[n], d)) gets = value[n];
                }
                double off = 0;
                for (uint32_t j = 0; j < d; ++j) {
                    const double has = double(s0[j]) + r.w1 * (double(s1[j]) - double(s0[j])) + r.w2 * (double(s2[j]) - double(s0[j]));
                    const double difference = has - (gets ? gets[j] : double(own[j]));
                    off += difference * difference;
                }
                if (x.isUv) {  // from texture to surface, squared: area by area
                    const double ax = double(s1[0]) - s0[0], ay = double(s1[1]) - s0[1], bx = double(s2[0]) - s0[0], by = double(s2[1]) - s0[1];
                    const double uvArea = 0.5 * std::fabs(ax * by - bx * ay);
                    if (!(uvArea > 1e-6 * (ax * ax + ay * ay + bx * bx + by * by))) continue;  // a line: no scale to measure by
                    off *= r.area / uvArea;
                }
                damage += x.scale * r.area * off;
            }
        }
        return damage;
    };

    // The error in the quadrics is an average over area, in which a small detail next to a large flat
    // triangle disappears. This looks at each plane, and at the shortest edge for boundaries and seams.
    auto leavesSurface = [&](Index u, Index v, Vec3 target, double cost) -> bool {
        double shortest2 = std::numeric_limits<double>::infinity();
        for (Index center : {u, v}) {
            for (Index t : vTris[center]) {
                if (!tris[t].alive) continue;
                const Vec3 a = pos[tris[t].v[0]], b = pos[tris[t].v[1]], c = pos[tris[t].v[2]];
                const double d = double(dot(tris[t].normal, target - a));
                if (d * d > freeDistance2) return false;
                shortest2 = std::min({shortest2, double(dot(b - a, b - a)), double(dot(c - b, c - b)), double(dot(a - c, a - c))});
            }
        }
        const bool edgeMatters = vBoundary[u] || vBoundary[v] || vMatSeam[u] || vMatSeam[v];
        return !edgeMatters || cost <= shortest2 * freeDistance2;
    };

    auto acrossPlane = [&](Vec3 p) {
        p[symAxis] = Real(2) * symOffset - p[symAxis];
        return p;
    };

    auto evaluateEdge = [&](EdgeRec& er) -> bool {
        Index u = er.u, v = er.v;
        if (!vAlive[u] || !vAlive[v] || u == v) return false;
        if (vLocked[u] && vLocked[v]) {
            er.cost = std::numeric_limits<double>::infinity();
            return false;
        }
        Quadric Q = quad[u] + quad[v];
        const Vec3 pu = pos[u], pv = pos[v];
        const double edgeLen = double(length(pv - pu)), edgeLen2 = edgeLen * edgeLen;

        // The position is free, or bound to the mirror plane, or to one of the two vertices.
        er.keepSecond = false;
        er.unpairs = false;
        Index withPartner = kInvalidIndex;  // the one of the two that has a partner, when the other has none
        Index mu = kInvalidIndex, mv = kInvalidIndex;  // the mirrored edge, if it collapses along with this one
        double share = 1;  // two collapses for the cost of both
        bool toPlane = false, keepFirst = vLocked[u], keepSecond = vLocked[v];
        if (symAxis >= 0 && (mirrorVert[u] != kInvalidIndex || mirrorVert[v] != kInvalidIndex)) {
            const bool crossing = mirrorVert[u] == v;
            if (onPlane(u) != onPlane(v)) {  // the partner comes along, and the vertex on the plane stays
                const Index off = onPlane(u) ? v : u;
                if (vLocked[off]) return false;
                if (mirrorVert[off] != kInvalidIndex) {
                    Q += quad[mirrorVert[off]];
                    mu = mirrorVert[u];
                    mv = mirrorVert[v];
                }
                er.keepSecond = onPlane(v);
            } else if (mirrorVert[u] == kInvalidIndex || mirrorVert[v] == kInvalidIndex) {
                withPartner = mirrorVert[u] == kInvalidIndex ? v : u;
            } else if (crossing && (vLocked[u] || settings.placement == Placement::OriginalVertices)) {
                return false;  // the two can only meet between their positions
            } else if (!crossing && !onPlane(u)) {
                mu = mirrorVert[u];
                mv = mirrorVert[v];
                Q += mirrored(quad[mu] + quad[mv], symAxis, double(symOffset));
                share = 0.5;
            }
            toPlane = crossing || inPlane[u] || inPlane[v];
            if (inPlane[u] != inPlane[v]) {  // the one in the plane stays there
                if (vLocked[inPlane[u] ? v : u]) {
                    if (mu != kInvalidIndex) return false;
                } else if (settings.placement == Placement::OriginalVertices) {
                    keepFirst = inPlane[u];
                    keepSecond = inPlane[v];
                }
            }
        }
        auto errorAt = [&](Vec3 p) { return share * std::max(0.0, Q.error(p)); };
        if (keepFirst || keepSecond) {
            er.keepSecond = keepSecond;
            er.targetPos = keepSecond ? pv : pu;
            er.cost = errorAt(er.targetPos);
        } else if (settings.placement == Placement::OriginalVertices) {
            er.keepSecond = errorAt(pv) < errorAt(pu);
            er.targetPos = er.keepSecond ? pv : pu;
            er.cost = errorAt(er.targetPos);
        } else {
            auto bound = [&](Vec3 p) {
                if (toPlane) p[symAxis] = symOffset;
                return p;
            };
            const Vec3 mid = bound((pu + pv) * Real(0.5));
            er.targetPos = mid;
            er.cost = errorAt(mid);
            for (const Vec3 p : {bound(pu), bound(pv)}) {
                const double e = errorAt(p);
                if (e < er.cost) { er.cost = e; er.targetPos = p; }
            }
            Vec3 opt;
            if (Q.minimum(opt)) {
                opt = bound(opt);
                const double eOpt = errorAt(opt);
                const double distMid = double(length(opt - mid));
                if (eOpt <= er.cost * (1 + 1e-12) && distMid <= std::max(2.0 * edgeLen, 1e-4 * double(diag))) {
                    er.cost = eOpt;
                    er.targetPos = opt;
                }
            }
        }

        // A collapse is free when it changes nothing: the target lies within a millionth of the model (the
        // distance at which vertices count as welded) of every plane around both vertices, no boundary
        // moves, and no attribute changes. If all of these cost the same, one vertex swallows a flat area
        // into a fan of slivers, at quadratic cost. So they go by edge length, which coarsens evenly, and
        // before all others.
        auto withAttributes = [&](Vec3 target, double cost) {
            double attributes = attributeDamage(u, v, target);
            if (mu != kInvalidIndex) attributes = share * (attributes + attributeDamage(mu, mv, acrossPlane(target)));
            const bool free = cost + attributes <= std::min(areaWeightSum[u], areaWeightSum[v]) * freeDistance2 && leavesSurface(u, v, target, cost) &&
                              (mu == kInvalidIndex || leavesSurface(mu, mv, acrossPlane(target), cost));
            return free ? 1e-200 * edgeLen2 : cost + attributes;
        };
        er.cost = withAttributes(er.targetPos, er.cost);
        if (withPartner != kInvalidIndex) {
            // The vertex with a partner stays where it is and keeps it, unless that is far worse than moving
            // it, which gives up the symmetry of this pair only.
            er.unpairs = true;
            er.cost *= 2;  // more keeps a few more pairs and costs clearly more shape (measured 1.5 to 1e9)
            if (!vLocked[withPartner == u ? v : u]) {
                const double stay = withAttributes(pos[withPartner], errorAt(pos[withPartner]));
                if (stay <= er.cost) {
                    er.unpairs = false;
                    er.cost = stay;
                    er.targetPos = pos[withPartner];
                    er.keepSecond = withPartner == v;
                }
            }
        }
        // Scale by vertex importance weights (higher weight -> higher cost -> kept longer).
        er.cost *= mu == kInvalidIndex ? std::max(vWeight[u], vWeight[v]) : std::max({vWeight[u], vWeight[v], vWeight[mu], vWeight[mv]});
        return true;
    };

    auto startEdge = [&](Index eid, Index a, Index b) {
        EdgeRec& er = edges[eid];
        er.u = a;
        er.v = b;
        er.alive = true;
        vEdges[a].push_back(eid);
        vEdges[b].push_back(eid);
        if (evaluateEdge(er)) {
            pq.push(eid, priorityKeyOf(er.cost));
        }
    };
    auto registerEdge = [&](Index a, Index b) -> Index {
        if (a > b) std::swap(a, b);
        uint64_t k = edgeKey(a, b);
        if (const Index* known = edgeMap.find(k)) return *known;

        Index eid;
        if (!freeEdgeIds.empty()) {
            eid = freeEdgeIds.back();
            freeEdgeIds.pop_back();
        } else {
            eid = static_cast<Index>(edges.size());
            if (eid >= pq.capacity()) return kInvalidIndex;
            edges.emplace_back();
        }
        edgeMap.insert(k, eid);
        startEdge(eid, a, b);
        return eid;
    };

    edges.resize(edgeUses.size());  // numbered as in edgeUses, which is what edgeMap holds already
    for (Index eid = 0; eid < edgeUses.size(); ++eid) {
        startEdge(eid, static_cast<Index>(edgeUses[eid].key >> 32), static_cast<Index>(edgeUses[eid].key & 0xFFFFFFFFu));
    }
    std::vector<EdgeUse>().swap(edgeUses);

    // Topological + geometric validity test for collapsing `v` onto `u` at `newPos`.
    // Directly enforces Optima.Collapse.Proofs:
    //   1. Triangles containing both u and v degenerate (collapseSet_card_eq_three_iff) and are removed.
    //   2. No surviving triangle around v has its mirror image (with v->u) already in liveTriSet
    //      (collapseSet_injOn_of_no_mirror).
    //   3. Link condition: common neighbors of u and v must form a shared triangle (u,v,w),
    //      preventing non-manifold pinches.
    //   4. No surviving triangle around u or v flips its normal or collapses to zero area.
    std::vector<uint32_t> ringMark(vCount, 0);  // `ring`: a neighbour of u; `ring + 1`: opposite the edge (u, v)
    uint32_t ring = 0;
    auto checkCollapseValid = [&](Index u, Index v, Vec3 newPos) -> bool {
        // Prevent boundary-to-boundary pinch unless u and v share a boundary edge.
        if (settings.preserveBoundary && vBoundary[u] && vBoundary[v]) {
            int sharedTris = 0;
            for (Index t : vTris[u]) {
                if (!tris[t].alive) continue;
                if (tris[t].v[0] == v || tris[t].v[1] == v || tris[t].v[2] == v) ++sharedTris;
            }
            if (sharedTris != 1) return false;
        }

        // Gather 1-ring neighbor vertices of u and v, and vertices of shared triangles (u,v,w).
        if ((ring += 2) == 0) {  // marks of earlier calls are void, also after four billion of them
            std::fill(ringMark.begin(), ringMark.end(), 0u);
            ring = 2;
        }
        for (Index t : vTris[u]) {
            if (!tris[t].alive) continue;
            bool hasV = (tris[t].v[0] == v || tris[t].v[1] == v || tris[t].v[2] == v);
            for (int k = 0; k < 3; ++k) {
                Index w = tris[t].v[k];
                if (w != u && w != v) {
                    if (hasV) ringMark[w] = ring + 1;
                    else if (ringMark[w] != ring + 1) ringMark[w] = ring;
                }
            }
        }
        for (Index t : vTris[v]) {
            if (!tris[t].alive) continue;
            bool hasU = (tris[t].v[0] == u || tris[t].v[1] == u || tris[t].v[2] == u);
            if (hasU) continue;
            // Exact mirror-triangle check from Optima.Collapse.Proofs (collapseSet_injOn_of_no_mirror):
            // replace v by u in t and check whether that triangle already exists.
            Index nv[3] = {tris[t].v[0], tris[t].v[1], tris[t].v[2]};
            for (int k = 0; k < 3; ++k) {
                if (nv[k] == v) nv[k] = u;
            }
            if (liveTriSet.find(makeTriKey(nv[0], nv[1], nv[2]))) return false;

            // Link condition: any neighbor w of v that is also a neighbor of u must be opposite (u,v).
            for (int k = 0; k < 3; ++k) {
                Index w = tris[t].v[k];
                if (w != v && ringMark[w] == ring) return false;
            }
        }

        // A locked vertex must not lose its last triangle.
        auto remains = [&](Index x) {
            return std::any_of(vTris[x].begin(), vTris[x].end(), [&](Index t) {
                const Index* c = tris[t].v;
                return tris[t].alive && !((c[0] == u || c[1] == u || c[2] == u) && (c[0] == v || c[1] == v || c[2] == v));
            });
        };
        if (vLocked[u] && !remains(u) && !remains(v)) return false;
        for (Index t : vTris[u]) {
            for (Index w : tris[t].v) {
                if (tris[t].alive && vLocked[w] && ringMark[w] == ring + 1 && !remains(w)) return false;
            }
        }

        // Normal flip & zero-area check for every surviving triangle incident to u or v.
        auto checkRing = [&](Index center) -> bool {
            for (Index t : vTris[center]) {
                if (!tris[t].alive) continue;
                Index a = tris[t].v[0], b = tris[t].v[1], c = tris[t].v[2];
                bool hasU = (a == u || b == u || c == u);
                bool hasV = (a == v || b == v || c == v);
                if (hasU && hasV) continue;  // will be removed
                if (settings.noFolds && hasV && vLocked[u] && (a == v || vLocked[a]) && (b == v || vLocked[b]) && (c == v || vLocked[c])) return false;
                Vec3 pa = (a == u || a == v) ? newPos : pos[a];
                Vec3 pb = (b == u || b == v) ? newPos : pos[b];
                Vec3 pc = (c == u || c == v) ? newPos : pos[c];
                Vec3 rawN = triangleNormal(pa, pb, pc);
                Real len = length(rawN);
                if (len <= Real(1e-18) * diag * diag) return false;
                Vec3 newN = rawN / len;
                if (dot(newN, tris[t].normal) < Real(0.15)) return false;
            }
            return true;
        };
        return checkRing(u) && checkRing(v);
    };

    // Exact mode also measures from the original to the result, or relief that disappears would go
    // unnoticed: each original vertex is held by the triangle it was last nearest to. A collapse moves
    // the vertices held around it to the nearest new triangle and is refused when one would be further
    // away than the limit.
    const bool twoSided = devLimit > Real(0) && settings.deviationMode == DeviationMode::Exact;
    std::vector<std::vector<Index>> held(twoSided ? tCount : 0);
    if (twoSided) {
        for (Index i = 0; i < vCount; ++i) {
            if (!vTris[i].empty()) held[vTris[i][0]].push_back(i);
        }
    }
    struct Survivor {
        Index triangle;
        Vec3 a, b, c;
        AABB box;
    };
    /// The triangles around a collapse as they will be, and who will hold which original vertex.
    struct Handover {
        std::vector<Survivor> survivors;
        std::vector<std::pair<Index, Index>> holders;  // original vertex, triangle
    };
    struct Move {
        Index u, v;
        Vec3 target;
    };
    // Measures what one collapse, or a symmetric pair applied together, does to the surface.
    std::vector<uint32_t> triMark;  // `seen`: met in this call
    uint32_t seen = 0;
    auto measureDeviation = [&](std::initializer_list<Move> moves, Handover& after) -> Real {
        after.survivors.clear();
        after.holders.clear();
        if (devLimit <= Real(0)) return Real(0);
        Real deviation = Real(0);
        if (settings.deviationMode != DeviationMode::Exact) {
            for (const Move& m : moves) {
                const Quadric Q = quad[m.u] + quad[m.v];
                const double wSum = std::max(areaWeightSum[m.u] + areaWeightSum[m.v], 1e-12);
                deviation = std::max(deviation, Real(std::sqrt(std::max(0.0, Q.error(m.target)) / wSum)));
            }
        }
        // The estimate is cheap, so it goes first and spares most of the measurements.
        if (settings.deviationMode == DeviationMode::QuadricEstimate || deviation > devLimit) return deviation;

        std::vector<Index> vanishing;
        for (const Move& m : moves) {
            deviation = std::max(deviation, origQuery.distanceToPoint(m.target, devLimit * Real(1.1)));
            for (Index center : {m.u, m.v}) {
                for (Index t : vTris[center]) {
                    if (!tris[t].alive) continue;
                    Survivor n{t, {}, {}, {}, {}};
                    Vec3* const corner[3] = {&n.a, &n.b, &n.c};
                    Index end[3];  // the vertex each corner ends up at
                    for (int k = 0; k < 3; ++k) {
                        end[k] = tris[t].v[k];
                        *corner[k] = pos[end[k]];
                        for (const Move& o : moves) {
                            if (end[k] != o.u && end[k] != o.v) continue;
                            end[k] = o.u;
                            *corner[k] = o.target;
                        }
                        n.box.expand(*corner[k]);
                    }
                    if (end[0] == end[1] || end[1] == end[2] || end[2] == end[0]) vanishing.push_back(t);
                    else after.survivors.push_back(n);
                }
            }
        }
        if (moves.size() > 1 || twoSided) {  // each triangle once, in the order found
            triMark.resize(tCount, 0);
            if (++seen == 0) {  // after four billion calls the old marks would count again
                std::fill(triMark.begin(), triMark.end(), 0u);
                seen = 1;
            }
            auto again = [&](Index t) { return std::exchange(triMark[t], seen) == seen; };
            std::erase_if(after.survivors, [&](const Survivor& n) { return again(n.triangle); });
            std::erase_if(vanishing, again);
        }
        // Also check the centroids of modified triangles so large curved spans are caught.
        for (const Survivor& n : after.survivors) {
            const Vec3 centroid = (n.a + n.b + n.c) * Real(1.0 / 3.0);
            deviation = std::max(deviation, origQuery.distanceToPoint(centroid, devLimit * Real(1.1)));
        }
        if (!twoSided || deviation > devLimit) return deviation;

        const Real goodEnough = devLimit * devLimit * Real(1e-6);  // squared; no need to look further
        auto place = [&](Index vertex, size_t first) {
            const Vec3 p = input.positions[vertex];
            Real best = std::numeric_limits<Real>::infinity();  // squared
            Index holder = kInvalidIndex;
            for (size_t i = 0; i < after.survivors.size(); ++i) {
                const Survivor& n = after.survivors[i == 0 ? first : (i <= first ? i - 1 : i)];
                const Vec3 outside{std::max({n.box.mn.x - p.x, Real(0), p.x - n.box.mx.x}),
                                   std::max({n.box.mn.y - p.y, Real(0), p.y - n.box.mx.y}),
                                   std::max({n.box.mn.z - p.z, Real(0), p.z - n.box.mx.z})};
                if (dot(outside, outside) >= best) continue;
                Real bu, bv, bw;
                const Real d = closestPointOnTriangle(p, n.a, n.b, n.c, bu, bv, bw);
                if (d < best) {
                    best = d;
                    holder = n.triangle;
                    if (best <= goodEnough) break;
                }
            }
            deviation = std::max(deviation, std::sqrt(best));
            after.holders.push_back({vertex, holder});
            return holder != kInvalidIndex && deviation <= devLimit;
        };
        for (size_t i = 0; i < after.survivors.size(); ++i) {
            for (Index x : held[after.survivors[i].triangle]) {
                if (!place(x, i)) return deviation;
            }
        }
        for (Index t : vanishing) {
            for (Index x : held[t]) {
                if (!place(x, 0)) return deviation;
            }
        }
        return deviation;
    };
    // What a collapse takes away. The quadric only knows planes: the tip of a thin fin may slide down to its root inside
    // the plane of the fin, at hardly any cost, and the fin is gone. So this looks from the two old positions to the
    // surface that remains. Around each, the surface moves by that distance in the middle and by nothing at its rim, and
    // the integral of its square is a sixth of area times distance squared.
    auto priceOfLoss = [&](const Move& m, const Move& partner, double cost) -> double {
        const double weight = double(std::max(settings.geometryImportance, Real(1e-4))) * std::max({vWeight[m.u], vWeight[m.v], vWeight[partner.u], vWeight[partner.v]}) / 6;
        const Index ends[2] = {m.u, m.v};
        double perSquare[2] = {0, 0}, nearest[2];
        for (int i : {0, 1}) {
            for (Index t : vTris[ends[i]]) {
                const Index* c = tris[t].v;
                if (tris[t].alive) perSquare[i] += weight * double(triangleArea(pos[c[0]], pos[c[1]], pos[c[2]]));
            }
            const Vec3 way = m.target - pos[ends[i]];
            nearest[i] = double(dot(way, way));
        }
        if (perSquare[0] * nearest[0] + perSquare[1] * nearest[1] <= cost) return 0;  // the target remains, so nothing is further away
        for (Index center : ends) {
            for (Index t : vTris[center]) {
                if (!tris[t].alive) continue;
                Vec3 corner[3];
                int moved = 0;
                for (int k = 0; k < 3; ++k) {
                    const bool moves = tris[t].v[k] == m.u || tris[t].v[k] == m.v;
                    corner[k] = moves ? m.target : pos[tris[t].v[k]];
                    moved += moves;
                }
                if (moved == 2) continue;
                Real bu, bv, bw;
                for (int i : {0, 1}) nearest[i] = std::min(nearest[i], double(closestPointOnTriangle(pos[ends[i]], corner[0], corner[1], corner[2], bu, bv, bw)));
            }
        }
        double loss = 0;
        for (int i : {0, 1}) loss += nearest[i] > freeDistance2 ? perSquare[i] * nearest[i] : 0;
        return loss;
    };

    auto takeOver = [&](const Handover& after) {
        if (!twoSided) return;
        for (const Survivor& n : after.survivors) held[n.triangle].clear();
        for (const auto& [vertex, triangle] : after.holders) held[triangle].push_back(vertex);
    };

    // Whether two collapses may happen together, judged on the triangles around them before and after:
    // the outline must stay, every inner edge keep two triangles, the number of holes not change, and
    // nothing flip. One after the other would not do, because the first can make the second invalid.
    auto pairIsValid = [&](const Move& first, const Move& second) -> bool {
        std::vector<Index> region;
        for (Index c : {first.u, first.v, second.u, second.v}) {
            for (Index t : vTris[c]) {
                if (tris[t].alive) region.push_back(t);
            }
        }
        std::sort(region.begin(), region.end());
        region.erase(std::unique(region.begin(), region.end()), region.end());
        auto endOf = [&](Index x) {
            for (const Move* m : {&first, &second}) {
                if (x == m->v) x = m->u;
            }
            return x;
        };
        std::vector<uint64_t> edgesBefore, edgesAfter, outline, outlineAfter;
        std::vector<Index> cornersBefore, cornersAfter;
        std::vector<std::array<Index, 3>> faces;
        for (Index t : region) {
            const Index* x = tris[t].v;
            const Index y[3] = {endOf(x[0]), endOf(x[1]), endOf(x[2])};
            const bool vanishes = y[0] == y[1] || y[1] == y[2] || y[2] == y[0];
            Vec3 p[3];
            for (int k = 0; k < 3; ++k) {
                edgesBefore.push_back(edgeKey(x[k], x[(k + 1) % 3]));
                cornersBefore.push_back(x[k]);
                if (vanishes) continue;
                edgesAfter.push_back(edgeKey(y[k], y[(k + 1) % 3]));
                cornersAfter.push_back(y[k]);
                p[k] = y[k] == second.u ? second.target : (y[k] == first.u ? first.target : pos[y[k]]);
            }
            if (vanishes) continue;
            if (settings.noFolds && (x[0] != y[0] || x[1] != y[1] || x[2] != y[2]) && vLocked[y[0]] && vLocked[y[1]] && vLocked[y[2]]) return false;
            const Vec3 n = triangleNormal(p[0], p[1], p[2]);
            const Real len = length(n);
            if (len <= Real(1e-18) * diag * diag || dot(n / len, tris[t].normal) < Real(0.15)) return false;
            std::array<Index, 3> face{y[0], y[1], y[2]};
            std::sort(face.begin(), face.end());
            faces.push_back(face);
        }
        std::sort(faces.begin(), faces.end());
        if (std::adjacent_find(faces.begin(), faces.end()) != faces.end()) return false;

        // Leaves each edge once and collects those used once, and those used more than twice with their number.
        std::vector<std::pair<uint64_t, size_t>> crowded, crowdedAfter;
        auto reduce = [](std::vector<uint64_t>& all, std::vector<uint64_t>& once, std::vector<std::pair<uint64_t, size_t>>& many) {
            std::sort(all.begin(), all.end());
            size_t kept = 0;
            for (size_t i = 0, n = 0; i < all.size(); i += n) {
                for (n = 1; i + n < all.size() && all[i + n] == all[i];) ++n;
                if (n > 2) many.push_back({all[i], n});
                if (n == 1) once.push_back(all[i]);
                all[kept++] = all[i];
            }
            all.resize(kept);
        };
        reduce(edgesBefore, outline, crowded);
        reduce(edgesAfter, outlineAfter, crowdedAfter);
        // Where three or more triangles met before, as many may meet again, but no new such edge may appear.
        for (auto& c : crowded) c.first = edgeKey(endOf(Index(c.first >> 32)), endOf(Index(c.first & 0xFFFFFFFFu)));
        for (const auto& c : crowdedAfter) {
            if (std::find(crowded.begin(), crowded.end(), c) == crowded.end()) return false;
        }
        for (const Move* m : {&first, &second}) {  // two boundaries only meet along a boundary edge
            if (settings.preserveBoundary && vBoundary[m->u] && vBoundary[m->v] &&
                !std::binary_search(outline.begin(), outline.end(), edgeKey(m->u, m->v))) return false;
        }
        // Two boundaries must not be joined through an inner vertex on the plane either.
        if (settings.preserveBoundary && first.u == second.u && vBoundary[first.v] && vBoundary[second.v] &&
            !vBoundary[first.u]) return false;
        std::vector<uint64_t> expected;
        for (uint64_t e : outline) {
            const Index a = endOf(Index(e >> 32)), b = endOf(Index(e & 0xFFFFFFFFu));
            if (a != b) expected.push_back(edgeKey(a, b));
        }
        std::sort(expected.begin(), expected.end());
        if (expected != outlineAfter) return false;
        auto count = [](std::vector<Index>& all) {
            std::sort(all.begin(), all.end());
            return (long long)(std::unique(all.begin(), all.end()) - all.begin());
        };
        return count(cornersBefore) - (long long)edgesBefore.size() + (long long)region.size() ==
               count(cornersAfter) - (long long)edgesAfter.size() + (long long)faces.size();
    };

    // Ids of retired edges are reused, and the list of the other end point still names them, so an
    // entry counts only while its edge really touches the vertex.
    auto ownsEdge = [&](Index x, Index eid) {
        return edges[eid].alive && (edges[eid].u == x || edges[eid].v == x);
    };

    // Cleans the edge list of u and gives every edge in it its new cost.
    auto updateEdges = [&](Index u) {
        std::erase_if(vEdges[u], [&](Index eid) { return !ownsEdge(u, eid); });
        for (Index eid : vEdges[u]) {
            if (evaluateEdge(edges[eid])) {
                pq.push(eid, priorityKeyOf(edges[eid].cost));
            } else {
                pq.remove(eid);
            }
        }
    };

    // Attributes belong to the surface, so they follow a vertex that moves: around u and v, the triangles whose
    // values run on across their common edges form a sheet, and its corners at the vertex get the value the sheet has
    // at the point nearest to the new place. Sheets that meet at a seam keep their own values. One attribute may have
    // a seam where another has none.
    struct Near {
        Index triangle;
        Real distance, weight[3];
    };
    std::vector<Near> region;
    struct RegionEdge {
        uint64_t key;
        uint32_t place, corner;  // in `region`; the edge runs from this corner to the next
    };
    std::vector<RegionEdge> regionEdges;
    std::vector<uint32_t> sheet;
    auto moveAttributes = [&](Index u, Index v, Vec3 target) {
        if (cornerAttrs.empty()) return;
        region.clear();
        regionEdges.clear();
        for (Index center : {u, v}) {
            for (Index t : vTris[center]) {
                const Index* c = tris[t].v;
                if (!tris[t].alive || (center == v && (c[0] == u || c[1] == u || c[2] == u))) continue;
                Near n{t, 0, {}};
                n.distance = closestPointOnTriangle(target, pos[c[0]], pos[c[1]], pos[c[2]], n.weight[0], n.weight[1], n.weight[2]);
                for (uint32_t k = 0; k < 3; ++k) regionEdges.push_back({edgeKey(c[k], c[(k + 1) % 3]), uint32_t(region.size()), k});
                region.push_back(n);
            }
        }
        std::sort(regionEdges.begin(), regionEdges.end(), [](const RegionEdge& x, const RegionEdge& y) {
            return x.key != y.key ? x.key < y.key : x.place < y.place;
        });
        for (CornerAttribute& attribute : cornerAttrs) {
            const uint32_t d = attribute.dim;
            if (attribute.data.size() < size_t(tCount) * 3 * d) continue;
            sheet.resize(region.size());
            std::iota(sheet.begin(), sheet.end(), 0u);
            auto find = [&](uint32_t x) {
                while (sheet[x] != x) x = sheet[x] = sheet[sheet[x]];
                return x;
            };
            auto same = [&](Index t1, uint32_t k1, Index t2, uint32_t k2) { return sameValue(attribute.at(t1, k1), attribute.at(t2, k2), d); };
            auto glue = [&](const RegionEdge& a, const RegionEdge& b) {
                const Index ta = region[a.place].triangle, tb = region[b.place].triangle;
                const uint32_t a2 = (a.corner + 1) % 3, b2 = (b.corner + 1) % 3;
                const bool opposite = tris[ta].v[a.corner] == tris[tb].v[b2];
                if (same(ta, a.corner, tb, opposite ? b2 : b.corner) && same(ta, a2, tb, opposite ? b.corner : b2)) sheet[find(a.place)] = find(b.place);
            };
            for (size_t i = 0; i < regionEdges.size(); ++i) {  // all pairs, for edges with more than two triangles
                for (size_t j = i + 1; j < regionEdges.size() && regionEdges[j].key == regionEdges[i].key; ++j) glue(regionEdges[i], regionEdges[j]);
            }
            // The nearest triangle of each sheet, then its value; only then are corners written.
            std::vector<uint32_t> nearest(region.size(), ~0u);
            for (uint32_t i = 0; i < region.size(); ++i) {
                uint32_t& best = nearest[find(i)];
                if (best == ~0u || region[i].distance < region[best].distance) best = i;
            }
            std::vector<Real> value(region.size() * d);
            for (uint32_t i = 0; i < region.size(); ++i) {
                if (nearest[i] == ~0u) continue;
                const Near& n = region[nearest[i]];
                for (uint32_t k = 0; k < 3; ++k) {
                    for (uint32_t j = 0; j < d; ++j) value[size_t(i) * d + j] += n.weight[k] * attribute.at(n.triangle, k)[j];
                }
                if (attribute.name == attr::kNormal && d == 3) {
                    const Vec3 unit = normalize({value[size_t(i) * 3], value[size_t(i) * 3 + 1], value[size_t(i) * 3 + 2]});
                    for (uint32_t j = 0; j < 3 && dot(unit, unit) > Real(0.5); ++j) value[size_t(i) * 3 + j] = unit[int(j)];
                }
            }
            for (uint32_t i = 0; i < region.size(); ++i) {
                const Index t = region[i].triangle;
                for (uint32_t k = 0; k < 3; ++k) {
                    if (tris[t].v[k] != u && tris[t].v[k] != v) continue;
                    std::copy_n(&value[size_t(find(i)) * d], d, attribute.at(t, k));
                }
            }
        }
    };

    std::vector<Index> reconnect;
    auto applyCollapse = [&](Index u, Index v, Vec3 newPos) {
        moveAttributes(u, v, newPos);
        pos[u] = newPos;
        quad[u] += quad[v];
        areaWeightSum[u] += areaWeightSum[v];
        vBoundary[u] = vBoundary[u] | vBoundary[v];
        vMatSeam[u] = vMatSeam[u] | vMatSeam[v];
        vWeight[u] = std::max(vWeight[u], vWeight[v]);
        vAlive[v] = 0;

        // Update triangles around v: remove triangles containing both u and v, remap v -> u in the rest.
        for (Index t : vTris[v]) {
            if (!tris[t].alive) continue;
            Index a = tris[t].v[0], b = tris[t].v[1], c = tris[t].v[2];
            liveTriSet.erase(makeTriKey(a, b, c));
            bool hasU = (a == u || b == u || c == u);
            if (hasU) {
                tris[t].alive = false;
                --liveTris;
            } else {
                for (int k = 0; k < 3; ++k) {
                    if (tris[t].v[k] == v) tris[t].v[k] = u;
                }
                liveTriSet.insert(makeTriKey(tris[t].v[0], tris[t].v[1], tris[t].v[2]), 1);
                vTris[u].push_back(t);
            }
        }
        vTris[v].clear();

        // Compact vTris[u] and refresh normals of all surviving triangles around u.
        std::erase_if(vTris[u], [&](Index t) { return !tris[t].alive; });
        for (Index t : vTris[u]) {
            Vec3 n = normalize(triangleNormal(pos[tris[t].v[0]], pos[tris[t].v[1]], pos[tris[t].v[2]]));
            if (dot(n, n) > Real(0.5) && (!settings.noFolds || startless[t])) {  // with noFolds the start stays the reference
                tris[t].normal = n;
                if (settings.noFolds) startless[t] = 0;
            }
        }

        // Retire all edges incident to v, collecting surviving neighbor vertices to connect to u.
        reconnect.clear();
        for (Index eid : vEdges[v]) {
            if (!ownsEdge(v, eid)) continue;
            Index other = (edges[eid].u == v) ? edges[eid].v : edges[eid].u;
            edgeMap.erase(edgeKey(edges[eid].u, edges[eid].v));
            edges[eid].alive = false;
            pq.remove(eid);
            freeEdgeIds.push_back(eid);
            if (other != u && vAlive[other]) reconnect.push_back(other);
        }
        vEdges[v].clear();

        // Reconnect surviving neighbors of v to u.
        for (Index w : reconnect) registerEdge(u, w);
    };

    // Main greedy collapse loop driven by the Lean-verified PriorityQueue.
    const bool hasCountStop = settings.useTriangleRatio || settings.useTriangleCount;
    const bool hasDevStop = devLimit > Real(0);

    auto shouldStop = [&]() -> bool {
        if (liveTris <= 2) return true;
        bool countMet = hasCountStop && liveTris <= triTarget;
        if (settings.stopCondition == StopCondition::Any) {
            return countMet;
        }
        // StopCondition::All: if only count stop is enabled, stop when countMet;
        // if deviation stop is also enabled, continue until countMet OR every remaining edge exceeds devLimit.
        return countMet && !hasDevStop;
    };

    bool allPaired = true;  // false once a vertex without a partner has gone on its own
    uint32_t poppedId = 0;
    uint64_t poppedKey = 0;
    auto nextEdge = [&]() -> bool {
        if (pq.pop(poppedId, poppedKey)) return true;
        // Parts without a counterpart, or triangulated differently on the two sides, cannot be reduced in
        // pairs. When a triangle count was asked for, it goes before symmetry, and the result says so.
        if (symAxis < 0 || !hasCountStop || hasDevStop) return false;
        symAxis = -1;
        vLocked = userLocks;  // without those of the partners
        for (Index eid = 0; eid < edges.size(); ++eid) {
            if (edges[eid].alive && evaluateEdge(edges[eid])) pq.push(eid, priorityKeyOf(edges[eid].cost));
        }
        return pq.pop(poppedId, poppedKey);
    };
    while (!shouldStop() && nextEdge()) {
        (void)poppedKey;
        if (poppedId >= edges.size() || !edges[poppedId].alive) continue;
        const EdgeRec er = edges[poppedId];
        Index u = er.keepSecond ? er.v : er.u;
        Index v = er.keepSecond ? er.u : er.v;
        if (!vAlive[u] || !vAlive[v] || u == v) continue;
        if (vLocked[u] && vLocked[v]) {
            ++res.rejectedByLock;
            continue;
        }

        const Move move{u, v, er.targetPos};
        Move partner = move;
        const bool paired = symAxis >= 0 && !er.unpairs && mirrorVert[v] != kInvalidIndex && mirrorVert[v] != v && mirrorVert[v] != u;
        if (paired) {
            partner = {mirrorVert[u], mirrorVert[v], acrossPlane(er.targetPos)};
            if (vLocked[u] || settings.placement == Placement::OriginalVertices) partner.target = pos[partner.u];
            if (!edgeMap.find(edgeKey(partner.u, partner.v)) || !pairIsValid(move, partner)) {
                ++res.rejectedByValidity;
                if (hasCountStop && !hasDevStop) {
                    // Maybe possible on this side alone. It waits until the others cost clearly more: without
                    // this, pairs went on at any price and took large features with them.
                    edges[poppedId].unpairs = true;
                    edges[poppedId].cost = 3 * std::max(er.cost, areaWeightSum[v] * (fullySymmetric ? 1e-3 * double(diag) * double(diag) : freeDistance2));
                    pq.push(poppedId, priorityKeyOf(edges[poppedId].cost));
                }
                continue;
            }
        } else if (!checkCollapseValid(u, v, move.target)) {
            ++res.rejectedByValidity;
            continue;
        }

        const double price = priceOfLoss(move, partner, er.cost);
        if (price > er.cost) {  // back into the queue, behind what is cheaper
            edges[poppedId].cost = price;
            pq.push(poppedId, priorityKeyOf(price));
            continue;
        }

        Handover after;
        const Real dev = paired ? measureDeviation({move, partner}, after) : measureDeviation({move}, after);
        if (hasDevStop && dev > devLimit) {
            ++res.rejectedByDeviation;
            continue;
        }
        res.maxDeviation = std::max(res.maxDeviation, dev);

        if (symAxis >= 0) {  // before the edges around u get their new cost
            if (mirrorVert[u] == v) mirrorVert[u] = u;
            if ((inPlane[v] && mirrorVert[v] != kInvalidIndex) || mirrorVert[u] == u) inPlane[u] = 1;
            if (paired && inPlane[partner.v]) inPlane[partner.u] = 1;
            allPaired = allPaired && mirrorVert[v] != kInvalidIndex && !er.unpairs;
        }
        const Index others[2] = {symAxis >= 0 ? mirrorVert[u] : kInvalidIndex, symAxis >= 0 && !paired ? mirrorVert[v] : kInvalidIndex};
        if (er.unpairs) {
            for (Index x : {u, v}) {
                const Index m = mirrorVert[x];
                if (m == kInvalidIndex || m == x) continue;
                mirrorVert[x] = mirrorVert[m] = kInvalidIndex;
                inPlane[x] = inPlane[m] = 0;
            }
        }
        applyCollapse(u, v, move.target);
        ++res.collapses;
        if (paired) {
            applyCollapse(partner.u, partner.v, partner.target);
            ++res.collapses;
        }
        // New costs, once both sides are complete: each depends on the other.
        updateEdges(u);
        for (Index other : others) {
            if (other != kInvalidIndex && other != u && vAlive[other]) updateEdges(other);
        }
        takeOver(after);
    }
    res.symmetryKept = symAxis >= 0 && allPaired;

    if (hasDevStop && res.rejectedByDeviation > 0 && (!hasCountStop || liveTris > triTarget)) {
        res.deviationStopped = true;
    }

    // Build compacted output mesh and ancestry `origin` array.
    std::vector<Index> remap(vCount, kInvalidIndex);
    output.positions.reserve(vCount);
    res.origin.reserve(vCount);
    output.indices.reserve(size_t(liveTris) * 3);
    if (hasMats) output.materials.reserve(liveTris);

    std::vector<Index> keptTriIds;
    keptTriIds.reserve(liveTris);
    for (Index t = 0; t < tCount; ++t) {
        if (!tris[t].alive) continue;
        Index a = tris[t].v[0], b = tris[t].v[1], c = tris[t].v[2];
        if (a == b || b == c || c == a) continue;
        keptTriIds.push_back(t);
        for (int k = 0; k < 3; ++k) {
            Index vi = tris[t].v[k];
            if (remap[vi] == kInvalidIndex) {
                remap[vi] = static_cast<Index>(output.positions.size());
                output.positions.push_back(pos[vi]);
                res.origin.push_back(vOrigin[vi]);
            }
            output.indices.push_back(remap[vi]);
        }
        if (hasMats) output.materials.push_back(tris[t].mat);
    }

    // Copy corner attributes for surviving triangles.
    const Index outTris = static_cast<Index>(keptTriIds.size());
    for (const auto& attr : cornerAttrs) {
        CornerAttribute dst;
        dst.name = attr.name;
        dst.dim = attr.dim;
        dst.resizeFor(outTris);
        const size_t stride = size_t(3) * attr.dim;
        for (Index ot = 0; ot < outTris; ++ot) {
            Index srcT = keptTriIds[ot];
            if (attr.data.size() >= size_t(srcT + 1) * stride) {
                std::memcpy(dst.data.data() + size_t(ot) * stride,
                            attr.data.data() + size_t(srcT) * stride, stride * sizeof(Real));
            }
        }
        output.corner.push_back(std::move(dst));
    }

    if (!keepNormals) {
        NormalSettings ns;
        ns.hardAngleDegrees = settings.hardAngleDegrees;
        ns.weighting = NormalWeighting::Angle;
        computeNormals(output, ns);
    }

    res.verticesAfter = output.vertexCount();
    res.trianglesAfter = output.triangleCount();
    res.queueImplementation = pq.implementation();
    res.seconds = platform::nowSeconds() - t0;
    return res;
}

/// The same settings, with a number of triangles as the target.
static SimplifySettings toCount(SimplifySettings s, uint32_t triangles) {
    s.useTriangleRatio = false;
    s.useTriangleCount = true;
    s.triangleCount = triangles;
    return s;
}

/// Large models in parts first: eight parts, split at the median of their triangles along the longest side three times,
/// are reduced at once with their borders locked, to their share of twice the goal; then the whole to the goal, free
/// across the borders. The parts depend on the model alone, not on the number of threads, so the bytes are the same
/// everywhere. Small models, deviation limits and symmetry go the whole way at once.
static SimplifyResult simplifyInParts(const Mesh& input, Mesh& output, const SimplifySettings& settings, const VertexInfluence* influence) {
    const Index count = input.triangleCount(), target = settings.triangleTarget(input);
    if (!settings.inParts || count < 400000 || target == 0 || uint64_t(target) * 4 > count || settings.deviationLimit(input) > Real(0) || settings.symmetry.keep) {
        return simplifyWhole(input, output, settings, influence);
    }
    const double start = platform::nowSeconds();
    // The parts: median splits of the triangles by their centres, in a total order.
    std::vector<Index> order(count);
    std::iota(order.begin(), order.end(), Index(0));
    std::vector<Vec3> middle(count);
    for (Index t = 0; t < count; ++t) {
        middle[t] = (input.positions[input.indices[size_t(t) * 3]] + input.positions[input.indices[size_t(t) * 3 + 1]] + input.positions[input.indices[size_t(t) * 3 + 2]]) * Real(1.0 / 3.0);
    }
    std::vector<std::pair<size_t, size_t>> parts{{0, count}};
    for (int level = 0; level < 3; ++level) {
        std::vector<std::pair<size_t, size_t>> next;
        for (const auto& [from, to] : parts) {
            AABB box;
            for (size_t i = from; i < to; ++i) box.expand(middle[order[i]]);
            const Vec3 size = box.size();
            const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
            const size_t half = from + (to - from) / 2;
            std::nth_element(order.begin() + std::ptrdiff_t(from), order.begin() + std::ptrdiff_t(half), order.begin() + std::ptrdiff_t(to),
                             [&](Index a, Index b) { return middle[a][axis] < middle[b][axis] || (middle[a][axis] == middle[b][axis] && a < b); });
            next.push_back({from, half});
            next.push_back({half, to});
        }
        parts = std::move(next);
    }
    std::vector<uint8_t> partOf(count);
    for (size_t k = 0; k < parts.size(); ++k) for (size_t i = parts[k].first; i < parts[k].second; ++i) partOf[order[i]] = uint8_t(k);

    // A border vertex is used by triangles of two parts. It stays where it is until the whole is reduced.
    std::vector<uint8_t> first(input.vertexCount(), 0xff), border(input.vertexCount(), 0);
    for (Index t = 0; t < count; ++t) {
        for (size_t k = 0; k < 3; ++k) {
            const Index v = input.indices[size_t(t) * 3 + k];
            if (first[v] == 0xff) first[v] = partOf[t];
            else if (first[v] != partOf[t]) border[v] = 1;
        }
    }
    // The borders stay until the end: where they would take most of the target, the parts would take too much from within.
    if (uint64_t(target) < 2 * uint64_t(std::count(border.begin(), border.end(), uint8_t(1)))) return simplifyWhole(input, output, settings, influence);
    struct Part {
        Mesh mesh, reduced;
        std::vector<Index> from;  ///< input vertex of each part vertex
        VertexInfluence influence;
        SimplifyResult result;
    };
    std::vector<Part> work(parts.size());
    const bool locks = settings.respectVertexLocks && influence && influence->locks.size() == input.vertexCount(), weights = influence && influence->weights.size() == input.vertexCount();
    for (size_t k = 0; k < parts.size(); ++k) {
        Part& p = work[k];
        p.mesh = emptyLike(input);
        std::vector<Index> number(input.vertexCount(), kInvalidIndex);
        // In the order of the input: within a part, std::nth_element leaves another order in each standard library.
        for (Index t = 0; t < count; ++t) {
            if (partOf[t] != k) continue;
            Index vertices[3];
            for (size_t c = 0; c < 3; ++c) {
                const Index v = input.indices[size_t(t) * 3 + c];
                if (number[v] == kInvalidIndex) {
                    number[v] = p.mesh.addVertex(input.positions[v]);
                    p.from.push_back(v);
                }
                vertices[c] = number[v];
            }
            copyTriangle(input, t, vertices, p.mesh);
        }

        for (Index v : p.from) {
            p.influence.locks.push_back(border[v] || (locks && influence->locks[v]) ? 1 : 0);
            if (weights) p.influence.weights.push_back(influence->weights[v]);
        }
    }
    platform::ThreadPool pool(platform::hardwareThreads());
    pool.parallelFor(work.size(), 1, [&](uint64_t begin, uint64_t end) {
        for (uint64_t k = begin; k < end; ++k) {
            Part& p = work[k];
            SimplifySettings s = toCount(settings, uint32_t(2 * uint64_t(target) * p.mesh.triangleCount() / count));
            s.respectVertexLocks = true;
            s.keepCardArea = false;  // already apart, in simplify()
            p.result = simplifyWhole(p.mesh, p.reduced, s, &p.influence);
            p.mesh = Mesh();  // as soon as it is done
        }
    });
    // Joined again: a border vertex by the input vertex it is, the others as they come. As the parts came out: a mesh
    // without normals gets them.
    Mesh joined = emptyLike(work[0].reduced);
    std::vector<Index> joinedFrom, at(input.vertexCount(), kInvalidIndex);
    SimplifyResult partly;
    for (Part& p : work) {
        partly.collapses += p.result.collapses;
        partly.rejectedByValidity += p.result.rejectedByValidity;
        partly.rejectedByDeviation += p.result.rejectedByDeviation;
        partly.rejectedByLock += p.result.rejectedByLock;
        std::vector<Index> number(p.reduced.vertexCount());
        for (Index v = 0; v < p.reduced.vertexCount(); ++v) {
            const Index original = p.from[p.result.origin[v]];
            if (border[original] && at[original] != kInvalidIndex) {
                number[v] = at[original];
                continue;
            }
            number[v] = joined.addVertex(p.reduced.positions[v]);
            joinedFrom.push_back(original);
            if (border[original]) at[original] = number[v];
        }
        for (Index t = 0; t < p.reduced.triangleCount(); ++t) {
            const Index* c = &p.reduced.indices[size_t(t) * 3];
            copyTriangle(p.reduced, t, {number[c[0]], number[c[1]], number[c[2]]}, joined);
        }
    }
    std::vector<Part>().swap(work);
    VertexInfluence joinedInfluence;
    if (locks) for (Index v : joinedFrom) joinedInfluence.locks.push_back(influence->locks[v]);
    if (weights) for (Index v : joinedFrom) joinedInfluence.weights.push_back(influence->weights[v]);
    SimplifyResult result = simplifyWhole(joined, output, toCount(settings, target), influence ? &joinedInfluence : nullptr);
    for (Index& v : result.origin) v = joinedFrom[v];
    result.trianglesBefore = count;
    result.verticesBefore = input.vertexCount();
    result.collapses += partly.collapses;
    result.rejectedByValidity += partly.rejectedByValidity;
    result.rejectedByDeviation += partly.rejectedByDeviation;
    result.rejectedByLock += partly.rejectedByLock;
    result.seconds = platform::nowSeconds() - start;
    return result;
}

SimplifyResult simplify(const Mesh& input, Mesh& output, const SimplifySettings& settings, const VertexInfluence* influence) {
    const bool counted = settings.useTriangleRatio || settings.useTriangleCount;
    if (!settings.keepCardArea || !counted || settings.deviationLimit(input) > Real(0) || settings.symmetry.keep) {
        return simplifyInParts(input, output, settings, influence);
    }
    const double start = platform::nowSeconds();
    const CardSet set = findCards(input, influence);
    const Index target = settings.triangleTarget(input);
    if (set.cards.empty() || target >= input.triangleCount()) return simplifyInParts(input, output, settings, influence);

    // The rest of the model is reduced on its own, by the same share.
    Mesh rest = emptyLike(input);
    std::vector<Index> number(input.vertexCount(), kInvalidIndex), from;
    for (Index t : set.rest) {
        Index vertices[3];
        for (size_t k = 0; k < 3; ++k) {
            const Index v = input.indices[size_t(t) * 3 + k];
            if (number[v] == kInvalidIndex) {
                number[v] = rest.addVertex(input.positions[v]);
                from.push_back(v);
            }
            vertices[k] = number[v];
        }
        copyTriangle(input, t, vertices, rest);
    }
    VertexInfluence part;
    if (influence && influence->locks.size() == input.vertexCount()) for (Index v : from) part.locks.push_back(influence->locks[v]);
    if (influence && influence->weights.size() == input.vertexCount()) for (Index v : from) part.weights.push_back(influence->weights[v]);
    const SimplifySettings s = toCount(settings, uint32_t(double(target) * double(set.rest.size()) / double(input.triangleCount()) + 0.5));
    SimplifyResult result = simplifyInParts(rest, output, s, influence ? &part : nullptr);
    for (Index& v : result.origin) v = from[v];
    const Index left = target > output.triangleCount() ? target - output.triangleCount() : 0;
    result.cardsBefore = Index(set.cards.size());
    result.cardsAfter = appendCards(input, set, left, output, result.origin);
    const int normals = input.findAttribute(attr::kNormal);  // the cards bring theirs, if there are any to keep
    if (settings.recomputeNormals || normals < 0 || input.corner[size_t(normals)].dim != 3) {
        NormalSettings ns;
        ns.hardAngleDegrees = settings.hardAngleDegrees;
        ns.weighting = NormalWeighting::Angle;
        computeNormals(output, ns);
    }
    result.trianglesBefore = input.triangleCount();
    result.verticesBefore = input.vertexCount();
    result.trianglesAfter = output.triangleCount();
    result.verticesAfter = output.vertexCount();
    result.seconds = platform::nowSeconds() - start;
    return result;
}

}  // namespace optima
