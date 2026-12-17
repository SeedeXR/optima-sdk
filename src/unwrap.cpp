// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
//
// The relaxation is the local/global scheme of Liu et al., "A Local/Global Approach to Mesh
// Parameterization" (2008), started from charts that are flat already, so it needs no other solver.
#include "unwrap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <unordered_set>

#include "optima/platform.h"

namespace optima {

namespace {

struct P2 {
    double x = 0, y = 0;
};
P2 operator+(P2 a, P2 b) { return {a.x + b.x, a.y + b.y}; }
P2 operator-(P2 a, P2 b) { return {a.x - b.x, a.y - b.y}; }
P2 operator*(P2 a, double s) { return {a.x * s, a.y * s}; }
double dot(P2 a, P2 b) { return a.x * b.x + a.y * b.y; }
double cross(P2 a, P2 b) { return a.x * b.y - a.y * b.x; }

constexpr Index kNone = kInvalidIndex;
constexpr int kPatience = 3;
constexpr int kMostFailures = 32;  // of one sheet, after which it takes no others

/// A chart with its own vertices: where the surface is cut, the two sides have different ones.
struct Sheet {
    std::vector<Index> triangles;
    std::vector<std::array<Index, 3>> corner;  // own vertex per triangle corner
    std::vector<P2> uv;                        // per own vertex
    double perimeter = 0, w = 0, h = 0;
    uint64_t id = 0;   // unique over the whole run, for remembering failed joins
    int failures = 0;  // joins that failed while this was the larger side
};

/// The triangle in its own plane, and how stiff each edge is.
struct RestShape {
    P2 at[3];
    double weight[3] = {0, 0, 0};  // of the edge from corner k to k+1
    bool solid = false;            // has an area; others follow their neighbours and are not judged
};

class Unwrapper {
public:
    Unwrapper(const Mesh& mesh, double maxStretch, bool separateByMaterial) : mesh_(mesh), limit_(maxStretch) {
        const Index n = mesh.triangleCount();
        rest_.resize(n);
        for (Index t = 0; t < n; ++t) rest_[t] = restShape(t);

        // Across an edge lies another triangle only when exactly two use it, in opposite directions.
        const bool byMaterial = separateByMaterial && mesh.materials.size() == n;
        opposite_.assign(size_t(n) * 3, kNone);
        std::unordered_map<uint64_t, std::array<Index, 3>> edges;  // looked up, never iterated
        edges.reserve(size_t(n) * 3 / 2 + 1);
        for (Index h = 0; h < n * 3; ++h) {
            auto& e = edges.try_emplace(key(from(h), to(h)), std::array<Index, 3>{0, kNone, kNone}).first->second;
            if (e[0] < 2) e[1 + e[0]] = h;
            ++e[0];
        }
        for (Index h = 0; h < n * 3; ++h) {
            const auto& e = edges.find(key(from(h), to(h)))->second;
            if (e[0] != 2) continue;
            const Index o = e[1] == h ? e[2] : e[1];
            if (from(o) != to(h)) continue;
            if (byMaterial && mesh.materials[h / 3] != mesh.materials[o / 3]) continue;
            opposite_[h] = o;
        }
        for (Index t = 0; t < n; ++t) totalArea_ += 0.5 * std::fabs(cross(rest_[t].at[1] - rest_[t].at[0], rest_[t].at[2] - rest_[t].at[0]));
        owner_.assign(n, kNone);
        slot_.assign(n, 0);
    }

    std::vector<FlatChart> run(std::vector<FlatChart> input) {
        platform::ThreadPool pool(platform::hardwareThreads());
        // 1. Every chart on its own: relaxed, and taken apart while it covers itself.
        std::vector<std::vector<Sheet>> pieces(input.size());
        pool.parallelFor(input.size(), 1, [&](uint64_t begin, uint64_t end) {
            for (uint64_t i = begin; i < end; ++i) settle(std::move(input[i]), pieces[i]);
        });
        for (auto& group : pieces) {
            for (Sheet& s : group) add(std::move(s), Index(sheets_.size()));
        }

        // 2. Rounds of joins. The best pairs that do not share a chart are tried at the same time.
        std::unordered_set<uint64_t> failed;
        for (;;) {
            std::vector<Join> joins = candidates(pool, failed);
            if (joins.empty()) break;
            pool.parallelFor(joins.size(), 1, [&](uint64_t begin, uint64_t end) {
                for (uint64_t i = begin; i < end; ++i) grow(joins[i], 0, joins[i].arms.size());
            });
            for (Join& j : joins) {
                const Sheet& hub = sheets_[j.hub];
                for (const Arm& arm : j.arms) {
                    if (arm.state == Arm::joined) sheets_[arm.sheet] = Sheet{};
                    if (arm.state == Arm::refused) failed.insert(key(hub.id, sheets_[arm.sheet].id));
                }
                // A sheet that hardly grew is the same as far as failed joins are concerned.
                const bool same = j.result.triangles.size() < hub.triangles.size() + hub.triangles.size() / 8;
                const uint64_t id = hub.id;
                const int failures = hub.failures + j.failures;
                const bool grew = !j.result.triangles.empty();
                if (grew) add(std::move(j.result), j.hub);
                if (same || !grew) {
                    sheets_[j.hub].id = id;
                    sheets_[j.hub].failures = failures;
                }
            }
        }

        std::vector<FlatChart> out;
        for (const Sheet& s : sheets_) {
            if (s.triangles.empty()) continue;
            FlatChart c;
            c.triangles = s.triangles;
            c.uv.reserve(s.triangles.size() * 3);
            for (const auto& corner : s.corner) {
                for (Index v : corner) c.uv.push_back({Real(s.uv[v].x), Real(s.uv[v].y)});
            }
            out.push_back(std::move(c));
        }
        return out;
    }

private:
    struct Pair {
        Index a, b;
        double score;
        std::vector<Index> seam;  // half-edges of `a` along the longest common border, in order
    };
    struct Arm {
        Index sheet;
        std::vector<Index> seam;  // half-edges of the hub
        enum { untried, joined, refused } state = untried;
    };
    /// A sheet and the smaller ones to glue to it. A large one takes many at a time: one by one, each would
    /// cost a look at all of it.
    struct Join {
        Index hub;
        std::vector<Arm> arms;
        Sheet result;      // empty while nothing is joined
        int failures = 0;  // attempts, of one arm or several; each costs a look at the whole hub
    };

