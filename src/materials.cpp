// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <numeric>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "optima/bake.h"
#include "optima/fpmath.h"
#include "optima/platform.h"
#include "raster.h"
#include "srgb.h"

namespace optima {

namespace {

using Colour = std::array<Real, 4>;

enum class Use { Data, Colour, ColourWithAlpha };  // what the numbers of an image mean

/// An image and its halves, quarters and so on. Where many texels of the source fall into one of the result, a smaller one
/// is read, or the result would flicker. Averages are taken in linear light, of what can be seen.
class Pyramid {
public:
    Pyramid(Image image, Use use) : image_(std::move(image)), use_(use) {
        for (size_t i = 0; i < 256; ++i) light_[i] = use == Use::Data ? Real(i) / Real(255) : srgbToLinear(Real(i) / Real(255));
        uint32_t w = image_.width, h = image_.height;
        while (w > 1 || h > 1) {
            const uint32_t nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
            Level next{nw, nh, std::vector<Colour>(size_t(nw) * nh)};
            const size_t from = levels_.size();
            platform::ThreadPool pool(platform::hardwareThreads());
            pool.parallelFor(nh, 16, [&](uint64_t begin, uint64_t end) {
                for (uint32_t y = uint32_t(begin); y < end; ++y) {
                    for (uint32_t x = 0; x < nw; ++x) {
                        const uint32_t x0 = uint32_t(uint64_t(x) * w / nw), x1 = uint32_t((uint64_t(x + 1) * w + nw - 1) / nw);
                        const uint32_t y0 = uint32_t(uint64_t(y) * h / nh), y1 = uint32_t((uint64_t(y + 1) * h + nh - 1) / nh);
                        Average sum(use_);
                        for (uint32_t v = y0; v < y1; ++v) for (uint32_t u = x0; u < x1; ++u) sum.add(texel(from, u, v), Real(1));
                        next.texels[size_t(y) * nw + x] = sum.result();
                    }
                }
            });
            levels_.push_back(std::move(next));
            w = nw;
            h = nh;
        }
    }

    uint32_t width() const { return image_.width; }
    uint32_t height() const { return image_.height; }

    /// `wrap`: the numbers of glTF for repeat, mirror and clamp, in both directions. `texels` is how many texels of the image
    /// one of the result covers.
    Colour sample(Vec2 uv, const int (&wrap)[2], Real texels) const {
        size_t level = 0;
        while (texels > Real(4) && level < levels_.size()) {
            texels /= Real(4);
            ++level;
        }
        const Real more = level < levels_.size() ? std::clamp((texels - Real(1)) / Real(3), Real(0), Real(1)) : Real(0);
        const Colour near = bilinear(level, uv, wrap);
        if (more <= Real(0)) return near;
        const Colour far = bilinear(level + 1, uv, wrap);
        Colour c;
        for (size_t k = 0; k < 4; ++k) c[k] = near[k] + (far[k] - near[k]) * more;
        return c;
    }

private:
    struct Level {
        uint32_t width, height;
        std::vector<Colour> texels;
    };

    /// Colours count by their opacity where there is one: what surrounds a leaf in its picture is no part of it.
    struct Average {
        explicit Average(Use use) : byAlpha(use == Use::ColourWithAlpha) {}
        void add(const Colour& c, Real share) {
            const Real seen = byAlpha ? share * (c[3] + Real(1e-4)) : share;
            for (size_t k = 0; k < 3; ++k) sum[k] += c[k] * seen;
            sum[3] += c[3] * share;
            weight += seen;
            shares += share;
        }
        Colour result() const { return {sum[0] / weight, sum[1] / weight, sum[2] / weight, sum[3] / shares}; }
        bool byAlpha;
        Colour sum{};
        Real weight = 0, shares = 0;
    };

    /// Level 0 is the image as it was read, so that large textures do not take four times the memory.
    Colour texel(size_t level, uint32_t x, uint32_t y) const {
        if (level > 0) {
            const Level& l = levels_[level - 1];
            return l.texels[size_t(y) * l.width + x];
        }
        Colour c;
        if (image_.type == Image::SampleType::UInt8) {
            const uint8_t* p = &image_.bytes[(size_t(y) * image_.width + x) * 4];
            for (size_t k = 0; k < 3; ++k) c[k] = light_[p[k]];
            c[3] = Real(p[3]) / Real(255);
        } else {
            image_.texelClamped(int(x), int(y), c.data());
            if (use_ != Use::Data) for (size_t k = 0; k < 3; ++k) c[k] = srgbToLinear(c[k]);
        }
        return c;
    }

    static uint32_t wrapped(int64_t i, int64_t size, int wrap) {
        if (wrap == 33071) return uint32_t(std::clamp<int64_t>(i, 0, size - 1));  // clamp
        const int64_t period = wrap == 33648 ? 2 * size : size;                   // mirror or repeat
        i %= period;
        if (i < 0) i += period;
        return uint32_t(i < size ? i : period - 1 - i);
    }

    Colour bilinear(size_t level, Vec2 uv, const int (&wrap)[2]) const {
        const uint32_t w = level > 0 ? levels_[level - 1].width : image_.width, h = level > 0 ? levels_[level - 1].height : image_.height;
        const double x = double(uv.x) * w - 0.5, y = double(uv.y) * h - 0.5;
        if (!(std::fabs(x) < 1e15 && std::fabs(y) < 1e15)) return texel(level, 0, 0);
        const int64_t x0 = int64_t(std::floor(x)), y0 = int64_t(std::floor(y));
        const Real tx = Real(x - double(x0)), ty = Real(y - double(y0));
        Average sum(use_);
        for (int64_t j : {0, 1}) {
            for (int64_t i : {0, 1}) {
                const Real share = (i ? tx : Real(1) - tx) * (j ? ty : Real(1) - ty);
                sum.add(texel(level, wrapped(x0 + i, w, wrap[0]), wrapped(y0 + j, h, wrap[1])), share);
            }
        }
        return sum.result();
    }

    Image image_;  ///< four channels
    Use use_;
    std::array<Real, 256> light_{};
    std::vector<Level> levels_;
};

struct Texture {
    const Pyramid* image = nullptr;
    int attribute = -1;  ///< of the source: its texture coordinates
    int wrap[2] = {10497, 10497};
    Vec2 across{1, 0}, down{0, 1}, offset{0, 0};  ///< KHR_texture_transform

    /// The colour that one texel of the result shows, which covers `size` squared of the surface around the texel's point in
    /// triangle `t`. On the image that is an ellipse: read along its length, in the level of its width.
    Colour read(const Mesh& source, const MappingImage& mapping, uint32_t x, uint32_t y, Index t, double size) const;

