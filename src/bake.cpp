// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/bake.h"
#include "optima/fpmath.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <vector>

#include "optima/platform.h"

namespace optima {

// ---------------------------------------------------------------- MappingImage

void MappingImage::reset(uint32_t w, uint32_t h) {
    width = w;
    height = h;
    triangle.assign(size_t(w) * h, kInvalidIndex);
    bary.assign(size_t(w) * h * 2, Real(0));
}

size_t MappingImage::mappedCount() const {
    size_t n = 0;
    for (Index t : triangle) {
        if (t != kInvalidIndex) ++n;
    }
    return n;
}

Vec3 MappingImage::sourcePoint(const Mesh& source, uint32_t x, uint32_t y) const {
    if (x >= width || y >= height) return Vec3::zero();
    size_t idx = size_t(y) * width + x;
    Index t = triangle[idx];
    if (t == kInvalidIndex || t >= source.triangleCount()) return Vec3::zero();
    Real u = bary[idx * 2];
    Real v = bary[idx * 2 + 1];
    Real w = Real(1) - u - v;
    return source.positions[source.indices[t * 3]] * w +
           source.positions[source.indices[t * 3 + 1]] * u +
           source.positions[source.indices[t * 3 + 2]] * v;
}

void MappingImage::sampleSource(const Mesh& source, int attribute, uint32_t x, uint32_t y, Real* out) const {
    if (!out || attribute < 0 || size_t(attribute) >= source.corner.size()) return;
    const auto& attr = source.corner[attribute];
    if (x >= width || y >= height) {
        for (uint32_t d = 0; d < attr.dim; ++d) out[d] = Real(0);
        return;
    }
    size_t idx = size_t(y) * width + x;
    Index t = triangle[idx];
    if (t == kInvalidIndex || t >= source.triangleCount()) {
        for (uint32_t d = 0; d < attr.dim; ++d) out[d] = Real(0);
        return;
    }
    Real u = bary[idx * 2];
    Real v = bary[idx * 2 + 1];
    Real w = Real(1) - u - v;
    const Real* a0 = attr.at(t, 0);
    const Real* a1 = attr.at(t, 1);
    const Real* a2 = attr.at(t, 2);
    for (uint32_t d = 0; d < attr.dim; ++d) {
        out[d] = w * a0[d] + u * a1[d] + v * a2[d];
    }
}

namespace {

inline Real edgeFn(Vec2 a, Vec2 b, Vec2 p) {
    return (p.x - a.x) * (b.y - a.y) - (p.y - a.y) * (b.x - a.x);
}

inline Real linearToSRGB(Real c) {
    c = std::clamp(c, Real(0), Real(1));
    return c <= Real(0.0031308) ? c * Real(12.92) : Real(1.055) * fp::pow(c, Real(1.0 / 2.4)) - Real(0.055);
}

inline Real srgbToLinear(Real c) {
    c = std::clamp(c, Real(0), Real(1));
    return c <= Real(0.04045) ? c / Real(12.92) : fp::pow((c + Real(0.055)) / Real(1.055), Real(2.4));
}

struct ProcTriUv {
    Index tri;
    Vec2 uv0, uv1, uv2;
    int minX, maxX, minY, maxY;
};

void buildUvRasterList(const Mesh& processed, uint32_t w, uint32_t h, std::vector<ProcTriUv>& out) {
    out.clear();
    int uvIdx = processed.findAttribute(attr::kUv);
    if (uvIdx < 0 || processed.corner[uvIdx].dim < 2) return;
    const auto& uvAttr = processed.corner[uvIdx];
    const Index tCount = processed.triangleCount();
    out.reserve(tCount);

    for (Index t = 0; t < tCount; ++t) {
        const Real* p0 = uvAttr.at(t, 0);
        const Real* p1 = uvAttr.at(t, 1);
        const Real* p2 = uvAttr.at(t, 2);
        Vec2 uv0{p0[0] * Real(w), p0[1] * Real(h)};
        Vec2 uv1{p1[0] * Real(w), p1[1] * Real(h)};
        Vec2 uv2{p2[0] * Real(w), p2[1] * Real(h)};
        Real area2 = edgeFn(uv0, uv1, uv2);
        if (std::fabs(area2) <= Real(1e-8)) continue;
        int mnX = std::clamp(int(std::floor(std::min({uv0.x, uv1.x, uv2.x}))), 0, int(w) - 1);
        int mxX = std::clamp(int(std::ceil(std::max({uv0.x, uv1.x, uv2.x}))), 0, int(w) - 1);
        int mnY = std::clamp(int(std::floor(std::min({uv0.y, uv1.y, uv2.y}))), 0, int(h) - 1);
        int mxY = std::clamp(int(std::ceil(std::max({uv0.y, uv1.y, uv2.y}))), 0, int(h) - 1);
        out.push_back({t, uv0, uv1, uv2, mnX, mxX, mnY, mxY});
    }
}

bool pointInTriUv(Vec2 p, Vec2 uv0, Vec2 uv1, Vec2 uv2, Real& u, Real& v) {
    Real area = edgeFn(uv0, uv1, uv2);
    if (std::fabs(area) <= Real(1e-10)) return false;
    Real w0 = edgeFn(uv1, uv2, p) / area;
    Real w1 = edgeFn(uv2, uv0, p) / area;
    Real w2 = Real(1) - w0 - w1;
    constexpr Real kEps = Real(-1e-4);
    if (w0 >= kEps && w1 >= kEps && w2 >= kEps) {
        u = std::clamp(w1, Real(0), Real(1));
        v = std::clamp(w2, Real(0), Real(1) - u);
        return true;
    }
    return false;
}

/// The "normal" attribute inside triangle `t` at barycentric (u, v), or `flat` where there is none.
Vec3 normalAt(const Mesh& mesh, int normalIndex, Index t, Real u, Real v, Vec3 flat) {
    if (normalIndex < 0 || mesh.corner[size_t(normalIndex)].dim != 3) return flat;
    const CornerAttribute& a = mesh.corner[size_t(normalIndex)];
    const Real* n0 = a.at(t, 0);
    const Real* n1 = a.at(t, 1);
    const Real* n2 = a.at(t, 2);
    const Real w = Real(1) - u - v;
    const Vec3 n{w * n0[0] + u * n1[0] + v * n2[0], w * n0[1] + u * n1[1] + v * n2[1], w * n0[2] + u * n1[2] + v * n2[2]};
    return dot(n, n) > Real(1e-12) ? normalize(n) : flat;
}

/// Distance to move past a surface so that a ray does not meet it again: small next to the model, but not
/// lost in the precision of its coordinates.
Real stepPast(const Mesh& mesh) {
    const AABB b = mesh.bounds();
    Real largest = Real(0);
    for (int k = 0; k < 3; ++k) largest = std::max({largest, std::fabs(b.mn[k]), std::fabs(b.mx[k])});
    return std::max(Real(1e-5) * b.diagonal(), Real(4) * std::numeric_limits<Real>::epsilon() * largest);
}

/// Calls `fn(x, y, triangle, u, v)` for every texel whose centre lies in a triangle of the atlas of
/// `mesh`. Bands of rows run in parallel, so `fn` may write to its own texel only.
template <class Fn>
void forEachAtlasTexel(const Mesh& mesh, uint32_t width, uint32_t height, Fn&& fn) {
    std::vector<ProcTriUv> tris;
    buildUvRasterList(mesh, width, height, tris);
    const uint32_t bandH = 16, numBands = (height + bandH - 1) / bandH;
    std::vector<std::vector<size_t>> bands(numBands);
    for (size_t i = 0; i < tris.size(); ++i) {
        for (uint32_t b = uint32_t(tris[i].minY) / bandH; b <= uint32_t(tris[i].maxY) / bandH && b < numBands; ++b) {
            bands[b].push_back(i);
        }
    }
    platform::ThreadPool pool(platform::hardwareThreads());
    pool.parallelRegions(numBands, [&](uint32_t b) {
        for (size_t ti : bands[b]) {
            const ProcTriUv& pt = tris[ti];
            const int y0 = std::max(pt.minY, int(b * bandH)), y1 = std::min({pt.maxY, int(b * bandH + bandH) - 1, int(height) - 1});
            for (int y = y0; y <= y1; ++y) {
                for (int x = pt.minX; x <= pt.maxX; ++x) {
                    Real u = 0, v = 0;
                    if (pointInTriUv({Real(x) + Real(0.5), Real(y) + Real(0.5)}, pt.uv0, pt.uv1, pt.uv2, u, v)) {
                        fn(uint32_t(x), uint32_t(y), pt.tri, u, v);
                    }
                }
            }
        }
    });
}

}  // namespace

void buildMappingImage(const Mesh& processed, const Mesh& source, const MeshQuery& sourceQuery,
                       const MappingSettings& settings, MappingImage& mapping) {
    if (mapping.width == 0 || mapping.height == 0) return;
    mapping.reset(mapping.width, mapping.height);
    if (processed.empty() || source.empty() || sourceQuery.empty()) return;

    std::vector<ProcTriUv> tris;
    buildUvRasterList(processed, mapping.width, mapping.height, tris);
    if (tris.empty()) return;

    // Bin triangles by horizontal scanline band so worker threads write disjoint rows lock-free.
    const uint32_t bandH = 16;
    const uint32_t numBands = (mapping.height + bandH - 1) / bandH;
    std::vector<std::vector<size_t>> bands(numBands);
    for (size_t i = 0; i < tris.size(); ++i) {
        uint32_t b0 = uint32_t(tris[i].minY) / bandH;
        uint32_t b1 = uint32_t(tris[i].maxY) / bandH;
        for (uint32_t b = b0; b <= b1 && b < numBands; ++b) bands[b].push_back(i);
    }

    const int normIdx = processed.findAttribute(attr::kNormal);
    const Real diag = std::max(source.bounds().diagonal(), Real(1e-6));
    const Real searchDist = settings.searchDistance > Real(0) ? settings.searchDistance : Real(0.15) * diag;
    const uint32_t ss = std::clamp<uint32_t>(settings.supersample, 1, 4);
    const Real step = stepPast(source);

    platform::ThreadPool pool(platform::hardwareThreads());
    pool.parallelRegions(numBands, [&](uint32_t b) {
        const uint32_t yBegin = b * bandH;
        const uint32_t yEnd = std::min(mapping.height, yBegin + bandH);
        for (size_t ti : bands[b]) {
            const ProcTriUv& pt = tris[ti];
            const Index t = pt.tri;
            const Vec3& p0 = processed.positions[processed.indices[t * 3]];
            const Vec3& p1 = processed.positions[processed.indices[t * 3 + 1]];
            const Vec3& p2 = processed.positions[processed.indices[t * 3 + 2]];
            Vec3 fn = normalize(triangleNormal(p0, p1, p2));

            int y0 = std::max(pt.minY, int(yBegin));
            int y1 = std::min(pt.maxY, int(yEnd) - 1);
            for (int y = y0; y <= y1; ++y) {
                for (int x = pt.minX; x <= pt.maxX; ++x) {
                    size_t idx = size_t(y) * mapping.width + size_t(x);
                    if (mapping.triangle[idx] != kInvalidIndex) continue;

                    // Try center first, then sub-texel grid if supersample > 1.
                    Real u = 0, v = 0;
                    bool hit = pointInTriUv({Real(x) + Real(0.5), Real(y) + Real(0.5)},
                                            pt.uv0, pt.uv1, pt.uv2, u, v);
                    if (!hit && ss > 1) {
                        for (uint32_t sy = 0; sy < ss && !hit; ++sy) {
                            for (uint32_t sx = 0; sx < ss && !hit; ++sx) {
                                Vec2 sp{Real(x) + (Real(sx) + Real(0.5)) / Real(ss),
                                        Real(y) + (Real(sy) + Real(0.5)) / Real(ss)};
                                hit = pointInTriUv(sp, pt.uv0, pt.uv1, pt.uv2, u, v);
                            }
                        }
                    }
                    if (!hit) continue;

                    Real w = Real(1) - u - v;
                    Vec3 pos = p0 * w + p1 * u + p2 * v;
                    Vec3 nrm = fn;
                    if (normIdx >= 0 && processed.corner[normIdx].dim == 3) {
                        const Real* n0 = processed.corner[normIdx].at(t, 0);
                        const Real* n1 = processed.corner[normIdx].at(t, 1);
                        const Real* n2 = processed.corner[normIdx].at(t, 2);
                        Vec3 interp{w * n0[0] + u * n1[0] + v * n2[0],
                                    w * n0[1] + u * n1[1] + v * n2[1],
                                    w * n0[2] + u * n1[2] + v * n2[2]};
                        if (dot(interp, interp) > Real(1e-12)) nrm = normalize(interp);
                    }

                    Index srcTri = kInvalidIndex;
                    Real su = 0, sv = 0;
                    const Real closest = sourceQuery.closestPoint(pos, srcTri, su, sv, searchDist);
                    if (settings.projection == ProjectionMode::Raycast && srcTri != kInvalidIndex) {
                        // The nearest surface along the normal, to either side, that faces the same way. A
                        // hit much further away than the nearest point belongs to something else.
                        Real reach = std::min(searchDist, Real(4) * closest + step);
                        for (const Vec3 dir : {-nrm, nrm}) {
                            Vec3 from = pos - dir * step;
                            Real gone = -step;
                            while (gone < reach) {
                                SurfaceHit hit;
                                hit.t = reach - gone;
                                if (!sourceQuery.raycast(from, dir, hit)) break;
                                gone += hit.t;
                                const Index* c = &source.indices[size_t(hit.triangle) * 3];
                                if (dot(triangleNormal(source.positions[c[0]], source.positions[c[1]], source.positions[c[2]]), nrm) > Real(0)) {
                                    reach = std::fabs(gone);
                                    srcTri = hit.triangle;
                                    su = hit.u;
                                    sv = hit.v;
                                    break;
                                }
                                from = from + dir * (hit.t + step);
                                gone += step;
                            }
                        }
                    }
                    if (srcTri != kInvalidIndex) {
                        mapping.triangle[idx] = srcTri;
                        mapping.bary[idx * 2] = su;
                        mapping.bary[idx * 2 + 1] = sv;
                    }
                }
            }
        }
    });
}

void buildMappingImageFromOrigin(const Mesh& processed, const std::vector<Index>& origin, const Mesh& source,
                                 const MappingSettings& settings, MappingImage& mapping) {
    Mesh proxy = processed;
    for (Index v = 0; v < proxy.vertexCount() && v < origin.size(); ++v) {
        if (origin[v] < source.vertexCount()) proxy.positions[v] = source.positions[origin[v]];
    }
    MeshQuery query;
    query.build(source);
    buildMappingImage(proxy, source, query, settings, mapping);
}

// ---------------------------------------------------------------- Tangent frames & dilation/fill

bool triangleTangentFrame(Vec3 p0, Vec3 p1, Vec3 p2, Vec2 uv0, Vec2 uv1, Vec2 uv2, Vec3& tangent, Vec3& bitangent) {
    Vec3 e1 = p1 - p0;
    Vec3 e2 = p2 - p0;
    Real du1 = uv1.x - uv0.x, dv1 = uv1.y - uv0.y;
    Real du2 = uv2.x - uv0.x, dv2 = uv2.y - uv0.y;
    Real det = du1 * dv2 - du2 * dv1;
    if (std::fabs(det) <= Real(1e-12)) return false;

    Real invDet = Real(1) / det;
    Vec3 t = (e1 * dv2 - e2 * dv1) * invDet;
    Vec3 b = (e2 * du1 - e1 * du2) * invDet;
    Vec3 n = normalize(cross(e1, e2));
    if (dot(n, n) < Real(0.5)) return false;

    // Gram-Schmidt orthonormalise against face normal.
    t = normalize(t - n * dot(n, t));
    if (dot(t, t) < Real(0.5)) return false;
    Real handed = dot(cross(n, t), b) < Real(0) ? Real(-1) : Real(1);
    b = cross(n, t) * handed;
    tangent = t;
    bitangent = b;
    return true;
}

void dilateImage(Image& image, const MappingImage& mapping, uint32_t pixels) {
    if (pixels == 0 || image.empty() || image.width != mapping.width || image.height != mapping.height) return;
    const uint32_t w = image.width, h = image.height;
    std::vector<uint8_t> valid(size_t(w) * h, 0);
    for (size_t i = 0; i < valid.size(); ++i) valid[i] = (mapping.triangle[i] != kInvalidIndex) ? 1 : 0;

    std::vector<uint8_t> nextValid = valid;
    Image nextImg = image;
    Real acc[4], sample[4];
    const uint32_t ch = std::min<uint32_t>(image.channels, 4);

    for (uint32_t step = 0; step < pixels; ++step) {
        bool any = false;
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                size_t idx = size_t(y) * w + x;
                if (valid[idx]) continue;
                int cnt = 0;
                for (uint32_t c = 0; c < ch; ++c) acc[c] = Real(0);
                for (int dy = -1; dy <= 1; ++dy) {
                    int ny = int(y) + dy;
                    if (ny < 0 || ny >= int(h)) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        int nx = int(x) + dx;
                        if (nx < 0 || nx >= int(w)) continue;
                        if (valid[size_t(ny) * w + size_t(nx)]) {
                            image.texelClamped(nx, ny, sample);
                            for (uint32_t c = 0; c < ch; ++c) acc[c] += sample[c];
                            ++cnt;
                        }
                    }
                }
                if (cnt > 0) {
                    for (uint32_t c = 0; c < ch; ++c) acc[c] /= Real(cnt);
                    nextImg.setTexel(int(x), int(y), acc);
                    nextValid[idx] = 1;
                    any = true;
                }
            }
        }
        image = nextImg;
        valid = nextValid;
        if (!any) break;
    }
}