    const Mesh& mesh_;
    double limit_;
    double totalArea_ = 0;
    std::vector<RestShape> rest_;
    std::vector<Index> opposite_;  // per half-edge 3 * triangle + corner
    std::vector<Sheet> sheets_;
    std::vector<Index> owner_, slot_;  // per triangle: its sheet, and its place there
    uint64_t nextId_ = 1;

    Index from(Index h) const { return mesh_.indices[h]; }
    Index to(Index h) const { return mesh_.indices[h / 3 * 3 + (h % 3 + 1) % 3]; }
    static uint64_t key(uint64_t a, uint64_t b) { return a < b ? (a << 32) | b : (b << 32) | a; }

    RestShape restShape(Index t) const {
        RestShape r;
        const Vec3 a = mesh_.positions[mesh_.indices[t * 3]], b = mesh_.positions[mesh_.indices[t * 3 + 1]],
                   c = mesh_.positions[mesh_.indices[t * 3 + 2]];
        const double ab[3] = {double(b.x) - a.x, double(b.y) - a.y, double(b.z) - a.z}, ac[3] = {double(c.x) - a.x, double(c.y) - a.y, double(c.z) - a.z};
        auto dot3 = [](const double* p, const double* q) { return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]; };
        const double n[3] = {ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0]};
        const double len = std::sqrt(dot3(ab, ab)), twice = std::sqrt(dot3(n, n));
        r.solid = twice > 1e-6 * (dot3(ab, ab) + dot3(ac, ac));  // below that, its height is rounding
        r.at[1] = {len, 0};
        // A flat one keeps the order of its corners along the line, or it would pull its neighbours into a fold.
        if (len > 0) r.at[2] = {dot3(ac, ab) / len, r.solid ? twice / len : 0};
        else r.at[2] = {std::sqrt(dot3(ac, ac)), 0};
        for (int k = 0; k < 3; ++k) {  // the cotangent of the angle opposite the edge, kept positive
            const P2 o = r.at[(k + 2) % 3], p = r.at[k] - o, q = r.at[(k + 1) % 3] - o;
            const double area = cross(p, q);
            r.weight[k] = r.solid ? std::clamp(dot(p, q) / area, 0.05, 20.0) : 0.05;
        }
        return r;
    }

    void add(Sheet s, Index place) {
        s.id = nextId_++;
        if (place == sheets_.size()) sheets_.emplace_back();
        for (Index i = 0; i < s.triangles.size(); ++i) {
            owner_[s.triangles[i]] = place;
            slot_[s.triangles[i]] = i;
        }
        sheets_[place] = std::move(s);
    }

    /// Own vertices for a set of triangles that is glued along all of its inner edges.
    Sheet sheetOf(const FlatChart& chart) const {
        Sheet s;
        s.triangles = chart.triangles;
        const Index n = Index(s.triangles.size());
        std::unordered_map<Index, Index> place;
        place.reserve(n);
        for (Index i = 0; i < n; ++i) place.emplace(s.triangles[i], i);
        std::vector<Index> root(size_t(n) * 3);
        std::iota(root.begin(), root.end(), Index{0});
        auto find = [&](Index c) {
            while (root[c] != c) c = root[c] = root[root[c]];
            return c;
        };
        for (Index i = 0; i < n; ++i) {
            for (Index k = 0; k < 3; ++k) {
                const Index o = opposite_[s.triangles[i] * 3 + k];
                if (o == kNone) continue;
                const auto it = place.find(o / 3);
                if (it == place.end()) continue;
                const Index j = it->second, m = o % 3;
                root[find(i * 3 + k)] = find(j * 3 + (m + 1) % 3);
                root[find(i * 3 + (k + 1) % 3)] = find(j * 3 + m);
            }
        }
        std::vector<Index> number(size_t(n) * 3, kNone);
        s.corner.resize(n);
        for (Index c = 0; c < n * 3; ++c) {
            Index& v = number[find(c)];
            if (v == kNone) {
                v = Index(s.uv.size());
                s.uv.push_back({double(chart.uv[c].x), double(chart.uv[c].y)});
            }
            s.corner[c / 3][c % 3] = v;
        }
        return s;
    }