    Vec2 at(const Real* uv) const { return {across.x * uv[0] + across.y * uv[1] + offset.x, down.x * uv[0] + down.y * uv[1] + offset.y}; }
};

Colour Texture::read(const Mesh& source, const MappingImage& mapping, uint32_t x, uint32_t y, Index t, double size) const {
    Real uv[2];
    mapping.sampleSource(source, attribute, x, y, uv);
    const Vec2 middle = at(uv);
    const CornerAttribute& uvs = source.corner[size_t(attribute)];
    const Index* c = &source.indices[size_t(t) * 3];
    const Vec3 p = source.positions[c[0]], e1 = source.positions[c[1]] - p, e2 = source.positions[c[2]] - p;
    const Vec2 q = at(uvs.at(t, 0)), q1 = at(uvs.at(t, 1)), q2 = at(uvs.at(t, 2));
    const double w = image->width(), h = image->height(), length1 = std::sqrt(double(dot(e1, e1)));
    const double along = length1 > 0 ? double(dot(e1, e2)) / length1 : 0, across = std::sqrt(std::max(0.0, double(dot(e2, e2)) - along * along));
    if (!(length1 > 0 && across > 0 && size > 0)) return image->sample(middle, wrap, 1);
    // Steps in the image for steps of `size` on the surface, along the first edge and square to it.
    const double u1 = (double(q1.x) - q.x) * w * size / length1, v1 = (double(q1.y) - q.y) * h * size / length1;
    const double u2 = ((double(q2.x) - q.x) * w * size - u1 * along) / across, v2 = ((double(q2.y) - q.y) * h * size - v1 * along) / across;
    const double a = u1 * u1 + u2 * u2, b = u1 * v1 + u2 * v2, d = v1 * v1 + v2 * v2;
    const double mean = (a + d) / 2, apart = std::sqrt((a - d) * (a - d) / 4 + b * b), longest = mean + apart, shortest = std::max(mean - apart, 1.0);
    if (!(longest < 1e12)) return image->sample(middle, wrap, Real(1e12));
    if (longest <= 2 * shortest) return image->sample(middle, wrap, Real(std::fabs(u1 * v2 - u2 * v1)));
    const int count = int(std::ceil(std::min(16.0, std::sqrt(longest / shortest))));
    double du = b, dv = longest - a;  // the direction of the length
    if (std::fabs(b) < 1e-9 * longest) {
        du = a >= d ? 1 : 0;
        dv = 1 - du;
    }
    const double scale = std::sqrt(longest / (du * du + dv * dv));
    Colour sum{};
    for (int i = 0; i < count; ++i) {
        const double f = ((i + 0.5) / count - 0.5) * scale;
        const Colour one = image->sample({Real(middle.x + f * du / w), Real(middle.y + f * dv / h)}, wrap, Real(std::max(shortest, longest / (count * count))));
        for (size_t k = 0; k < 4; ++k) sum[k] += one[k] / Real(count);
    }
    return sum;
}

struct Material {
    Colour colour{1, 1, 1, 1};
    Real metal = 1, rough = 1, normalScale = 1, occlusionStrength = 1, cutoff = Real(0.5);
    std::array<Real, 3> glow{0, 0, 0};
    Texture colourMap, surfaceMap, normalMap, occlusionMap, glowMap;
    std::string mode = "OPAQUE";
    bool doubleSided = false, unlit = false, glossy = false;
};

double numberOr(const Json* j, const char* name, double otherwise) { return j ? j->getNumber(name, otherwise) : otherwise; }

/// What a file says, within what makes sense: it can also say infinity.
Real factor(const Json* j, const char* name, double otherwise, double most = 1) {
    const double v = numberOr(j, name, otherwise);
    return Real(v >= 0 ? std::min(v, most) : v < 0 ? 0 : otherwise);
}

template <size_t n>
void readNumbers(const Json* j, const char* name, std::array<Real, n>& to) {
    const Json* list = j ? j->find(name) : nullptr;
    if (list && list->items.size() == n) for (size_t k = 0; k < n; ++k) to[k] = Real(std::clamp(list->items[k].number, -1e6, 1e6));
}

class LookReader {
public:
    LookReader(const GltfAppearance& look, const Mesh& source) : look_(look), source_(source) {}
    std::string error;
    std::set<std::string> lost;  ///< extensions that the result cannot show

    bool read(size_t id, Material& m) {
        static const Json none = Json::object();
        const Json& from = id < look_.materials.items.size() ? look_.materials.items[id] : none;
        const Json* surface = from.find("pbrMetallicRoughness");
        m.mode = from.getString("alphaMode", m.mode);
        m.cutoff = factor(&from, "alphaCutoff", 0.5, 1e6);
        m.doubleSided = from.getBool("doubleSided", false);
        readNumbers(surface, "baseColorFactor", m.colour);
        m.metal = factor(surface, "metallicFactor", 1);
        m.rough = factor(surface, "roughnessFactor", 1);
        readNumbers(&from, "emissiveFactor", m.glow);
        const char* colourName = "baseColorTexture";
        if (const Json* extensions = from.find("extensions")) {
            for (const auto& [name, values] : extensions->members) {
                if (name == "KHR_materials_emissive_strength") {
                    for (Real& g : m.glow) g *= factor(&values, "emissiveStrength", 1, 1e6);
                } else if (name == "KHR_materials_unlit") {
                    m.unlit = true;
                } else if (name == "KHR_materials_pbrSpecularGlossiness" && !surface) {  // older files: not metal, as rough as it is not glossy
                    surface = &values;
                    colourName = "diffuseTexture";
                    readNumbers(surface, "diffuseFactor", m.colour);
                    m.metal = 0;
                    m.rough = Real(1) - factor(surface, "glossinessFactor", 1);
                    m.glossy = true;
                    lost.insert(name + " (its colours are kept)");
                } else {
                    lost.insert(name);
                }
            }
        }
        m.normalScale = Real(std::clamp(numberOr(from.find("normalTexture"), "scale", 1), -1e3, 1e3));
        m.occlusionStrength = factor(from.find("occlusionTexture"), "strength", 1);
        return readTexture(surface, colourName, m.mode == "OPAQUE" ? Use::Colour : Use::ColourWithAlpha, m.colourMap) &&
               readTexture(surface, m.glossy ? "specularGlossinessTexture" : "metallicRoughnessTexture", Use::Data, m.surfaceMap) && readTexture(&from, "normalTexture", Use::Data, m.normalMap) &&
               readTexture(&from, "occlusionTexture", Use::Data, m.occlusionMap) && readTexture(&from, "emissiveTexture", Use::Colour, m.glowMap);
    }

private:
    static size_t index(const Json* j, const char* name) {
        const double v = numberOr(j, name, -1);
        return v >= 0 && v < 1e9 ? size_t(v) : size_t(-1);
    }

    static int wrapOf(const Json& j, const char* name) {
        const double v = j.getNumber(name, 10497);
        return v == 33071 ? 33071 : v == 33648 ? 33648 : 10497;
    }

    bool readTexture(const Json* from, const char* name, Use use, Texture& to) {
        const Json* reference = from ? from->find(name) : nullptr;
        const size_t at = index(reference, "index");
        if (!reference || at >= look_.textures.items.size()) return true;
        const Json& texture = look_.textures.items[at];
        size_t image = index(&texture, "source");
        if (image >= look_.images.size()) {  // only as another format
            if (const Json* extensions = texture.find("extensions")) {
                for (const auto& e : extensions->members) image = std::min(image, index(&e.second, "source"));
            }
        }
        if (image >= look_.images.size() || !look_.images[image].bytes) return true;

        double set = reference->getNumber("texCoord", 0);
        const Json* extensions = reference->find("extensions");
        if (const Json* transform = extensions ? extensions->find("KHR_texture_transform") : nullptr) {
            set = transform->getNumber("texCoord", set);
            std::array<Real, 2> scale{1, 1}, offset{0, 0};
            readNumbers(transform, "scale", scale);
            readNumbers(transform, "offset", offset);
            const Real angle = Real(transform->getNumber("rotation", 0)), c = fp::cos(angle), s = fp::sin(angle);
            to.across = {c * scale[0], s * scale[1]};
            to.down = {-s * scale[0], c * scale[1]};
            to.offset = {offset[0], offset[1]};
        }
        to.attribute = source_.findAttribute(set == 1 ? attr::kUv1 : attr::kUv);
        if (to.attribute < 0 || source_.corner[size_t(to.attribute)].dim != 2) return true;
        if (const size_t sampler = index(&texture, "sampler"); sampler < look_.samplers.items.size()) {
            to.wrap[0] = wrapOf(look_.samplers.items[sampler], "wrapS");
            to.wrap[1] = wrapOf(look_.samplers.items[sampler], "wrapT");
        }

        std::unique_ptr<Pyramid>& kept = pyramids_[{image, use}];
        if (!kept) {
            const std::vector<uint8_t>& bytes = *look_.images[image].bytes;
            Image decoded;
            std::string why;
            if (!loadImage(bytes.data(), bytes.size(), decoded, {}, &why)) {
                static const std::string unnamed;
                error = "image " + std::to_string(image) + " (" + look_.images[image].properties.getString("name", unnamed) + "): " + why + "; only PNG, JPEG, TGA and BMP can be combined";
                return false;
            }
            kept = std::make_unique<Pyramid>(std::move(decoded), use);
        }
        to.image = kept.get();
        return true;
    }