void fillUnmapped(Image& image, const MappingImage& mapping, FillMode mode) {
    if (mode == FillMode::None || image.empty() || image.width != mapping.width || image.height != mapping.height)
        return;
    const uint32_t w = image.width, h = image.height;
    const size_t n = size_t(w) * h;
    std::vector<int32_t> dist(n, -1);
    std::queue<uint32_t> q;
    for (size_t i = 0; i < n; ++i) {
        if (mapping.triangle[i] != kInvalidIndex) {
            dist[i] = 0;
            q.push(static_cast<uint32_t>(i));
        }
    }
    if (q.empty()) return;

    const uint32_t ch = std::min<uint32_t>(image.channels, 4);
    static constexpr int kDx[4] = {-1, 1, 0, 0};
    static constexpr int kDy[4] = {0, 0, -1, 1};
    Real acc[4], samp[4];

    while (!q.empty()) {
        uint32_t cur = q.front();
        q.pop();
        int x = int(cur % w);
        int y = int(cur / w);
        int d = dist[cur];
        for (int k = 0; k < 4; ++k) {
            int nx = x + kDx[k], ny = y + kDy[k];
            if (nx < 0 || ny < 0 || nx >= int(w) || ny >= int(h)) continue;
            size_t ni = size_t(ny) * w + size_t(nx);
            if (dist[ni] >= 0) continue;
            dist[ni] = d + 1;
            if (mode == FillMode::Nearest) {
                image.texelClamped(x, y, samp);
                image.setTexel(nx, ny, samp);
            } else {
                int cnt = 0;
                for (uint32_t c = 0; c < ch; ++c) acc[c] = Real(0);
                for (int m = 0; m < 4; ++m) {
                    int bx = nx + kDx[m], by = ny + kDy[m];
                    if (bx < 0 || by < 0 || bx >= int(w) || by >= int(h)) continue;
                    size_t bi = size_t(by) * w + size_t(bx);
                    if (dist[bi] >= 0 && dist[bi] <= d) {
                        image.texelClamped(bx, by, samp);
                        for (uint32_t c = 0; c < ch; ++c) acc[c] += samp[c];
                        ++cnt;
                    }
                }
                if (cnt > 0) {
                    for (uint32_t c = 0; c < ch; ++c) acc[c] /= Real(cnt);
                    image.setTexel(nx, ny, acc);
                }
            }
            q.push(static_cast<uint32_t>(ni));
        }
    }
}