    /// Factor that gives the sheet the area of the surface it shows, so that all charts have one scale.
    double trueSize(const Sheet& s) const {
        double flat = 0, real = 0;
        for (size_t i = 0; i < s.triangles.size(); ++i) {
            flat += cross(s.uv[s.corner[i][1]] - s.uv[s.corner[i][0]], s.uv[s.corner[i][2]] - s.uv[s.corner[i][0]]);
            real += rest_[s.triangles[i]].at[1].x * rest_[s.triangles[i]].at[2].y;
        }
        return flat > 0 && real > 0 ? std::sqrt(real / flat) : 1;
    }

    /// Largest stretch of the sheet at its true size; infinite when a triangle is flipped or flattened.
    double stretchOf(const Sheet& s) const {
        const double size = trueSize(s);
        double worst = 0;
        for (size_t i = 0; i < s.triangles.size(); ++i) {
            const RestShape& r = rest_[s.triangles[i]];
            const P2 p = s.uv[s.corner[i][1]] - s.uv[s.corner[i][0]], q = s.uv[s.corner[i][2]] - s.uv[s.corner[i][0]];
            if (!r.solid) {  // has no stretch, but folding it would fold its neighbours over each other
                if (cross(p, q) < -1e-6 * (dot(p, p) + dot(q, q))) return std::numeric_limits<double>::infinity();
                continue;
            }
            const P2 a = p * (size / r.at[1].x), b = (q * size - a * r.at[2].x) * (1 / r.at[2].y);
            const double det = cross(a, b);
            if (!(det > 1e-6)) return std::numeric_limits<double>::infinity();
            const double sum = dot(a, a) + dot(b, b);
            worst = std::max(worst, 0.5 * (sum + sum / (det * det)) - 2);
        }
        return worst;
    }

    /// Moves the sheet towards the shape in which every triangle keeps its lengths, as far as `rounds`
    /// allow, and leaves it at the best state seen. Returns its stretch.
    double relax(Sheet& s, int rounds, double goodEnough) const {
        const size_t n = s.uv.size(), m = s.triangles.size();
        // The matrix, row by row in one array. Neighbours stay in order of first appearance, so that sums do
        // not depend on anything else.
        struct Entry {
            double weight;
            Index column;
        };
        std::vector<size_t> begin(n + 1, 0);
        auto forEdges = [&](auto&& fn) {
            for (size_t i = 0; i < m; ++i) {
                for (int k = 0; k < 3; ++k) {
                    const Index a = s.corner[i][size_t(k)], b = s.corner[i][size_t((k + 1) % 3)];
                    if (a != b) fn(a, b, rest_[s.triangles[i]].weight[k]);
                }
            }
        };
        forEdges([&](Index a, Index b, double) { ++begin[a + 1]; ++begin[b + 1]; });
        for (size_t v = 0; v < n; ++v) begin[v + 1] += begin[v];
        std::vector<size_t> end(begin.begin(), begin.end() - 1);
        std::vector<Entry> entry(begin[n]);
        std::vector<double> diagonal(n, 0.0);
        auto link = [&](Index a, Index b, double w) {
            diagonal[a] += w;
            for (size_t e = begin[a]; e < end[a]; ++e) {
                if (entry[e].column == b) { entry[e].weight += w; return; }
            }
            entry[end[a]++] = {w, b};
        };
        forEdges([&](Index a, Index b, double w) { link(a, b, w); link(b, a, w); });
        std::vector<P2> best = s.uv, rhs(n), r(n), z(n), p(n), q(n);
        double bestStretch = stretchOf(s);
        int idle = 0;  // rounds in a row that hardly helped
        for (int round = 0; round < rounds && bestStretch > goodEnough; ++round) {
            std::fill(rhs.begin(), rhs.end(), P2{});
            for (size_t i = 0; i < m; ++i) {  // the rotation that fits each triangle best
                const RestShape& t = rest_[s.triangles[i]];
                double c = 0, d = 0;
                for (int k = 0; k < 3; ++k) {
                    const P2 x = t.at[(k + 1) % 3] - t.at[k];
                    const P2 u = s.uv[s.corner[i][size_t((k + 1) % 3)]] - s.uv[s.corner[i][size_t(k)]];
                    c += t.weight[k] * dot(x, u);
                    d += t.weight[k] * cross(x, u);
                }
                const double len = std::sqrt(c * c + d * d);
                if (len > 0) { c /= len; d /= len; } else { c = 1; }
                for (int k = 0; k < 3; ++k) {
                    const P2 x = (t.at[(k + 1) % 3] - t.at[k]) * t.weight[k];
                    const P2 e{c * x.x - d * x.y, d * x.x + c * x.y};
                    const Index a = s.corner[i][size_t(k)], b = s.corner[i][size_t((k + 1) % 3)];
                    rhs[b] = rhs[b] + e;
                    rhs[a] = rhs[a] - e;
                }
            }
            // Conjugate gradients on both coordinates at once, from where the sheet is now.
            auto apply = [&](const std::vector<P2>& in, std::vector<P2>& out) {
                for (size_t i = 0; i < n; ++i) {
                    P2 sum = in[i] * diagonal[i];
                    for (size_t e = begin[i]; e < end[i]; ++e) sum = sum - in[entry[e].column] * entry[e].weight;
                    out[i] = sum;
                }
            };
            apply(s.uv, q);
            double rzx = 0, rzy = 0, start = 0;
            for (size_t i = 0; i < n; ++i) {
                r[i] = rhs[i] - q[i];
                z[i] = diagonal[i] > 0 ? r[i] * (1 / diagonal[i]) : P2{};
                p[i] = z[i];
                rzx += r[i].x * z[i].x;
                rzy += r[i].y * z[i].y;
            }
            start = rzx + rzy;
            for (int step = 0; step < 60 && rzx + rzy > 0.01 * start && start > 0; ++step) {
                apply(p, q);
                double pqx = 0, pqy = 0;
                for (size_t i = 0; i < n; ++i) { pqx += p[i].x * q[i].x; pqy += p[i].y * q[i].y; }
                const double ax = pqx > 0 ? rzx / pqx : 0, ay = pqy > 0 ? rzy / pqy : 0;
                double nx = 0, ny = 0;
                for (size_t i = 0; i < n; ++i) {
                    s.uv[i].x += ax * p[i].x;
                    s.uv[i].y += ay * p[i].y;
                    r[i].x -= ax * q[i].x;
                    r[i].y -= ay * q[i].y;
                    z[i] = diagonal[i] > 0 ? r[i] * (1 / diagonal[i]) : P2{};
                    nx += r[i].x * z[i].x;
                    ny += r[i].y * z[i].y;
                }
                const double bx = rzx > 0 ? nx / rzx : 0, by = rzy > 0 ? ny / rzy : 0;
                for (size_t i = 0; i < n; ++i) p[i] = {z[i].x + bx * p[i].x, z[i].y + by * p[i].y};
                rzx = nx;
                rzy = ny;
            }
            const double stretch = stretchOf(s);
            idle = stretch < 0.98 * bestStretch ? 0 : idle + 1;
            if (stretch < bestStretch) {
                bestStretch = stretch;
                best = s.uv;
            }
            if (idle == kPatience) break;
        }
        s.uv = std::move(best);
        return bestStretch;
    }