    const GltfAppearance& look_;
    const Mesh& source_;
    std::map<std::pair<size_t, Use>, std::unique_ptr<Pyramid>> pyramids_;
};

double areaOf(const Mesh& m, Index t) {
    return double(triangleArea(m.positions[m.indices[size_t(t) * 3]], m.positions[m.indices[size_t(t) * 3 + 1]], m.positions[m.indices[size_t(t) * 3 + 2]]));
}

double areaOf(Vec2 a, Vec2 b, Vec2 c) { return 0.5 * std::fabs((double(b.x) - a.x) * (double(c.y) - a.y) - (double(c.x) - a.x) * (double(b.y) - a.y)); }

Vec2 cornerOf(const Mesh& m, int attribute, Index t, int k) {
    const Real* p = m.corner[size_t(attribute)].at(t, uint32_t(k));
    return {p[0], p[1]};
}

Json numbers(std::initializer_list<Real> values) {
    Json list = Json::array();
    for (Real v : values) list.push(Json::number_(double(v)));
    return list;
}

}  // namespace

bool bakeMaterials(const Mesh& source, const GltfAppearance& look, const MeshQuery& sourceQuery, const MappingImage& mapping, const BakeSettings& settings,
                   Mesh& processed, MeshLoadInfo& result, std::string& error, const Image* coverage, const Image* occlusion, Image* objectNormals) {
    result = {};
    const int newUv = processed.findAttribute(attr::kUv);
    if (source.empty() || processed.empty() || newUv < 0 || processed.corner[size_t(newUv)].dim != 2 || mapping.mappedCount() == 0) {
        error = "there is nothing to bake, or no texture coordinates to bake it to";
        return false;
    }

    // What the source uses, and nothing else: an unused material may have images that cannot be read.
    const bool sourceHas = source.materials.size() == source.triangleCount();
    auto materialOf = [&](Index t) { return sourceHas ? source.materials[t] : Index(0); };
    std::map<Index, Material> materials;
    LookReader reader(look, source);
    for (Index t = 0; t < source.triangleCount(); ++t) {
        const auto [at, fresh] = materials.try_emplace(materialOf(t));
        if (fresh && !reader.read(at->first, at->second)) {
            error = reader.error;
            return false;
        }
    }
    const bool unlit = std::all_of(materials.begin(), materials.end(), [](const auto& m) { return m.second.unlit; });
    if (!unlit && std::any_of(materials.begin(), materials.end(), [](const auto& m) { return m.second.unlit; })) reader.lost.insert("KHR_materials_unlit");
    for (const std::string& name : reader.lost) result.warnings.push_back("the combined materials do not have " + name);

    // Opaque, cut out and transparent parts are drawn in different ways, so they stay apart. They share the images.
    using Group = std::tuple<std::string, bool>;
    std::map<Group, Index> groups;
    for (const auto& m : materials) groups.emplace(Group{m.second.mode, m.second.doubleSided}, 0);
    for (auto& [group, number] : groups) {
        number = Index(result.materials.size());
        const auto& [mode, doubleSided] = group;
        result.materials.push_back(std::string("combined") + (mode == "MASK" ? "_cut" : mode == "BLEND" ? "_transparent" : "") + (groups.size() > 1 && doubleSided ? "_two_sided" : ""));
    }
    const std::vector<Index> target = texelOwners(source, processed, mapping);
    std::vector<Index> groupOf(processed.triangleCount(), 0);
    if (coverage) {  // one material, cut out where nothing is; each quad of a billboard shows one side
        groups = {{Group{"MASK", false}, 0}};
        result.materials = {"billboard"};
    } else {
    std::vector<uint32_t> votes(size_t(processed.triangleCount()) * groups.size(), 0);
    for (size_t i = 0; i < target.size(); ++i) {
        if (target[i] == kInvalidIndex) continue;
        const Material& m = materials.at(materialOf(mapping.triangle[i]));
        ++votes[size_t(target[i]) * groups.size() + groups.at({m.mode, m.doubleSided})];
    }
    for (Index t = 0; t < processed.triangleCount(); ++t) {
        const auto from = votes.begin() + std::ptrdiff_t(size_t(t) * groups.size()), most = std::max_element(from, from + std::ptrdiff_t(groups.size()));
        groupOf[t] = Index(most - from);
        if (*most > 0) continue;  // else too small for a texel
        const Index* c = &processed.indices[size_t(t) * 3];
        Index hit = kInvalidIndex;
        Real u, v;
        sourceQuery.closestPoint((processed.positions[c[0]] + processed.positions[c[1]] + processed.positions[c[2]]) * Real(1.0 / 3.0), hit, u, v, std::numeric_limits<Real>::infinity());
        const Material& m = hit == kInvalidIndex ? materials.begin()->second : materials.at(materialOf(hit));
        groupOf[t] = groups.at({m.mode, m.doubleSided});
    }
    }

    // Which images are needed, and the brightest glow: an image ends at 1.
    if (const int own = processed.findAttribute(attr::kColor); own >= 0) processed.corner.erase(processed.corner.begin() + own);
    const int colours = source.findAttribute(attr::kColor);
    const Material& first = materials.begin()->second;
    bool colourVaries = colours >= 0 || coverage, surfaceVaries = false, hasOcclusion = false, glowVaries = false;
    Real brightest = 0;
    for (const auto& [id, m] : materials) {
        colourVaries = colourVaries || m.colourMap.image || m.colour != first.colour || (m.mode == "MASK" && m.cutoff != Real(0.5));
        surfaceVaries = surfaceVaries || m.surfaceMap.image || m.metal != first.metal || m.rough != first.rough;
        hasOcclusion = hasOcclusion || m.occlusionMap.image;
        glowVaries = glowVaries || (m.glowMap.image && m.glow != std::array<Real, 3>{0, 0, 0}) || m.glow != first.glow;
        brightest = std::max({brightest, m.glow[0], m.glow[1], m.glow[2]});
    }
    surfaceVaries = surfaceVaries || hasOcclusion;

    const int uvNow = processed.findAttribute(attr::kUv);
    std::vector<double> sizes(processed.triangleCount(), 0);  // the side of a texel on the surface
    for (Index t = 0; t < processed.triangleCount(); ++t) {
        const double texels = areaOf(cornerOf(processed, uvNow, t, 0), cornerOf(processed, uvNow, t, 1), cornerOf(processed, uvNow, t, 2)) * mapping.width * mapping.height;
        sizes[t] = texels > 0 ? std::sqrt(areaOf(processed, t) / texels) : 0;
    }

    Image colourImage, surfaceImage, glowImage;
    if (colourVaries) colourImage = Image(mapping.width, mapping.height, 4);
    if (surfaceVaries) surfaceImage = Image(mapping.width, mapping.height, 4);
    if (glowVaries) glowImage = Image(mapping.width, mapping.height, 4);
    std::vector<Vec3> normals(size_t(mapping.width) * mapping.height);
    std::map<const Material*, std::vector<Vec3>> tangents;
    for (const auto& [id, m] : materials) {
        if (!m.normalMap.image) continue;
        tangents[&m] = smoothTangents(source, [&, number = id, &map = m.normalMap](Index t, Vec2 (&q)[3]) {
            if (materialOf(t) != number) return false;
            for (uint32_t k = 0; k < 3; ++k) q[k] = map.at(source.corner[size_t(map.attribute)].at(t, k));
            return true;
        });
    }
    const int sourceNormals = source.findAttribute(attr::kNormal);
    platform::ThreadPool pool(platform::hardwareThreads());
    pool.parallelFor(mapping.height, 8, [&](uint64_t begin, uint64_t end) {
        for (uint32_t y = uint32_t(begin); y < end; ++y) {
            for (uint32_t x = 0; x < mapping.width; ++x) {
                if (!mapping.mapped(x, y)) continue;
                const Index t = mapping.triangle[size_t(y) * mapping.width + x];
                const Material& m = materials.find(materialOf(t))->second;
                const Index shown = target[size_t(y) * mapping.width + x];
                const double size = shown == kInvalidIndex ? 0 : sizes[shown];
                auto valueOf = [&](const Texture& from) { return from.image ? from.read(source, mapping, x, y, t, size) : Colour{1, 1, 1, 1}; };
                if (colourVaries) {
                    Colour c = valueOf(m.colourMap);
                    for (size_t k = 0; k < 4; ++k) c[k] *= m.colour[k];
                    if (colours >= 0) {
                        Real tint[4] = {1, 1, 1, 1};
                        mapping.sampleSource(source, colours, x, y, tint);
                        for (size_t k = 0; k < 4; ++k) c[k] *= tint[k];
                    }
                    if (occlusion) for (size_t k = 0; k < 3; ++k) c[k] *= Real(occlusion->bytes[size_t(y) * mapping.width + x]) / Real(255);
                    if (m.mode == "OPAQUE") c[3] = 1;
                    if (m.mode == "MASK") c[3] = m.cutoff > Real(0) ? std::min(Real(1), c[3] * Real(0.5) / m.cutoff) : Real(1);  // all cut at a half
                    for (size_t k = 0; k < 3; ++k) c[k] = linearToSRGB(c[k]);
                    colourImage.setTexel(int(x), int(y), c.data());
                }
                if (surfaceVaries) {
                    const Colour s = valueOf(m.surfaceMap);
                    const Real open = valueOf(m.occlusionMap)[0];
                    const Real c[4] = {Real(1) + m.occlusionStrength * (open - Real(1)), m.glossy ? Real(1) - (Real(1) - m.rough) * s[3] : s[1] * m.rough, s[2] * m.metal, 1};
                    surfaceImage.setTexel(int(x), int(y), c);
                }
                if (glowVaries) {
                    Colour g = valueOf(m.glowMap);
                    for (size_t k = 0; k < 3; ++k) g[k] = linearToSRGB(g[k] * m.glow[k] / brightest);
                    g[3] = 1;
                    glowImage.setTexel(int(x), int(y), g.data());
                }
                const Vec3 a = source.positions[source.indices[size_t(t) * 3]], b = source.positions[source.indices[size_t(t) * 3 + 1]], c = source.positions[source.indices[size_t(t) * 3 + 2]];
                Vec3 n = normalize(triangleNormal(a, b, c));
                if (sourceNormals >= 0 && source.corner[size_t(sourceNormals)].dim == 3) {
                    Real given[3];
                    mapping.sampleSource(source, sourceNormals, x, y, given);
                    const Vec3 unit = normalize(Vec3{given[0], given[1], given[2]});
                    if (dot(unit, unit) > Real(0.5)) n = unit;
                }
                Vec3 along, down;
                const Texture& from = m.normalMap;
                if (from.image && triangleTangentFrame(a, b, c, from.at(source.corner[size_t(from.attribute)].at(t, 0)), from.at(source.corner[size_t(from.attribute)].at(t, 1)), from.at(source.corner[size_t(from.attribute)].at(t, 2)), along, down)) {
                    const Colour s = valueOf(from);
                    if (const std::vector<Vec3>& own = tangents.at(&m); !own.empty()) {
                        const Real *at = &mapping.bary[(size_t(y) * mapping.width + x) * 2];
                        const Vec3 mixed = own[size_t(t) * 3] * (Real(1) - at[0] - at[1]) + own[size_t(t) * 3 + 1] * at[0] + own[size_t(t) * 3 + 2] * at[1];
                        if (dot(mixed, mixed) > Real(1e-6)) along = mixed;
                    }
                    along = normalize(along - n * dot(n, along));
                    Vec3 up = cross(n, along);
                    if (dot(up, down) > Real(0)) up = -up;  // green points up in the image, V down
                    const Vec3 bent = along * ((s[0] * Real(2) - Real(1)) * m.normalScale) + up * ((s[1] * Real(2) - Real(1)) * m.normalScale) + n * (s[2] * Real(2) - Real(1));
                    const Vec3 unit = normalize(bent);
                    if (dot(unit, unit) > Real(0.5)) n = unit;
                }
                normals[size_t(y) * mapping.width + x] = n;
            }
        }
    });

    auto out = std::make_shared<GltfAppearance>();
    out->materials = out->textures = out->samplers = Json::array();
    auto add = [&](const char* name, Image& image, bool alpha) {  // returns a reference to the new texture
        if (settings.dilation > 0) dilateImage(image, mapping, settings.dilation);
        if (settings.fill != FillMode::None) fillUnmapped(image, mapping, settings.fill);
        if (alpha && coverage) {  // after the colours have spread, so that what is empty stays so
            for (size_t i = 0; i < image.texelCount(); ++i) image.bytes[i * 4 + 3] = coverage->bytes[i];
        }
        std::vector<uint8_t> bytes;
        ImageSaveOptions save;
        save.forceChannels = alpha ? 4 : 3;
        if (!saveImage(image, ImageFormat::PNG, save, bytes, &error)) return Json();
        GltfAppearance::Image kept;
        kept.properties = Json::object();
        kept.properties.set("name", Json::string(name));
        kept.bytes = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
        out->images.push_back(std::move(kept));
        Json texture = Json::object(), reference = Json::object();
        reference.set("index", Json::number_(double(out->textures.items.size())));
        texture.set("source", Json::number_(double(out->images.size() - 1)));
        out->textures.push(std::move(texture));
        return reference;
    };
    const bool anyAlpha = coverage || std::any_of(materials.begin(), materials.end(), [](const auto& m) { return m.second.mode != "OPAQUE"; });
    const Json colourMap = colourVaries ? add("baseColor", colourImage, anyAlpha) : Json();
    const Json surfaceMap = surfaceVaries ? add("occlusionRoughnessMetallic", surfaceImage, false) : Json();
    const Json glowMap = glowVaries ? add("emissive", glowImage, false) : Json();
    // The normals always, as they also hold the shape that a reduction took away; but not when they say nothing.
    Image normalImage;
    BakeSettings upwards = settings;
    upwards.flipGreen = false;
    if (objectNormals) {  // in the model's space, turned to the side each texel's triangle shows: rays meet backs of sheets
        *objectNormals = Image(mapping.width, mapping.height, 3);
        for (size_t i = 0; i < objectNormals->texelCount(); ++i) {
            if (target[i] == kInvalidIndex) continue;
            const Index* c = &processed.indices[size_t(target[i]) * 3];
            Vec3 n = normals[i];
            if (dot(n, triangleNormal(processed.positions[c[0]], processed.positions[c[1]], processed.positions[c[2]])) < 0) n = -n;
            const Real rgb[3] = {n.x * Real(0.5) + Real(0.5), n.y * Real(0.5) + Real(0.5), n.z * Real(0.5) + Real(0.5)};
            objectNormals->setTexel(int(i % mapping.width), int(i / mapping.width), rgb);
        }
        if (settings.dilation > 0) dilateImage(*objectNormals, mapping, settings.dilation);
    } else if (!bakeNormals(source, processed, mapping, upwards, normalImage, &normals)) {
        error = "the normal map cannot be baked";
        return false;
    }
    bool hasNormals = false;
    for (size_t i = 0; i < normalImage.texelCount() && !hasNormals; ++i) {
        hasNormals = mapping.triangle[i] != kInvalidIndex && (std::abs(normalImage.bytes[i * 4] - 128) > 2 || std::abs(normalImage.bytes[i * 4 + 1] - 128) > 2);
    }
    const Json normalMap = hasNormals ? add("normal", normalImage, false) : Json();
    if ((colourVaries && colourMap.isNull()) || (surfaceVaries && surfaceMap.isNull()) || (glowVaries && glowMap.isNull()) || (hasNormals && normalMap.isNull())) return false;

    for (const auto& [group, number] : groups) {
        Json material = Json::object(), surfaceOf = Json::object();
        material.set("name", Json::string(result.materials[number]));
        if (colourVaries) surfaceOf.set("baseColorTexture", colourMap);
        else surfaceOf.set("baseColorFactor", numbers({first.colour[0], first.colour[1], first.colour[2], first.colour[3]}));
        if (surfaceVaries) surfaceOf.set("metallicRoughnessTexture", surfaceMap);
        surfaceOf.set("metallicFactor", Json::number_(surfaceVaries ? 1.0 : double(first.metal)));
        surfaceOf.set("roughnessFactor", Json::number_(surfaceVaries ? 1.0 : double(first.rough)));
        material.set("pbrMetallicRoughness", std::move(surfaceOf));
        if (hasNormals) material.set("normalTexture", normalMap);
        if (hasOcclusion) material.set("occlusionTexture", surfaceMap);
        Json extensions = Json::object();
        if (unlit) extensions.set("KHR_materials_unlit", Json::object());
        if (brightest > Real(0)) {
            const Real top = std::max(brightest, Real(1));
            if (glowVaries) {
                material.set("emissiveTexture", glowMap);
                material.set("emissiveFactor", numbers({brightest / top, brightest / top, brightest / top}));
            } else {
                material.set("emissiveFactor", numbers({first.glow[0] / top, first.glow[1] / top, first.glow[2] / top}));
            }
            if (top > Real(1)) {
                Json strength = Json::object();
                strength.set("emissiveStrength", Json::number_(double(top)));
                extensions.set("KHR_materials_emissive_strength", std::move(strength));
            }
        }
        if (!extensions.members.empty()) material.set("extensions", std::move(extensions));
        if (std::get<0>(group) != "OPAQUE") material.set("alphaMode", Json::string(std::get<0>(group)));
        if (std::get<1>(group)) material.set("doubleSided", Json::boolean_(true));
        out->materials.push(std::move(material));
    }
    processed.materials = std::move(groupOf);
    result.appearance = std::move(out);
    return true;
}

namespace {

/// A quad that shows the model as seen square to it, from the side of `normal`, and its rectangle in the image.
struct Quad {
    Vec3 corner, across, up, normal;  ///< corner + s * across + t * up, for s and t in [0, 1], facing `normal`
    Real u0 = 0, v0 = 0, w = 0, h = 0;  ///< its rectangle in the image, V downwards
    int plane = -1;                     ///< with an owner list: shows only the triangles of this plane
};

/// Two triangles of `q` with their texture coordinates.
void addQuad(Mesh& mesh, const Quad& q) {
    const int uv = mesh.requireAttribute(attr::kUv, 2);
    const Index v[4] = {mesh.addVertex(q.corner), mesh.addVertex(q.corner + q.across), mesh.addVertex(q.corner + q.across + q.up), mesh.addVertex(q.corner + q.up)};
    const Real corners[4][2] = {{q.u0, q.v0 + q.h}, {q.u0 + q.w, q.v0 + q.h}, {q.u0 + q.w, q.v0}, {q.u0, q.v0}};
    for (const std::array<int, 3>& tri : {std::array<int, 3>{0, 1, 2}, {0, 2, 3}}) {
        const Index t = mesh.addTriangle(v[tri[0]], v[tri[1]], v[tri[2]]);
        for (Index corner = 0; corner < 3; ++corner) std::copy_n(corners[tri[corner]], 2, mesh.corner[size_t(uv)].at(t, corner));
    }
}

/// Bakes what each quad shows into one set of images: rays from outside along -normal through what the materials cut out,
/// coverage from four samples a texel, colour darkened by the sky each shown point sees. `frames` gets the quads with their
/// texture coordinates. With `depth`, how far in front of the middle each shown point lies along the normal, in units of
/// `radius`, 0.5 at the middle. With `normals`, the normals in the model's own space, turned to the viewer.
/// For a billboard cloud: the plane of each triangle, how far from its plane a quad also shows triangles, the part of
/// each triangle and whether it is closed, and for each plane the closed parts it has triangles of, sorted.
struct PlaneShows {
    std::vector<int> owner;
    Real slab = 0;
    std::vector<Index> part;
    std::vector<uint8_t> closed;
    std::vector<std::vector<Index>> closedParts;
    /// Whether the quad of `plane` at `corner` facing `normal` shows triangle t, met along `dir`: its own, all of a closed
    /// part drawn whole on that plane, or one within the slab of the plane; never the inside of a closed part.
    bool shows(const Mesh& source, int plane, Vec3 corner, Vec3 normal, Index t, Vec3 dir) const {
        const Index* c = &source.indices[size_t(t) * 3];
        if (closed[t] && dot(triangleNormal(source.positions[c[0]], source.positions[c[1]], source.positions[c[2]]), dir) > 0) return false;
        if (owner[t] == plane) return true;
        const std::vector<Index>& whole = closedParts[size_t(plane)];
        if (closed[t] && std::binary_search(whole.begin(), whole.end(), part[t])) return true;
        for (int i = 0; i < 3; ++i) if (std::fabs(dot(source.positions[c[i]] - corner, normal)) > slab) return false;
        return true;
    }
};

bool bakeViews(const Mesh& source, const GltfAppearance& look, const std::vector<Quad>& quads, uint32_t size, const BakeSettings& bake,
               Mesh& frames, MeshLoadInfo& result, std::string& error, Image* depth = nullptr, Image* normals = nullptr, Vec3 middle = {}, Real radius = 1,
               const PlaneShows* planes = nullptr) {
    const AABB bounds = source.bounds();
    const Real reach = std::max(bounds.diagonal(), Real(1e-6));
    frames.clear();
    for (const Quad& q : quads) addQuad(frames, q);
    computeNormals(frames);

    // What each texel shows: the first surface along the ray from outside that the materials do not cut out.
    const bool sourceHas = source.materials.size() == source.triangleCount();
    std::map<Index, Material> materials;
    LookReader reader(look, source);
    for (Index t = 0; t < source.triangleCount(); ++t) {
        const auto [at, fresh] = materials.try_emplace(sourceHas ? source.materials[t] : Index(0));
        if (fresh && !reader.read(at->first, at->second)) {
            error = reader.error;
            return false;
        }
    }
    const int colours = source.findAttribute(attr::kColor);
    auto solid = [&](const SurfaceHit& hit) {
        const Material& m = materials.at(sourceHas ? source.materials[hit.triangle] : Index(0));
        if (m.mode == "OPAQUE") return true;
        Real alpha = m.colour[3];
        const Real w = Real(1) - hit.u - hit.v;
        if (m.colourMap.image) {
            const CornerAttribute& uvs = source.corner[size_t(m.colourMap.attribute)];
            const Real at[2] = {w * uvs.at(hit.triangle, 0)[0] + hit.u * uvs.at(hit.triangle, 1)[0] + hit.v * uvs.at(hit.triangle, 2)[0],
                                w * uvs.at(hit.triangle, 0)[1] + hit.u * uvs.at(hit.triangle, 1)[1] + hit.v * uvs.at(hit.triangle, 2)[1]};
            alpha *= m.colourMap.image->sample(m.colourMap.at(at), m.colourMap.wrap, 1)[3];
        }
        if (colours >= 0 && source.corner[size_t(colours)].dim == 4) {
            const CornerAttribute& c = source.corner[size_t(colours)];
            alpha *= w * c.at(hit.triangle, 0)[3] + hit.u * c.at(hit.triangle, 1)[3] + hit.v * c.at(hit.triangle, 2)[3];
        }
        return alpha >= (m.mode == "MASK" ? m.cutoff : Real(0.5));
    };
    MeshQuery query;
    query.build(source);
    // Past a surface, also where floats are coarse far from the origin.
    const Real step = std::max(Real(1e-5) * reach, Real(1e-6) * std::max(length(bounds.mn), length(bounds.mx)));
    // The first surface along a ray, within `distance`, that the materials do not cut out, and that quad q shows if it is
    // one. After 256 such surfaces that are cut out the last counts; those that q does not show are passed without
    // counting, as each pass shortens the way by a step.
    // ponytail: a ray of a cloud's quad crosses every triangle of other planes on its way, one cast each; for scenes
    // hundreds of layers deep, a cast that skips them inside the tree would be faster.
    auto firstSolid = [&](Vec3 from, Vec3 dir, Real distance, SurfaceHit& found, const Quad* q = nullptr) {
        for (int layer = 0; layer < 256 && distance > 0;) {
            SurfaceHit hit;
            hit.t = distance;
            if (!query.raycast(from, dir, hit)) return false;
            const bool shown = !q || planes->shows(source, q->plane, q->corner, q->normal, hit.triangle, dir);
            layer += shown;
            if ((shown && solid(hit)) || (shown && layer == 256)) {
                found = hit;
                return true;
            }
            from = from + dir * (hit.t + step);
            distance -= hit.t + step;
        }
        return false;
    };
    MappingImage mapping(size, size);
    Image coverage(size, size, 1);
    forEachAtlasTexel(frames, size, size, [&](uint32_t x, uint32_t y, Index t, Real, Real) {
        const Quad& q = quads[t / 2];
        int covered = 0;
        bool mapped = false;
        for (int sample = -1; sample < 4; ++sample) {  // the middle, then four for how much is covered
            const Real su = (Real(x) + (sample < 0 ? Real(0.5) : Real(0.25) + Real(0.5) * Real(sample % 2))) / Real(size);
            const Real sv = (Real(y) + (sample < 0 ? Real(0.5) : Real(0.25) + Real(0.5) * Real(sample / 2))) / Real(size);
            SurfaceHit hit;
            const Vec3 at = q.corner + q.across * ((su - q.u0) / q.w) + q.up * ((q.v0 + q.h - sv) / q.h);
            if (!firstSolid(at + q.normal * reach, -q.normal, 2 * reach, hit, planes ? &q : nullptr)) continue;
            covered += sample >= 0;
            if (!mapped) {
                mapping.triangle[size_t(y) * size + x] = hit.triangle;
                mapping.bary[(size_t(y) * size + x) * 2] = hit.u;
                mapping.bary[(size_t(y) * size + x) * 2 + 1] = hit.v;
                mapped = true;
                if (depth) {
                    const Index* c = &source.indices[size_t(hit.triangle) * 3];
                    const Vec3 point = source.positions[c[0]] * (Real(1) - hit.u - hit.v) + source.positions[c[1]] * hit.u + source.positions[c[2]] * hit.v;
                    const Real value = std::clamp(Real(0.5) + Real(0.5) * dot(point - middle, q.normal) / radius, Real(0), Real(1));
                    depth->setTexel(int(x), int(y), &value);
                }
            }
        }
        coverage.bytes[size_t(y) * size + x] = uint8_t((covered * 255 + 2) / 4);  // two of four is a half, and stays
    });
    if (mapping.mappedCount() == 0) {
        error = "the model shows nothing in the pictures";
        return false;
    }
    // How much of the sky each shown point sees, in the colour: a crown is darker within, from the shadows of its own
    // leaves, which nothing can cast on a quad. Not in the occlusion channel too, or engines would darken twice. Rays pass
    // through what is cut out, as above.
    Image ambient(size, size, 1);
    const Real far = Real(0.3) * reach;
    forEachAtlasTexel(frames, size, size, [&](uint32_t x, uint32_t y, Index t, Real, Real) {
        const size_t texel = size_t(y) * size + x;
        const Index st = mapping.triangle[texel];
        if (st == kInvalidIndex) return;
        const Vec3 a = source.positions[source.indices[size_t(st) * 3]], b = source.positions[source.indices[size_t(st) * 3 + 1]], c = source.positions[source.indices[size_t(st) * 3 + 2]];
        const Real u = mapping.bary[texel * 2], v = mapping.bary[texel * 2 + 1];
        Vec3 n = normalize(triangleNormal(a, b, c));
        if (dot(n, quads[t / 2].normal) < Real(0)) n = -n;  // the side that is seen
        const Vec3 p = a * (Real(1) - u - v) + b * u + c * v + n * step;
        const Vec3 side = normalize(cross(std::fabs(n.x) < Real(0.9) ? Vec3{1, 0, 0} : Vec3{0, 1, 0}, n)), other = cross(n, side);
        constexpr int rays = 16;
        int open = 0;
        for (int i = 0; i < rays; ++i) {
            const Real r2 = (Real(i) + Real(0.5)) / Real(rays), r = std::sqrt(r2), angle = Real(i) * Real(2.39996322972865332223) + Real((x * 7 + y * 13) % 64) * Real(0.0981747704);
            const Vec3 dir = side * (r * fp::cos(angle)) + other * (r * fp::sin(angle)) + n * std::sqrt(std::max(Real(0), Real(1) - r2));
            SurfaceHit hit;
            open += !firstSolid(p, dir, far, hit);
        }
        ambient.bytes[texel] = uint8_t((open * 255 + rays / 2) / rays);
    });
    if (depth && bake.dilation > 0) dilateImage(*depth, mapping, bake.dilation);  // so that filtering at the outline stays near it
    return bakeMaterials(source, look, query, mapping, bake, frames, result, error, &coverage, &ambient, normals);
}

}  // namespace

namespace {

bool bakeBillboardCloud(const Mesh& source, const GltfAppearance& look, const BillboardSettings& settings, Mesh& cloud,
                        MeshLoadInfo& result, std::string& error) {
    const Index count = source.triangleCount();
    const AABB bounds = source.bounds();
    const Real minCos = Real(0.5);  // a triangle may lean 60 degrees against its plane, as leaves do
    const uint32_t maxPlanes = std::clamp<uint32_t>(settings.cloud, 1, 64);
    std::vector<Vec3> normal(count);
    std::vector<double> area(count);
    for (Index t = 0; t < count; ++t) {
        const Index* c = &source.indices[size_t(t) * 3];
        const Vec3 n = triangleNormal(source.positions[c[0]], source.positions[c[1]], source.positions[c[2]]);
        area[t] = double(length(n)) / 2;
        normal[t] = normalize(n);
    }
    // Directions for planes, one of each pair of opposites: evenly over the upper half, straight up, 16 level ones, as
    // trees and walls stand, and those of the 64 largest triangles, as a large flat face fits only a plane close to its own.
    std::vector<Vec3> dirs;
    for (uint32_t i = 0; i < 1024; ++i) {
        const Real y = 1 - (Real(i) + Real(0.5)) / Real(1024), r = std::sqrt(1 - y * y), a = Real(2.39996322972865332223) * Real(i);
        dirs.push_back({r * fp::cos(a), y, r * fp::sin(a)});
    }
    dirs.push_back({0, 1, 0});
    for (int k = 0; k < 16; ++k) {
        const Real a = Real(3.14159265358979323846) * Real(k) / 16;
        dirs.push_back({fp::cos(a), 0, fp::sin(a)});
    }
    std::vector<Index> largest(count);
    std::iota(largest.begin(), largest.end(), Index(0));
    std::stable_sort(largest.begin(), largest.end(), [&](Index a, Index b) { return area[a] > area[b]; });
    for (size_t i = 0; i < largest.size() && i < 64 && area[largest[i]] > 0; ++i) {
        const Vec3 n = normal[largest[i]];
        dirs.push_back(n.y < 0 || (n.y == 0 && (n.x < 0 || (n.x == 0 && n.z < 0))) ? -n : n);
    }
    std::vector<Vec3> distinct;  // the largest triangles share their normals often
    for (const Vec3& d : dirs) if (std::find(distinct.begin(), distinct.end(), d) == distinct.end()) distinct.push_back(d);
    dirs.swap(distinct);
    const size_t K = dirs.size();
    struct Plane {
        Vec3 n;
        Real offset;
    };
    platform::ThreadPool pool(platform::hardwareThreads());
    // The planes for tolerance e: the best plane takes the triangles that fit it, and so on; what fits none goes to the
    // nearest. Returns how much is flattened.
    auto search = [&](Real e, std::vector<Plane>& planes, std::vector<int>& owner) -> double {
        // Offsets along each direction in bins of a quarter of the tolerance, so that the planes that two triangles of one
        // face both fit always include a bin.
        const Real bin = e / 4;
        std::vector<Real> low(K), high(K);
        std::vector<size_t> bins(K), first(K + 1, 0);
        for (size_t k = 0; k < K; ++k) {
            low[k] = std::numeric_limits<Real>::max();
            high[k] = std::numeric_limits<Real>::lowest();
            for (const Vec3& p : source.positions) low[k] = std::min(low[k], dot(p, dirs[k])), high[k] = std::max(high[k], dot(p, dirs[k]));
            bins[k] = size_t((high[k] - low[k]) / bin) + 2;
            first[k + 1] = first[k] + bins[k];
        }
        std::vector<double> votes(first[K], 0);
        // Triangle t fits plane (k, bin b) when all its corners lie within e of the plane and it leans less than the limit.
        auto range = [&](Index t, size_t k, size_t& b0, size_t& b1) {
            const Index* c = &source.indices[size_t(t) * 3];
            Real lo = std::numeric_limits<Real>::max(), hi = std::numeric_limits<Real>::lowest();
            for (int i = 0; i < 3; ++i) lo = std::min(lo, dot(source.positions[c[i]], dirs[k])), hi = std::max(hi, dot(source.positions[c[i]], dirs[k]));
            if (std::fabs(dot(normal[t], dirs[k])) < minCos) return false;
            b0 = size_t(std::max(Real(0), std::ceil((hi - e - low[k]) / bin)));  // bin b's plane lies at low + b bin
            b1 = size_t(std::max(Real(0), std::floor((lo + e - low[k]) / bin)));
            b1 = std::min(b1, bins[k] - 1);
            return b0 <= b1;
        };
        // The votes of `tris`, added or taken away: each direction its own, in triangle order, so any number of threads
        // gives the same sums.
        auto addVotes = [&](const std::vector<Index>& tris, double sign) {
            pool.parallelFor(K, 4, [&](uint64_t begin, uint64_t end) {
                for (uint64_t k = begin; k < end; ++k) {
                    for (Index t : tris) {
                        size_t b0, b1;
                        if (!range(t, size_t(k), b0, b1)) continue;
                        const double w = sign * area[t] * std::fabs(double(dot(normal[t], dirs[k])));
                        for (size_t b = b0; b <= b1; ++b) votes[first[k] + b] += w;
                    }
                }
            });
        };
        owner.assign(count, -1);
        std::vector<Index> all(count);
        std::iota(all.begin(), all.end(), Index(0));
        addVotes(all, 1);
        planes.clear();
        double firstBest = 0;
        while (planes.size() < maxPlanes) {
            size_t best = 0;
            for (size_t i = 1; i < votes.size(); ++i) if (votes[i] > votes[best] + 1e-12) best = i;
            if (!(votes[best] > 1e-12) || (firstBest > 0 && votes[best] < firstBest * 0.002)) break;
            firstBest = std::max(firstBest, votes[best]);
            const size_t k = size_t(std::upper_bound(first.begin(), first.end(), best) - first.begin()) - 1, b = best - first[k];
            const int id = int(planes.size());
            planes.push_back({dirs[k], low[k] + Real(b) * bin});
            std::vector<Index> taken;
            for (Index t = 0; t < count; ++t) {
                size_t b0, b1;
                if (owner[t] < 0 && range(t, k, b0, b1) && b0 <= b && b <= b1) {
                    owner[t] = id;
                    taken.push_back(t);
                }
            }
            addVotes(taken, -1);
            double weight = 0, sum = 0;  // then through the middle of what it took, not at the edge of the bin
            for (Index t : taken) {
                const Index* c = &source.indices[size_t(t) * 3];
                double middle = 0;
                for (int i = 0; i < 3; ++i) middle += double(dot(source.positions[c[i]], dirs[k])) / 3;
                weight += area[t];
                sum += area[t] * middle;
            }
            if (weight > 0) planes.back().offset = Real(sum / weight);
        }
        if (planes.empty()) return std::numeric_limits<double>::max();
        // What fits no plane goes to the one whose plane its corners are nearest, so nothing is lost.
        for (Index t = 0; t < count; ++t) {
            if (owner[t] >= 0) continue;
            const Index* c = &source.indices[size_t(t) * 3];
            Real best = std::numeric_limits<Real>::max();
            for (size_t p = 0; p < planes.size(); ++p) {
                Real far = 0;
                for (int i = 0; i < 3; ++i) far = std::max(far, std::fabs(dot(source.positions[c[i]], planes[p].n) - planes[p].offset));
                far += e * (Real(1) - std::fabs(dot(normal[t], planes[p].n)));  // of two as near, the one it faces
                if (far < best) best = far, owner[t] = int(p);
            }
        }
        double flattened = 0;  // how far the triangles lie from the planes they are drawn on, by area: what shifts when seen at an angle
        for (Index t = 0; t < count; ++t) {
            const Index* c = &source.indices[size_t(t) * 3];
            Real far = 0;
            for (int i = 0; i < 3; ++i) far = std::max(far, std::fabs(dot(source.positions[c[i]], planes[size_t(owner[t])].n) - planes[size_t(owner[t])].offset));
            flattened += area[t] * double(far);
        }
        return flattened;
    };
    // With no tolerance given, of 0.5, 1, 2 and 4% of the diagonal the loosest that flattens no more than 15% above the
    // least: a solid fits tight planes, foliage needs loose ones.
    PlaneShows shows;
    std::vector<int>& owner = shows.owner;
    std::vector<Plane> planes;
    Real e = std::max(settings.tolerance, Real(1e-3)) * std::max(bounds.diagonal(), Real(1e-6));  // finer would need much memory
    if (!(settings.tolerance > Real(0))) {
        const Real shares[4] = {Real(0.005), Real(0.01), Real(0.02), Real(0.04)};
        std::vector<Plane> tried[4];
        std::vector<int> owners[4];
        double flattened[4], least = std::numeric_limits<double>::max();
        for (int i = 0; i < 4; ++i) {
            flattened[i] = search(shares[i] * std::max(bounds.diagonal(), Real(1e-6)), tried[i], owners[i]);
            least = std::min(least, flattened[i]);
        }
        int pick = 0;  // the loosest that flattens no more than 15% above the least: fuller planes cover foliage better
        for (int i = 0; i < 4; ++i) if (flattened[i] <= least * 1.15) pick = i;
        e = shares[pick] * std::max(bounds.diagonal(), Real(1e-6));
        planes.swap(tried[pick]);
        owner.swap(owners[pick]);
    } else {
        search(e, planes, owner);
    }
    if (planes.empty()) {
        error = "no plane fits the model";
        return false;
    }
    // Parts closed all round, by positions: every edge between two of their triangles.
    std::map<std::array<Real, 3>, Index> at;
    std::vector<Index> root(source.vertexCount());
    for (Index v = 0; v < source.vertexCount(); ++v) root[v] = at.emplace(std::array<Real, 3>{source.positions[v].x, source.positions[v].y, source.positions[v].z}, v).first->second;
    const std::vector<Index> same = root;
    auto find = [&](Index v) {
        while (root[v] != v) v = root[v] = root[root[v]];
        return v;
    };
    std::map<std::pair<Index, Index>, int> edges;
    for (Index t = 0; t < count; ++t) {
        for (int i = 0; i < 3; ++i) {
            const Index a = same[source.indices[size_t(t) * 3 + size_t(i)]], b = same[source.indices[size_t(t) * 3 + size_t((i + 1) % 3)]];
            ++edges[{std::min(a, b), std::max(a, b)}];
            root[find(a)] = find(b);
        }
    }
    std::vector<uint8_t> open(source.vertexCount(), 0);
    for (const auto& [edge, n] : edges) if (n != 2) open[find(edge.first)] = 1;
    shows.closed.resize(count);
    shows.part.resize(count);
    shows.closedParts.resize(planes.size());
    // A plane shows all of a closed part only if it holds a tenth of its area, or half the largest share of it if that
    // is less: then its back shows the far side, and a cube or a ball has no holes when drawn
    // one-sided; planes with slivers of a part would draw it flattened where it does not lie, and widen the outline.
    std::map<std::pair<Index, int>, double> share;
    std::map<Index, double> whole, biggest;
    for (Index t = 0; t < count; ++t) {
        shows.part[t] = find(same[source.indices[size_t(t) * 3]]);
        shows.closed[t] = !open[shows.part[t]];
        if (shows.closed[t]) share[{shows.part[t], owner[t]}] += area[t], whole[shows.part[t]] += area[t];
    }
    for (const auto& [key, a] : share) biggest[key.first] = std::max(biggest[key.first], a);
    for (const auto& [key, a] : share) {  // in order of part, so each plane gets its parts sorted
        if (a >= std::min(0.1 * whole[key.first], 0.5 * biggest[key.first])) shows.closedParts[size_t(key.second)].push_back(key.first);
    }
    shows.slab = e;
    // A quad for each side of each plane, around what it shows, +Y up where the plane stands.
    std::vector<Quad> quads;
    for (size_t p = 0; p < planes.size(); ++p) {
        const Vec3 n = planes[p].n, u = normalize(cross(std::fabs(n.y) < Real(0.99) ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, n)), v = cross(n, u);
        Real u0 = std::numeric_limits<Real>::max(), u1 = std::numeric_limits<Real>::lowest(), v0 = u0, v1 = u1;
        for (Index t = 0; t < count; ++t) {
            if (owner[t] != int(p)) continue;
            for (int i = 0; i < 3; ++i) {
                const Vec3 q = source.positions[source.indices[size_t(t) * 3 + size_t(i)]];
                u0 = std::min(u0, dot(q, u)), u1 = std::max(u1, dot(q, u)), v0 = std::min(v0, dot(q, v)), v1 = std::max(v1, dot(q, v));
            }
        }
        if (!(u1 > u0) || !(v1 > v0)) continue;
        const Vec3 at = n * planes[p].offset;
        Quad front{at + u * u0 + v * v0, u * (u1 - u0), v * (v1 - v0), n};
        Quad back{at + u * u1 + v * v0, u * (u0 - u1), v * (v1 - v0), -n};
        front.plane = back.plane = int(p);
        // A side is kept only if it can show something: a triangle the plane shows that is open or faces that side.
        bool shows0 = false, shows1 = false;
        for (Index t = 0; t < count && !(shows0 && shows1); ++t) {
            shows0 = shows0 || shows.shows(source, int(p), front.corner, front.normal, t, -front.normal);
            shows1 = shows1 || shows.shows(source, int(p), back.corner, back.normal, t, -back.normal);
        }
        if (shows0) quads.push_back(front);
        if (shows1) quads.push_back(back);
    }
    if (quads.empty()) {
        error = "no plane fits the model";
        return false;
    }
    auto sizeOf = [&](size_t i) { return Vec2{length(quads[i].across), length(quads[i].up)}; };
    // Rows of pictures, tallest first, as large as fits.
    const uint32_t size = std::max<uint32_t>(settings.size, 16);
    // Four texels around each picture, fewer where so many pictures would not fit otherwise.
    Real gutter = Real(4) / Real(size);
    std::vector<size_t> order(quads.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return sizeOf(a).y > sizeOf(b).y; });
    auto place = [&](Real scale, bool apply) {
        Real x = 0, y = 0, row = 0;
        for (size_t i : order) {
            const Vec2 sz = sizeOf(i);
            const Real w = sz.x * scale + 2 * gutter, h = sz.y * scale + 2 * gutter;
            if (x + w > 1) x = 0, y += row, row = 0;
            if (w > 1 || y + h > 1) return false;
            if (apply) quads[i].u0 = x + gutter, quads[i].v0 = y + gutter, quads[i].w = sz.x * scale, quads[i].h = sz.y * scale;
            x += w;
            row = std::max(row, h);
        }
        return true;
    };
    if (!place(Real(1) / (Real(size) * sizeOf(order[0]).y), false)) {  // the tallest picture gets at least a texel
        gutter = std::min(gutter, Real(0.25) / std::ceil(std::sqrt(Real(quads.size()))));
    }
    Real lo = 0, hi = 1;
    while (place(hi, false)) hi *= 2;
    for (int i = 0; i < 40; ++i) (place((lo + hi) / 2, false) ? lo : hi) = (lo + hi) / 2;
    if (!(lo > 0) || !place(lo, true)) {
        error = "the pictures do not fit the image";
        return false;
    }
    return bakeViews(source, look, quads, size, settings.bake, cloud, result, error, nullptr, nullptr, {}, 1, &shows);
}

}  // namespace