// ---------------------------------------------------------------- Bakers

bool bakeColor(const Mesh& source, const Image& texture, const MappingImage& mapping, const BakeSettings& settings,
               Image& out) {
    if (mapping.width == 0 || mapping.height == 0 || texture.empty()) return false;
    const int uvIdx = source.findAttribute(attr::kUv);
    if (uvIdx < 0 || source.corner[uvIdx].dim < 2) return false;

    out = Image(mapping.width, mapping.height, 4, Image::SampleType::UInt8);
    out.sRGB = settings.outputSRGB;

    platform::ThreadPool pool(platform::hardwareThreads());
    pool.parallelFor(mapping.height, 8, [&](uint64_t yBegin, uint64_t yEnd) {
        Real uv[2];
        Real tex[4];
        Real px[4];
        for (uint64_t y = yBegin; y < yEnd; ++y) {
            for (uint32_t x = 0; x < mapping.width; ++x) {
                if (!mapping.mapped(x, uint32_t(y))) continue;
                mapping.sampleSource(source, uvIdx, x, uint32_t(y), uv);
                for (int c = 0; c < 4; ++c) tex[c] = (c == 3) ? Real(1) : Real(0);
                texture.sampleBilinear(uv[0], uv[1], true, tex);
                if (texture.channels == 1) { tex[1] = tex[2] = tex[0]; tex[3] = Real(1); }
                else if (texture.channels == 3) { tex[3] = Real(1); }
                for (int c = 0; c < 3; ++c) {
                    Real lin = texture.sRGB ? srgbToLinear(tex[c]) : tex[c];
                    px[c] = settings.outputSRGB ? linearToSRGB(lin) : lin;
                }
                px[3] = tex[3];
                out.setTexel(int(x), int(y), px);
            }
        }
    });

    if (settings.dilation > 0) dilateImage(out, mapping, settings.dilation);
    if (settings.fill != FillMode::None) fillUnmapped(out, mapping, settings.fill);
    return true;
}