    /// Half-edges of the sheet that have nothing glued to them, as (triangle slot, corner).
    std::vector<std::pair<Index, Index>> borderOf(const Sheet& s) const {
        std::unordered_map<uint64_t, int> count;  // looked up, never iterated
        count.reserve(s.corner.size() * 3);
        for (const auto& c : s.corner) {
            for (size_t k = 0; k < 3; ++k) ++count[key(c[k], c[(k + 1) % 3])];
        }
        std::vector<std::pair<Index, Index>> border;
        for (Index i = 0; i < s.corner.size(); ++i) {
            for (Index k = 0; k < 3; ++k) {
                if (count[key(s.corner[i][k], s.corner[i][(k + 1) % 3])] == 1) border.push_back({i, k});
            }
        }
        return border;
    }

    static std::pair<P2, P2> boxOf(const std::array<P2, 3>& p) {
        return {{std::min({p[0].x, p[1].x, p[2].x}), std::min({p[0].y, p[1].y, p[2].y})},
                {std::max({p[0].x, p[1].x, p[2].x}), std::max({p[0].y, p[1].y, p[2].y})}};
    }
    /// For sheets with flat triangles, around which the border proves nothing: compares the others directly.
    bool solidsOverlap(const Sheet& s) const {
        std::vector<std::array<P2, 3>> tri;
        P2 lo{1e300, 1e300}, hi{-1e300, -1e300};
        double total = 0;
        for (size_t i = 0; i < s.triangles.size(); ++i) {
            const std::array<P2, 3> p{s.uv[s.corner[i][0]], s.uv[s.corner[i][1]], s.uv[s.corner[i][2]]};
            const P2 e = p[1] - p[0], f = p[2] - p[0];
            if (!(cross(e, f) > 1e-6 * (dot(e, e) + dot(f, f)))) continue;  // a line; stretchOf refuses flipped ones
            tri.push_back(p);
            const auto [least, most] = boxOf(p);
            lo = {std::min(lo.x, least.x), std::min(lo.y, least.y)};
            hi = {std::max(hi.x, most.x), std::max(hi.y, most.y)};
            total += std::max(most.x - least.x, most.y - least.y);
        }
        if (tri.empty()) return false;
        const double cell = std::max(total / double(tri.size()), std::max(hi.x - lo.x, hi.y - lo.y) / 1024);
        if (!(cell > 0)) return false;
        const Index nx = Index((hi.x - lo.x) / cell) + 1, ny = Index((hi.y - lo.y) / cell) + 1;
        std::vector<std::vector<Index>> grid(size_t(nx) * ny);
        auto apart = [](const std::array<P2, 3>& a, const std::array<P2, 3>& b) {  // by the line of an edge of a
            for (size_t k = 0; k < 3; ++k) {
                const P2 e = a[(k + 1) % 3] - a[k];
                const double margin = 1e-6 * dot(e, e);
                if (cross(e, b[0] - a[k]) <= margin && cross(e, b[1] - a[k]) <= margin && cross(e, b[2] - a[k]) <= margin) return true;
            }
            return false;
        };
        for (Index i = 0; i < tri.size(); ++i) {
            const auto& p = tri[i];
            const auto [least, most] = boxOf(p);
            const Index x0 = Index((least.x - lo.x) / cell), x1 = Index((most.x - lo.x) / cell);
            const Index y0 = Index((least.y - lo.y) / cell), y1 = Index((most.y - lo.y) / cell);
            for (Index y = y0; y <= std::min(y1, ny - 1); ++y) {
                for (Index x = x0; x <= std::min(x1, nx - 1); ++x) {
                    auto& here = grid[size_t(y) * nx + x];
                    for (Index o : here) {
                        if (!apart(p, tri[o]) && !apart(tri[o], p)) return true;
                    }
                    here.push_back(i);
                }
            }
        }
        return false;
    }