bool bakeBillboards(const Mesh& source, const GltfAppearance& look, const BillboardSettings& settings, Mesh& billboard,
                    MeshLoadInfo& result, std::string& error) {
    billboard.clear();
    if (source.empty()) {
        error = "there is nothing to make a billboard of";
        return false;
    }
    if (settings.cloud > 0) return bakeBillboardCloud(source, look, settings, billboard, result, error);
    const AABB bounds = source.bounds();
    const Vec3 middle = bounds.center();
    // The quads: vertical ones at even angles, each as wide as the model seen square to it, one for each side, as each side
    // shows another view and engines turn the normals of a back around. And one across, a side up and a side down, for
    // views from above and below.
    std::vector<Quad> quads;
    const uint32_t planes = std::clamp<uint32_t>(settings.planes, 1, 16);
    const Real tall = bounds.mx.y - bounds.mn.y;
    for (uint32_t k = 0; k < planes && tall > Real(0); ++k) {
        const Real angle = Real(3.14159265358979323846) * Real(k) / Real(planes), c = fp::cos(angle), s = fp::sin(angle);
        const Vec3 along{c, 0, s}, normal{-s, 0, c};  // normal = along x up
        Real wide = 0;
        for (const Vec3& p : source.positions) wide = std::max(wide, std::fabs(dot(p - middle, along)));
        if (!(wide > Real(0))) continue;
        const Vec3 foot{middle.x, bounds.mn.y, middle.z}, up{0, tall, 0};
        quads.push_back({foot - along * wide, along * (2 * wide), up, normal});
        quads.push_back({foot + along * wide, along * (-2 * wide), up, -normal});
    }
    const Vec3 extent = bounds.size();
    if (settings.top && extent.x > Real(0) && extent.z > Real(0)) {
        quads.push_back({Vec3{bounds.mn.x, middle.y, bounds.mx.z}, Vec3{extent.x, 0, 0}, Vec3{0, 0, -extent.z}, Vec3{0, 1, 0}});
        quads.push_back({Vec3{bounds.mn.x, middle.y, bounds.mn.z}, Vec3{extent.x, 0, 0}, Vec3{0, 0, extent.z}, Vec3{0, -1, 0}});
    }
    if (quads.empty()) {
        error = !settings.top && tall == Real(0) && extent.x > Real(0) && extent.z > Real(0) ? "the model lies flat, so only the quad across shows it, and that was left out"
                                                                                           : "the model is a line or a point; no quad shows it";
        return false;
    }
    // In a grid of square cells, each as large as the widest, V downwards; a cell keeps the proportions of its quad.
    const uint32_t columns = uint32_t(std::ceil(std::sqrt(double(quads.size())))), rows = uint32_t((quads.size() + columns - 1) / columns);
    Real largest = 0;
    for (const Quad& q : quads) largest = std::max({largest, length(q.across), length(q.up)});
    const uint32_t size = std::max<uint32_t>(settings.size, 16);
    const Real gutter = Real(4) / Real(size), cell = Real(1) / Real(std::max(columns, rows)), inner = cell - 2 * gutter;
    for (size_t k = 0; k < quads.size(); ++k) {
        Quad& q = quads[k];
        q.u0 = Real(k % columns) * cell + gutter;
        q.v0 = Real(k / columns) * cell + gutter;
        q.w = inner * length(q.across) / largest;
        q.h = inner * length(q.up) / largest;
    }
    return bakeViews(source, look, quads, size, settings.bake, billboard, result, error);
}