bool bakeNormals(const Mesh& source, const Mesh& processed, const MappingImage& mapping,
                 const BakeSettings& settings, Image& out) {
    if (mapping.width == 0 || mapping.height == 0 || source.empty() || processed.empty()) return false;
    out = Image(mapping.width, mapping.height, 4, Image::SampleType::UInt8);
    out.sRGB = false;
    // Initialise neutral tangent-space normal (0.5, 0.5, 1.0).
    const Real neutral[4] = {Real(0.5), Real(0.5), Real(1), Real(1)};
    for (uint32_t y = 0; y < mapping.height; ++y)
        for (uint32_t x = 0; x < mapping.width; ++x) out.setTexel(int(x), int(y), neutral);

    // Precompute per-triangle tangent frames for processed mesh.
    const int pUvIdx = processed.findAttribute(attr::kUv);
    const int pNormIdx = processed.findAttribute(attr::kNormal);
    const int sNormIdx = source.findAttribute(attr::kNormal);
    if (pUvIdx < 0 || processed.corner[pUvIdx].dim < 2) return false;

    const Index pTris = processed.triangleCount();
    std::vector<Vec3> triT(pTris, {1, 0, 0}), triB(pTris, {0, 1, 0}), triN(pTris, {0, 0, 1});
    for (Index t = 0; t < pTris; ++t) {
        const Vec3& p0 = processed.positions[processed.indices[t * 3]];
        const Vec3& p1 = processed.positions[processed.indices[t * 3 + 1]];
        const Vec3& p2 = processed.positions[processed.indices[t * 3 + 2]];
        const Real* u0 = processed.corner[pUvIdx].at(t, 0);
        const Real* u1 = processed.corner[pUvIdx].at(t, 1);
        const Real* u2 = processed.corner[pUvIdx].at(t, 2);
        Vec3 n = normalize(triangleNormal(p0, p1, p2));
        if (dot(n, n) < Real(0.5)) n = {0, 0, 1};
        triN[t] = n;
        Vec3 T, B;
        if (triangleTangentFrame(p0, p1, p2, {u0[0], u0[1]}, {u1[0], u1[1]}, {u2[0], u2[1]}, T, B)) {
            triT[t] = T;
            triB[t] = B;
        } else {
            Vec3 up = std::fabs(n.z) < Real(0.9) ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
            triT[t] = normalize(cross(up, n));
            triB[t] = cross(n, triT[t]);
        }
    }

    forEachAtlasTexel(processed, mapping.width, mapping.height, [&](uint32_t x, uint32_t y, Index t, Real pu, Real pv) {
        if (!mapping.mapped(x, y)) return;
        // Interpolate processed normal & orthonormalise tangent frame.
        const Vec3 N = normalAt(processed, pNormIdx, t, pu, pv, triN[t]);
        Vec3 T = normalize(triT[t] - N * dot(N, triT[t]));
        if (dot(T, T) < Real(0.5)) T = triT[t];
        Vec3 B = cross(N, T);
        if (dot(B, triB[t]) < Real(0)) B = -B;

        // Source world normal at mapped point.
        Vec3 sN;
        if (sNormIdx >= 0 && source.corner[sNormIdx].dim == 3) {
            Real sn[3];
            mapping.sampleSource(source, sNormIdx, x, y, sn);
            sN = normalize({sn[0], sn[1], sn[2]});
        } else {
            Index st = mapping.triangle[size_t(y) * mapping.width + x];
            sN = normalize(triangleNormal(source.positions[source.indices[st * 3]],
                                          source.positions[source.indices[st * 3 + 1]],
                                          source.positions[source.indices[st * 3 + 2]]));
        }
        if (dot(sN, sN) < Real(0.5)) sN = N;

        Vec3 ts = normalize({dot(sN, T), dot(sN, B), dot(sN, N)});
        // B follows +V, which points down in the image; green points up unless flipped.
        Real px[4] = {ts.x * Real(0.5) + Real(0.5),
                      (settings.flipGreen ? ts.y : -ts.y) * Real(0.5) + Real(0.5),
                      ts.z * Real(0.5) + Real(0.5), Real(1)};
        out.setTexel(int(x), int(y), px);
    });

    if (settings.dilation > 0) dilateImage(out, mapping, settings.dilation);
    if (settings.fill != FillMode::None) fillUnmapped(out, mapping, settings.fill);
    return true;
}