    /// Without flipped triangles, a sheet covers itself only if its border crosses itself, or if the
    /// triangles around a vertex go round more than once. `inside`: look at all vertices, not only the border.
    bool coversItself(const Sheet& s, bool inside = true) const {
        for (Index x : s.triangles) {
            if (!rest_[x].solid) return solidsOverlap(s);
        }
        struct Segment {
            Index a, b;
        };
        std::vector<Segment> seg;
        double total = 0;
        P2 lo{1e300, 1e300}, hi{-1e300, -1e300};
        for (const auto& [i, k] : borderOf(s)) {
            const Index a = s.corner[i][k], b = s.corner[i][(k + 1) % 3];
            seg.push_back({a, b});
            const P2 d = s.uv[b] - s.uv[a];
            total += std::sqrt(dot(d, d));
            for (const P2 p : {s.uv[a], s.uv[b]}) {
                lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)};
                hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
            }
        }
        std::vector<Index> toward(s.uv.size(), kNone);  // per vertex, the end of one edge that leaves it
        if (inside) {
            for (const auto& c : s.corner) {
                for (size_t k = 0; k < 3; ++k) toward[c[k]] = c[(k + 1) % 3];
            }
        }
        for (const Segment& e : seg) toward[e.a] = e.b;
        for (size_t i = 0; i < s.corner.size(); ++i) {
            const auto& c = s.corner[i];
            for (size_t k = 0; k < 3; ++k) {
                const Index to = toward[c[k]];
                if (to == kNone || c[(k + 1) % 3] == to) continue;
                const P2 o = s.uv[c[k]], d = s.uv[to] - o, e = s.uv[c[(k + 1) % 3]] - o;
                const P2 f = s.uv[c[(k + 2) % 3]] - o;
                const double after = cross(e, d), before = cross(d, f);
                if ((after > 0 || (after == 0 && dot(e, d) > 0)) && before > 0) {
                    return true;
                }
            }
        }
        const double span = std::max(hi.x - lo.x, hi.y - lo.y);
        const double cell = std::max(total / double(seg.size()), span / 1024);
        if (!(cell > 0)) return false;
        const Index nx = Index((hi.x - lo.x) / cell) + 1, ny = Index((hi.y - lo.y) / cell) + 1;
        std::vector<std::vector<Index>> grid(size_t(nx) * ny);
        auto crosses = [&](const Segment& e, const Segment& f) {
            if (e.a == f.a || e.a == f.b || e.b == f.a || e.b == f.b) return false;
            const P2 a = s.uv[e.a], b = s.uv[e.b], c = s.uv[f.a], d = s.uv[f.b];
            const double c1 = cross(b - a, c - a), c2 = cross(b - a, d - a), c3 = cross(d - c, a - c), c4 = cross(d - c, b - c);
            return (c1 > 0) != (c2 > 0) && (c3 > 0) != (c4 > 0);
        };
        for (Index e = 0; e < seg.size(); ++e) {
            const P2 a = s.uv[seg[e].a], b = s.uv[seg[e].b];
            const Index x0 = Index((std::min(a.x, b.x) - lo.x) / cell), x1 = std::min(nx - 1, Index((std::max(a.x, b.x) - lo.x) / cell));
            const Index y0 = Index((std::min(a.y, b.y) - lo.y) / cell), y1 = std::min(ny - 1, Index((std::max(a.y, b.y) - lo.y) / cell));
            for (Index y = y0; y <= y1; ++y) {
                for (Index x = x0; x <= x1; ++x) {
                    auto& here = grid[size_t(y) * nx + x];
                    for (Index f : here) {
                        if (crosses(seg[e], seg[f])) return true;
                    }
                    here.push_back(e);
                }
            }
        }
        return false;
    }

    /// Width and height of the tightest rectangle around the sheet, and the direction of its width.
    struct Frame {
        double w = 0, h = 0;
        P2 along{1, 0};
    };
    static Frame frameOf(const Sheet& s) {
        std::vector<P2> p = s.uv;
        std::sort(p.begin(), p.end(), [](P2 a, P2 b) { return a.x != b.x ? a.x < b.x : a.y < b.y; });
        std::vector<P2> hull(2 * p.size() + 1);
        size_t k = 0;
        for (size_t i = 0; i < p.size(); ++i) {
            while (k >= 2 && cross(hull[k - 1] - hull[k - 2], p[i] - hull[k - 2]) <= 0) --k;
            hull[k++] = p[i];
        }
        for (size_t i = p.size() - 1, low = k + 1; i-- > 0;) {
            while (k >= low && cross(hull[k - 1] - hull[k - 2], p[i] - hull[k - 2]) <= 0) --k;
            hull[k++] = p[i];
        }
        hull.resize(k);
        Frame best;
        double bestArea = std::numeric_limits<double>::infinity();
        for (size_t i = 0; i + 1 < hull.size(); ++i) {
            const P2 e = hull[i + 1] - hull[i];
            const double len = std::sqrt(dot(e, e));
            if (!(len > 0)) continue;
            const P2 u = e * (1 / len);
            double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
            for (const P2 q : hull) {
                const double x = dot(u, q), y = cross(u, q);
                x0 = std::min(x0, x); x1 = std::max(x1, x);
                y0 = std::min(y0, y); y1 = std::max(y1, y);
            }
            const double area = (x1 - x0) * (y1 - y0);
            if (area < bestArea * (1 - 1e-9)) {
                bestArea = area;
                best = {x1 - x0, y1 - y0, u};
            }
        }
        return best;
    }

    /// Measures the border and turns the sheet upright in its tightest rectangle, from (0, 0).
    void finish(Sheet& s) const {
        const double size = trueSize(s);
        for (P2& p : s.uv) p = p * size;
        s.perimeter = 0;
        for (const auto& [i, k] : borderOf(s)) {
            const P2 d = s.uv[s.corner[i][(k + 1) % 3]] - s.uv[s.corner[i][k]];
            s.perimeter += std::sqrt(dot(d, d));
        }
        const Frame f = frameOf(s);
        const P2 u = f.along;
        s.w = f.w;
        s.h = f.h;
        P2 lo{1e300, 1e300};
        for (P2& p : s.uv) {
            p = {dot(u, p), cross(u, p)};
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)};
        }
        for (P2& p : s.uv) p = p - lo;
    }

    /// Relaxes one chart; takes it apart in the middle while it flips or covers itself.
    void settle(FlatChart chart, std::vector<Sheet>& out) const {
        std::vector<FlatChart> todo = connectedParts(chart);
        while (!todo.empty()) {
            const FlatChart c = std::move(todo.back());
            todo.pop_back();
            Sheet s = sheetOf(c);
            if (c.triangles.size() == 1) s.uv.assign(rest_[c.triangles[0]].at, rest_[c.triangles[0]].at + 3);
            if (c.triangles.size() == 1 || (relax(s, 20, 0.005) <= limit_ && !coversItself(s))) {
                finish(s);
                out.push_back(std::move(s));
                continue;
            }
            auto halves = split(c);
            todo.push_back(std::move(halves.second));
            todo.push_back(std::move(halves.first));
        }
    }

    using Places = std::unordered_map<Index, Index>;
    static Places placesOf(const FlatChart& c) {
        Places place;
        place.reserve(c.triangles.size());
        for (Index i = 0; i < c.triangles.size(); ++i) place.emplace(c.triangles[i], i);
        return place;
    }
    /// Spreads the labels of the triangles in `queue` to everything connected to them. Returns the last
    /// triangle reached, one of the furthest.
    Index spread(const FlatChart& c, const Places& place, std::vector<Index> queue, std::vector<Index>& label) const {
        for (size_t head = 0; head < queue.size(); ++head) {
            const Index i = queue[head];
            for (Index k = 0; k < 3; ++k) {
                const Index o = opposite_[c.triangles[i] * 3 + k];
                if (o == kNone) continue;
                const auto it = place.find(o / 3);
                if (it == place.end() || label[it->second] != kNone) continue;
                label[it->second] = label[i];
                queue.push_back(it->second);
            }
        }
        return queue.back();
    }
    static void append(FlatChart& to, const FlatChart& from, Index i) {
        to.triangles.push_back(from.triangles[i]);
        for (Index k = 0; k < 3; ++k) to.uv.push_back(from.uv[i * 3 + k]);
    }

    std::vector<FlatChart> connectedParts(const FlatChart& c) const {
        const Places place = placesOf(c);
        std::vector<Index> label(c.triangles.size(), kNone);
        std::vector<FlatChart> parts;
        for (Index i = 0; i < c.triangles.size(); ++i) {
            if (label[i] == kNone) {
                label[i] = Index(parts.size());
                parts.emplace_back();
                spread(c, place, {i}, label);
            }
        }
        for (Index i = 0; i < c.triangles.size(); ++i) append(parts[label[i]], c, i);
        return parts;
    }

    /// Two connected halves, grown from two triangles that are far apart.
    std::pair<FlatChart, FlatChart> split(const FlatChart& c) const {
        const Index n = Index(c.triangles.size());
        const Places place = placesOf(c);
        auto walk = [&](std::vector<Index> queue, std::vector<Index>& label) { return spread(c, place, std::move(queue), label); };
        std::vector<Index> label(n, kNone);
        label[0] = 0;
        const Index one = walk({0}, label);
        label.assign(n, kNone);
        label[one] = 0;
        const Index two = walk({one}, label);
        label.assign(n, kNone);
        label[one] = 0;
        label[two] = 1;  // another one: a chart of two triangles or more is connected
        walk({one, two}, label);
        std::pair<FlatChart, FlatChart> halves;
        for (Index i = 0; i < n; ++i) {
            append(label[i] == 0 ? halves.first : halves.second, c, i);
        }
        return halves;
    }

    /// The joins worth trying: the best first, and no sheet in two of them.
    std::vector<Join> candidates(platform::ThreadPool& pool, const std::unordered_set<uint64_t>& failed) const {
        std::vector<std::vector<Pair>> perSheet(sheets_.size());
        pool.parallelFor(sheets_.size(), 4, [&](uint64_t begin, uint64_t end) {
            for (uint64_t a = begin; a < end; ++a) {
                if (!sheets_[a].triangles.empty()) pairsOf(Index(a), failed, perSheet[a]);
            }
        });
        std::vector<Pair> all;
        for (auto& list : perSheet) {
            for (Pair& j : list) all.push_back(std::move(j));
        }
        std::sort(all.begin(), all.end(), [](const Pair& x, const Pair& y) {
            return x.score != y.score ? x.score > y.score : (x.a != y.a ? x.a < y.a : x.b < y.b);
        });
        constexpr Index kArm = kNone - 1;
        std::vector<Index> role(sheets_.size(), kNone);  // free, an arm, or the hub of this join
        std::vector<Join> chosen;
        for (Pair& p : all) {
            if (sheets_[p.b].triangles.size() > sheets_[p.a].triangles.size()) {  // seen from the other side
                std::swap(p.a, p.b);
                std::reverse(p.seam.begin(), p.seam.end());
                for (Index& h : p.seam) h = opposite_[h];
            }
            const Sheet &hub = sheets_[p.a], &arm = sheets_[p.b];
            if (role[p.b] != kNone || role[p.a] == kArm || hub.failures >= kMostFailures) continue;
            if (role[p.a] == kNone) {
                role[p.a] = Index(chosen.size());
                chosen.push_back({p.a, {}, {}});
            } else if (hub.triangles.size() < 8 * arm.triangles.size()) {
                continue;
            }
            role[p.b] = kArm;
            chosen[role[p.a]].arms.push_back({p.b, std::move(p.seam)});
        }
        return chosen;
    }

    /// Pairs of sheet `a` with neighbours of a higher number.
    void pairsOf(Index a, const std::unordered_set<uint64_t>& failed, std::vector<Pair>& out) const {
        const Sheet& s = sheets_[a];
        struct Side {
            Index other, half;
        };
        std::vector<Side> sides;
        for (const auto& [i, k] : borderOf(s)) {
            const Index h = s.triangles[i] * 3 + k, o = opposite_[h];
            if (o != kNone && owner_[o / 3] > a) sides.push_back({owner_[o / 3], h});
        }
        std::stable_sort(sides.begin(), sides.end(), [](const Side& x, const Side& y) { return x.other < y.other; });
        for (size_t i = 0, n = 0; i < sides.size(); i += n) {
            for (n = 1; i + n < sides.size() && sides[i + n].other == sides[i].other;) ++n;
            const Index b = sides[i].other;
            if (failed.count(key(s.id, sheets_[b].id))) continue;
            std::vector<Index> halves;
            for (size_t k = 0; k < n; ++k) halves.push_back(sides[i + k].half);
            Pair p{a, b, 0, {}};
            const double length = longestSeam(halves, p.seam);
            p.score = length / std::min(s.perimeter, sheets_[b].perimeter);
            if (p.score > 0.08) out.push_back(std::move(p));  // shorter ones hardly save any seam
        }
    }

    Index ownVertex(Index half, bool end) const {
        const Sheet& s = sheets_[owner_[half / 3]];
        return s.corner[slot_[half / 3]][(half % 3 + (end ? 1 : 0)) % 3];
    }

    /// The longest run of `halves` that is connected on both sides. Gluing along one run keeps a sheet a
    /// sheet; a second run would close it to a tube.
    double longestSeam(const std::vector<Index>& halves, std::vector<Index>& seam) const {
        std::unordered_map<Index, Index> startingAt;  // own vertex of a -> half-edge
        for (Index h : halves) startingAt.emplace(ownVertex(h, false), h);
        auto next = [&](Index h) {
            const auto it = startingAt.find(ownVertex(h, true));
            if (it == startingAt.end()) return kNone;
            return ownVertex(opposite_[h], false) == ownVertex(opposite_[it->second], true) ? it->second : kNone;
        };
        std::unordered_set<Index> follows;
        for (Index h : halves) {
            if (const Index n = next(h); n != kNone) follows.insert(n);
        }
        double best = 0;
        auto tryFrom = [&](Index h) {
            std::vector<Index> run;
            double length = 0;
            for (Index g = h; g != kNone; g = next(g)) {
                if (!run.empty() && g == h) break;  // a closed loop
                run.push_back(g);
                length += double(distance(mesh_.positions[from(g)], mesh_.positions[to(g)]));
            }
            if (length > best) {
                best = length;
                seam = std::move(run);
            }
        };
        for (Index h : halves) {
            if (!follows.count(h)) tryFrom(h);
        }
        if (seam.empty() && !halves.empty()) tryFrom(halves.front());  // only loops
        return best;
    }

    /// Glues the arms from `first` to `last` to the hub: all at once, or else each half of them.
    void grow(Join& j, size_t first, size_t last) const {
        if (sheets_[j.hub].failures + j.failures >= kMostFailures) return;
        Sheet s = glued(j.result.triangles.empty() ? sheets_[j.hub] : j.result, j, first, last);
        if (!s.triangles.empty()) {
            j.result = std::move(s);
            for (size_t i = first; i < last; ++i) j.arms[i].state = Arm::joined;
            return;
        }
        ++j.failures;
        if (last - first == 1) {
            j.arms[first].state = Arm::refused;
        } else {
            const size_t middle = first + (last - first) / 2;
            grow(j, first, middle);
            grow(j, middle, last);
        }
    }

    /// `base`, which starts with the vertices of the hub, and some arms as one sheet. Empty when that is not
    /// good enough.
    Sheet glued(const Sheet& base, const Join& j, size_t first, size_t last) const {
        Sheet s = base;
        double apart = base.w * base.h, longest = std::max(base.w, base.h);
        for (size_t i = first; i < last; ++i) {
            const Sheet& b = sheets_[j.arms[i].sheet];
            apart += b.w * b.h;
            longest = std::max({longest, b.w, b.h});
            if (!place(s, b, j.arms[i].seam)) return {};
        }
        // A long sheet forces the scale of the whole atlas down; a sprawling one wastes its rectangle.
        longest = std::max(longest, 1.3 * std::sqrt(totalArea_));
        auto fits = [&] {
            const Frame f = frameOf(s);
            return std::max(f.w, f.h) <= longest && f.w * f.h <= 1.15 * apart;
        };
        if (!fits() || coversItself(s, false)) return {};  // relaxing hardly ever mends these, and it takes the time
        if (relax(s, 30, 0.5 * limit_) > limit_ || !fits() || coversItself(s)) return {};
        finish(s);
        return s;
    }

    /// Lays b against s along the seam and makes it part of s.
    bool place(Sheet& s, const Sheet& b, const std::vector<Index>& seam) const {
        // Pairs of vertices that become one: along the seam, b runs the other way.
        std::vector<std::pair<Index, Index>> pairs;
        for (Index h : seam) pairs.push_back({ownVertex(h, false), ownVertex(opposite_[h], true)});
        pairs.push_back({ownVertex(seam.back(), true), ownVertex(opposite_[seam.back()], false)});

        P2 ca, cb;  // the rotation and shift that fit the seam best
        for (const auto& [x, y] : pairs) { ca = ca + s.uv[x]; cb = cb + b.uv[y]; }
        ca = ca * (1.0 / double(pairs.size()));
        cb = cb * (1.0 / double(pairs.size()));
        double c = 0, d = 0;
        for (const auto& [x, y] : pairs) {
            c += dot(b.uv[y] - cb, s.uv[x] - ca);
            d += cross(b.uv[y] - cb, s.uv[x] - ca);
        }
        const double len = std::sqrt(c * c + d * d);
        if (!(len > 0)) return false;
        c /= len;
        d /= len;

        std::vector<Index> number(b.uv.size(), kNone);
        for (const auto& [x, y] : pairs) {
            if (number[y] == kNone) number[y] = x;  // else: the closing vertex of a loop
        }
        for (Index v = 0; v < b.uv.size(); ++v) {
            const P2 p = b.uv[v] - cb;
            const P2 placed = P2{c * p.x - d * p.y, d * p.x + c * p.y} + ca;
            if (number[v] == kNone) {
                number[v] = Index(s.uv.size());
                s.uv.push_back(placed);
            } else {
                s.uv[number[v]] = (s.uv[number[v]] + placed) * 0.5;
            }
        }
        s.triangles.insert(s.triangles.end(), b.triangles.begin(), b.triangles.end());
        for (const auto& t : b.corner) s.corner.push_back({number[t[0]], number[t[1]], number[t[2]]});
        return true;
    }
};

}  // namespace

std::vector<FlatChart> refineCharts(const Mesh& mesh, std::vector<FlatChart> charts, Real maxStretch, bool separateByMaterial) {
    return Unwrapper(mesh, double(maxStretch), separateByMaterial).run(std::move(charts));
}

}  // namespace optima