bool bakeImpostor(const Mesh& source, const GltfAppearance& look, const ImpostorSettings& settings, Mesh& quad,
                  MeshLoadInfo& result, Image& normals, Image& depth, Json& description, std::string& error) {
    quad.clear();
    if (source.empty()) {
        error = "there is nothing to make an impostor of";
        return false;
    }
    const Vec3 middle = source.bounds().center();
    Real radius = 0;
    for (const Vec3& p : source.positions) radius = std::max(radius, length(p - middle));
    if (!(radius > Real(0))) {
        error = "the model is a point";
        return false;
    }
    if (settings.frames < 2 || settings.frames > 64 || settings.frameSize < 16 || uint64_t(settings.frames) * settings.frameSize > 8192) {
        error = "frames go from 2 to 64 and their size from 16 pixels, and together at most 8192 pixels";
        return false;
    }
    const uint32_t n = settings.frames, frame = settings.frameSize, size = n * frame;
    const Real cell = Real(1) / Real(n), gutter = Real(2) / Real(size);
    // Frame (column i, row j) looks from the direction that octahedral mapping gives the middle of its cell, +Y up.
    std::vector<Quad> frames;
    Json views = Json::array();
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const Real u = (Real(i) + Real(0.5)) * cell * 2 - 1, v = (Real(j) + Real(0.5)) * cell * 2 - 1;
            Real x, z;
            if (settings.hemisphere) {  // the square turned into the upper half: |x| + |z| <= 1 everywhere
                x = (u + v) / 2;
                z = (u - v) / 2;
            } else {
                x = u;
                z = v;
            }
            Real y = 1 - std::fabs(x) - std::fabs(z);
            if (y < 0) {  // the lower half folds into the corners
                const Real fx = (1 - std::fabs(z)) * (x < 0 ? -1 : 1), fz = (1 - std::fabs(x)) * (z < 0 ? -1 : 1);
                x = fx;
                z = fz;
            }
            const Vec3 d = normalize(Vec3{x, y, z});
            const Vec3 worldUp = std::fabs(d.y) < Real(0.999) ? Vec3{0, 1, 0} : Vec3{0, 0, -1};
            const Vec3 right = normalize(cross(worldUp, d)), up = cross(d, right);
            Quad q{middle - right * radius - up * radius, right * (2 * radius), up * (2 * radius), d};
            q.u0 = Real(i) * cell + gutter;
            q.v0 = Real(j) * cell + gutter;
            q.w = q.h = cell - 2 * gutter;
            frames.push_back(q);
            Json view = Json::object();
            view.set("column", Json::number_(i));
            view.set("row", Json::number_(j));
            view.set("direction", numbers({d.x, d.y, d.z}));
            view.set("up", numbers({up.x, up.y, up.z}));
            views.push(std::move(view));
        }
    }
    depth = Image(size, size, 1, Image::SampleType::UInt16);
    Mesh all;
    if (!bakeViews(source, look, frames, size, settings.bake, all, result, error, &depth, &normals, middle, radius)) return false;
    result.materials = {"impostor"};
    result.appearance->materials.items[0].set("name", Json::string("impostor"));
    // One quad, the frame that looks most nearly along +Z, so that it shows something sensible without the shader.
    size_t front = 0;
    for (size_t k = 0; k < frames.size(); ++k) if (frames[k].normal.z > frames[front].normal.z) front = k;
    addQuad(quad, frames[front]);
    quad.materials.assign(2, 0);
    computeNormals(quad);

    description = Json::object();
    description.set("layout", Json::string(settings.hemisphere ? "hemi-octahedral" : "octahedral"));
    description.set("frames", Json::number_(n));
    description.set("frameSize", Json::number_(frame));
    description.set("imageSize", Json::number_(size));
    description.set("gutter", Json::number_(2));
    description.set("order", Json::string("rows, from the top left"));
    description.set("center", numbers({middle.x, middle.y, middle.z}));
    description.set("radius", Json::number_(double(radius)));
    description.set("quadFrame", Json::number_(double(front)));
    description.set("mapping", Json::string(settings.hemisphere ? "u, v in [-1, 1] across the grid; x = (u + v) / 2, z = (u - v) / 2, y = 1 - |x| - |z|"
                                                                : "u, v in [-1, 1] across the grid; x = u, z = v, y = 1 - |x| - |z|; where y < 0, x and z fold to (1 - |z|) sign x and (1 - |x|) sign z"));
    description.set("pixels", Json::string("a frame shows the square of side 2 * radius around the centre, seen along -direction: from x = gutter to frameSize - gutter "
                                            "along right = cross(up, direction), and as far downwards along -up"));
    description.set("normals", Json::string("in the model's own space, RGB = n * 0.5 + 0.5, turned towards each frame's viewer"));
    description.set("depth", Json::string("along each frame's direction, 0.5 at the centre, 0 and 1 at the radius behind and in front; 16-bit grey"));
    description.set("views", std::move(views));
    return true;
}

}  // namespace optima