bool bakeDisplacement(const Mesh& source, const Mesh& processed, const MappingImage& mapping,
                      const BakeSettings& settings, Real& scale, Image& out) {
    if (mapping.width == 0 || mapping.height == 0 || source.empty() || processed.empty()) return false;
    if (processed.findAttribute(attr::kUv) < 0) return false;
    const int normals = processed.findAttribute(attr::kNormal);
    std::vector<Real> distance(size_t(mapping.width) * mapping.height, Real(0));
    MappingImage measured(mapping.width, mapping.height);  // texels that have a distance
    std::vector<Real> nearest(distance.size(), std::numeric_limits<Real>::infinity());
    const Real same = stepPast(source);
    forEachAtlasTexel(processed, mapping.width, mapping.height, [&](uint32_t x, uint32_t y, Index t, Real u, Real v) {
        if (!mapping.mapped(x, y)) return;
        const size_t texel = size_t(y) * mapping.width + x;
        const Vec3 a = processed.positions[processed.indices[t * 3]], b = processed.positions[processed.indices[t * 3 + 1]],
                   c = processed.positions[processed.indices[t * 3 + 2]];
        const Vec3 p = a * (Real(1) - u - v) + b * u + c * v;
        const Vec3 n = normalAt(processed, normals, t, u, v, normalize(triangleNormal(a, b, c)));
        const Vec3 d = mapping.sourcePoint(source, x, y) - p;
        // Of parts stacked on one texel, the one that was mapped; the first of equals, as in the mapping.
        if (length(d) + same >= nearest[texel]) return;
        nearest[texel] = length(d);
        measured.triangle[texel] = t;
        distance[texel] = dot(d, n);
    });
    if (!(scale > Real(0))) {
        scale = Real(0);
        for (Real d : distance) scale = std::max(scale, std::fabs(d));
        if (scale == Real(0)) scale = Real(1);  // the surfaces coincide: a map of zeros at any scale
    }
    out = Image(mapping.width, mapping.height, 1, Image::SampleType::UInt16);
    for (uint32_t y = 0; y < mapping.height; ++y) {
        for (uint32_t x = 0; x < mapping.width; ++x) {
            const Real value = std::clamp(Real(0.5) + Real(0.5) * distance[size_t(y) * mapping.width + x] / scale, Real(0), Real(1));
            out.setTexel(int(x), int(y), &value);
        }
    }
    if (settings.dilation > 0) dilateImage(out, measured, settings.dilation);
    if (settings.fill != FillMode::None) fillUnmapped(out, measured, settings.fill);
    return true;
}

bool bakeOpacity(const Mesh& source, const Image* texture, const MeshQuery& sourceQuery, const Mesh& processed,
                 uint32_t width, uint32_t height, Real searchDistance, const BakeSettings& settings, Image& out) {
    const int uvs = source.findAttribute(attr::kUv);
    if (width == 0 || height == 0 || source.empty() || processed.findAttribute(attr::kUv) < 0) return false;
    if (texture && (texture->empty() || uvs < 0)) return false;
    const Real diag = std::max(source.bounds().diagonal(), Real(1e-6));
    const Real reach = searchDistance > Real(0) ? searchDistance : Real(0.05) * diag;
    const Real step = std::max(stepPast(source), Real(4) * std::numeric_limits<Real>::epsilon() * reach);
    const int normals = processed.findAttribute(attr::kNormal);

    out = Image(width, height, 1, Image::SampleType::UInt8);
    MappingImage covered(width, height);  // texels that belong to a chart, whether or not anything is above them
    forEachAtlasTexel(processed, width, height, [&](uint32_t x, uint32_t y, Index t, Real u, Real v) {
        covered.triangle[size_t(y) * width + x] = t;
        const Vec3 a = processed.positions[processed.indices[t * 3]], b = processed.positions[processed.indices[t * 3 + 1]],
                   c = processed.positions[processed.indices[t * 3 + 2]];
        const Vec3 n = normalAt(processed, normals, t, u, v, normalize(triangleNormal(a, b, c)));
        Vec3 from = a * (Real(1) - u - v) + b * u + c * v + n * reach;
        Real left = Real(2) * reach, clear = Real(1);
        while (left > Real(0) && clear > Real(1) / Real(512)) {
            SurfaceHit hit;
            hit.t = left;
            if (!sourceQuery.raycast(from, -n, hit)) break;
            Real texel[4] = {1, 1, 1, 1};
            if (texture && texture->channels != 3) {
                const CornerAttribute& uv = source.corner[size_t(uvs)];
                const Real* p0 = uv.at(hit.triangle, 0);
                const Real* p1 = uv.at(hit.triangle, 1);
                const Real* p2 = uv.at(hit.triangle, 2);
                const Real w = Real(1) - hit.u - hit.v;
                texture->sampleBilinear(w * p0[0] + hit.u * p1[0] + hit.v * p2[0], w * p0[1] + hit.u * p1[1] + hit.v * p2[1], true, texel);
            }
            const Real opaque = texture ? texel[texture->channels == 1 ? 0 : (texture->channels == 2 ? 1 : 3)] : Real(1);
            clear *= Real(1) - std::clamp(opaque, Real(0), Real(1));
            from = from - n * (hit.t + step);
            left -= hit.t + step;
        }
        const Real value = Real(1) - clear;
        out.setTexel(int(x), int(y), &value);
    });
    if (settings.dilation > 0) dilateImage(out, covered, settings.dilation);
    if (settings.fill != FillMode::None) fillUnmapped(out, covered, settings.fill);
    return true;
}

bool bakeAmbientOcclusion(const Mesh& source, const MeshQuery& sourceQuery, const MappingImage& mapping,
                          uint32_t rays, Real maxDistance, const BakeSettings& settings, Image& out) {
    if (mapping.width == 0 || mapping.height == 0 || source.empty() || sourceQuery.empty()) return false;
    if (rays == 0) rays = 16;
    const Real diag = std::max(source.bounds().diagonal(), Real(1e-6));
    const Real rayLen = maxDistance > Real(0) ? maxDistance : Real(0.5) * diag;
    const Real bias = Real(1e-4) * diag;
    const int sNormIdx = source.findAttribute(attr::kNormal);

    out = Image(mapping.width, mapping.height, 4, Image::SampleType::UInt8);
    out.sRGB = settings.outputSRGB;

    platform::ThreadPool pool(platform::hardwareThreads());
    pool.parallelFor(mapping.height, 8, [&](uint64_t yBegin, uint64_t yEnd) {
        constexpr Real kTwoPi = Real(6.28318530717958647692);
        constexpr Real kGolden = Real(2.39996322972865332223);
        for (uint64_t y = yBegin; y < yEnd; ++y) {
            for (uint32_t x = 0; x < mapping.width; ++x) {
                if (!mapping.mapped(x, uint32_t(y))) continue;
                Vec3 P = mapping.sourcePoint(source, x, uint32_t(y));
                Vec3 N;
                if (sNormIdx >= 0 && source.corner[sNormIdx].dim == 3) {
                    Real sn[3];
                    mapping.sampleSource(source, sNormIdx, x, uint32_t(y), sn);
                    N = normalize({sn[0], sn[1], sn[2]});
                } else {
                    Index st = mapping.triangle[size_t(y) * mapping.width + x];
                    N = normalize(triangleNormal(source.positions[source.indices[st * 3]],
                                                 source.positions[source.indices[st * 3 + 1]],
                                                 source.positions[source.indices[st * 3 + 2]]));
                }
                if (dot(N, N) < Real(0.5)) N = {0, 0, 1};
                Vec3 up = std::fabs(N.z) < Real(0.9) ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
                Vec3 T = normalize(cross(up, N));
                Vec3 B = cross(N, T);

                // Deterministic per-pixel rotation via integer hash.
                uint32_t h = (x * 73856093u) ^ (uint32_t(y) * 19349663u);
                h = ((h >> 16) ^ h) * 0x45d9f3bu;
                Real jitter = Real(h & 0xFFFFu) * (kTwoPi / Real(65536));

                uint32_t occluded = 0;
                Vec3 orig = P + N * bias;
                for (uint32_t i = 0; i < rays; ++i) {
                    // Cosine-weighted hemisphere stratified Fibonacci lattice.
                    Real r2 = (Real(i) + Real(0.5)) / Real(rays);
                    Real r = std::sqrt(r2);
                    Real phi = Real(i) * kGolden + jitter;
                    Real lx = r * fp::cos(phi);
                    Real ly = r * fp::sin(phi);
                    Real lz = std::sqrt(std::max(Real(0), Real(1) - r2));
                    Vec3 dir = T * lx + B * ly + N * lz;
                    SurfaceHit hit;
                    hit.t = rayLen;
                    if (sourceQuery.raycast(orig, dir, hit, false)) ++occluded;
                }
                Real ao = Real(1) - Real(occluded) / Real(rays);
                Real v = settings.outputSRGB ? linearToSRGB(ao) : ao;
                Real px[4] = {v, v, v, Real(1)};
                out.setTexel(int(x), int(y), px);
            }
        }
    });

    if (settings.dilation > 0) dilateImage(out, mapping, settings.dilation);
    if (settings.fill != FillMode::None) fillUnmapped(out, mapping, settings.fill);
    return true;
}

bool bakeVertexColors(const Mesh& source, const MappingImage& mapping, const BakeSettings& settings, Image& out) {
    if (mapping.width == 0 || mapping.height == 0) return false;
    const int colIdx = source.findAttribute(attr::kColor);
    if (colIdx < 0 || source.corner[colIdx].dim < 3) return false;
    const uint32_t dim = source.corner[colIdx].dim;

    out = Image(mapping.width, mapping.height, 4, Image::SampleType::UInt8);
    out.sRGB = settings.outputSRGB;

    platform::ThreadPool pool(platform::hardwareThreads());
    pool.parallelFor(mapping.height, 8, [&](uint64_t yBegin, uint64_t yEnd) {
        Real col[4];
        Real px[4];
        for (uint64_t y = yBegin; y < yEnd; ++y) {
            for (uint32_t x = 0; x < mapping.width; ++x) {
                if (!mapping.mapped(x, uint32_t(y))) continue;
                col[3] = Real(1);
                mapping.sampleSource(source, colIdx, x, uint32_t(y), col);
                for (int c = 0; c < 3; ++c) {
                    px[c] = settings.outputSRGB ? linearToSRGB(col[c]) : std::clamp(col[c], Real(0), Real(1));
                }
                px[3] = (dim >= 4) ? std::clamp(col[3], Real(0), Real(1)) : Real(1);
                out.setTexel(int(x), int(y), px);
            }
        }
    });

    if (settings.dilation > 0) dilateImage(out, mapping, settings.dilation);
    if (settings.fill != FillMode::None) fillUnmapped(out, mapping, settings.fill);
    return true;
}

// ---------------------------------------------------------------- LOD chain

std::vector<LodLevelOutput> buildLodChain(const Mesh& original, const SimplifySettings& base,
                                          const std::vector<LodLevel>& levels) {
    std::vector<LodLevelOutput> out(levels.size());
    for (size_t i = 0; i < levels.size(); ++i) {
        SimplifySettings s = base;
        const LodLevel& lv = levels[i];
        s.useTriangleRatio = lv.triangleRatio > Real(0);
        s.triangleRatio = lv.triangleRatio;
        s.useTriangleCount = lv.triangleCount > 0 && lv.triangleRatio <= Real(0);
        s.triangleCount = lv.triangleCount;
        s.useMaxDeviation = lv.maxDeviation > Real(0);
        s.maxDeviation = lv.maxDeviation;
        s.useOnScreenSize = lv.onScreenSize > 0;
        s.onScreenSize = lv.onScreenSize;
        out[i].info = simplify(original, out[i].mesh, s);
    }
    return out;
}

}  // namespace optima
