// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <vector>

#include "optima/image.h"
#include "optima/io.h"
#include "optima/mesh.h"
#include "optima/simplify.h"
#include "optima/spatial.h"

namespace optima {

// ---------------------------------------------------------------- texture atlases

/// How charts are obtained.
enum class ChartMode {
    PreserveIslands,  ///< keep the existing "uv" islands (and material groups), re-pack them
    Regenerate,       ///< segment the surface and parameterise each chart from scratch
};

struct AtlasSettings {
    uint32_t width = 1024, height = 1024;
    uint32_t gutter = 4;                 ///< minimum empty pixels between charts
    ChartMode mode = ChartMode::PreserveIslands;
    bool separateByMaterial = true;      ///< charts never span two materials
    bool allowRotation = true;           ///< try right-angle rotations to tighten the layout
    Real maxStretch = Real(0);           ///< Regenerate: largest stretch within a chart (0 = 0.3)
    uint32_t seedLimit = 0;              ///< Regenerate: chart seeds per unit of normal spread (0 = auto)
};

struct AtlasResult {
    uint32_t charts = 0;
    bool fits = true;                    ///< false: the charts overlap, the atlas is too small for them
    uint32_t mappedTriangles = 0;        ///< triangles that received UVs (all of them, unless the mesh is empty)
    Real fillRatio = Real(0);            ///< covered fraction of the atlas
    Real maxStretch = Real(0), meanStretch = Real(0);  ///< symmetric-Dirichlet energy per chart
    double seconds = 0;
};

/// Replaces the "uv" attribute of `mesh` with a non-overlapping atlas layout.
AtlasResult generateAtlas(Mesh& mesh, const AtlasSettings& settings);

/// Symmetric Dirichlet stretch of the "uv" attribute: 0 = perfect isometry, 1 = area-preserving
/// but sheared, → ∞ when flipped or degenerate. Returns {max, mean} over triangles.
std::pair<Real, Real> measureStretch(const Mesh& mesh);

// ---------------------------------------------------------------- mapping image

/// Per-texel correspondence between a processed mesh (with its atlas) and a source surface.
class MappingImage {
public:
    uint32_t width = 0, height = 0;
    std::vector<Index> triangle;     ///< source triangle id per texel, kInvalidIndex when unmapped
    std::vector<Real> bary;          ///< (u, v) per texel: point = (1-u-v) a + u b + v c

    MappingImage() = default;
    MappingImage(uint32_t w, uint32_t h) { reset(w, h); }

    void reset(uint32_t w, uint32_t h);
    bool mapped(uint32_t x, uint32_t y) const { return triangle[size_t(y) * width + x] != kInvalidIndex; }
    size_t mappedCount() const;
    Vec3 sourcePoint(const Mesh& source, uint32_t x, uint32_t y) const;
    /// Barycentric attribute of the source mesh at a texel, written to `out` (`dim` values).
    void sampleSource(const Mesh& source, int attribute, uint32_t x, uint32_t y, Real* out) const;
};

/// How source surface points are found for a processed mesh.
enum class ProjectionMode {
    ClosestPoint,  ///< nearest point on the source surface (robust for small deviations)
    Raycast,       ///< cast along the negative surface normal; falls back to ClosestPoint on a miss
};

struct MappingSettings {
    ProjectionMode projection = ProjectionMode::ClosestPoint;
    Real searchDistance = Real(0);     ///< maximum search distance; 0 = a few percent of the model
    uint32_t supersample = 1;          ///< samples per texel axis when rasterising (1, 2 or 4)
};

/// Rasterises the processed mesh's atlas triangles and projects each texel onto `source`.
void buildMappingImage(const Mesh& processed, const Mesh& source, const MeshQuery& sourceQuery,
                       const MappingSettings& settings, MappingImage& mapping);

/// Reduction mapping: uses the vertex origin map so texels are projected through the *original*
/// positions of the processed vertices (exact for pure edge-collapse output).
void buildMappingImageFromOrigin(const Mesh& processed, const std::vector<Index>& origin, const Mesh& source,
                                 const MappingSettings& settings, MappingImage& mapping);

// ---------------------------------------------------------------- baking

enum class FillMode { None, Nearest, Interpolate };

struct BakeSettings {
    uint32_t supersample = 4;        ///< samples per texel axis for colour/normal casting (1, 2, 4)
    uint32_t dilation = 4;           ///< pixels of padding grown into unmapped areas
    FillMode fill = FillMode::Interpolate;
    bool outputSRGB = true;          ///< colour outputs are gamma encoded
    bool flipGreen = false;          ///< normal maps: false = green points up (OpenGL, glTF), true = down (DirectX)
    bool distances = false;          ///< displacement: the distances themselves, 32-bit floats, as for EXR; no scale
};

/// Samples a source texture through the source mesh's "uv" attribute.
bool bakeColor(const Mesh& source, const Image& texture, const MappingImage& mapping, const BakeSettings& settings,
               Image& out);
/// Tangent-space normal map of the source surface, expressed in the processed mesh's tangent frames.
/// `sourceNormals`, one for each texel, take the place of those of the source.
bool bakeNormals(const Mesh& source, const Mesh& processed, const MappingImage& mapping,
                 const BakeSettings& settings, Image& out, const std::vector<Vec3>* sourceNormals = nullptr);
/// One set of images for the "uv" of `processed` from all materials of the source: colour, roughness, metal, occlusion,
/// normals and glow. `processed` gets new material numbers: one material, or one each for opaque, cut-out and transparent,
/// one-sided and two-sided parts, which share the images. Its vertex colours go, those of the source are in the images. `result` gets the materials, and warnings about what they cannot
/// show. Needs images that `loadImage` reads.
/// With `coverage`, one grey value per texel, the result is one cut-out material whose alpha is that. `occlusion`, one
/// grey value per texel, darkens its colour. With `objectNormals`, the normals go there instead, in the model's own space
/// as RGB = n * 0.5 + 0.5 and turned to the side that each texel's triangle of `processed` faces, and not into a material.
bool bakeMaterials(const Mesh& source, const GltfAppearance& look, const MeshQuery& sourceQuery, const MappingImage& mapping,
                   const BakeSettings& settings, Mesh& processed, MeshLoadInfo& result, std::string& error,
                   const Image* coverage = nullptr, const Image* occlusion = nullptr, Image* objectNormals = nullptr);

struct BillboardSettings {
    uint32_t planes = 3;      ///< vertical quads through the middle, at even angles around the up axis (+Y), one per side
    bool top = true;          ///< and one across, for views from above: three vertical planes show little from there
    uint32_t size = 1024;     ///< of the images
    BakeSettings bake;
};
/// A stand-in for far away: quads that show the model as seen square to each, in colour with its cut-out, roughness,
/// metal and normals, in one cut-out material. Each side of a plane is a quad of its own, with the view from that side.
/// The colour is darkened by how little sky each point sees, as a crown is within from the shadows of its leaves. Rays pass through what the materials cut out or make
/// transparent, so the holes of leaves stay holes. `look` may be empty for files without materials.
bool bakeBillboards(const Mesh& source, const GltfAppearance& look, const BillboardSettings& settings, Mesh& billboard,
                    MeshLoadInfo& result, std::string& error);

struct CloudSettings {
    uint32_t planes = 48;   ///< at most this many planes (64 at most), a quad for each side
    Real tolerance = 0.02;  ///< how far a triangle may lie from its plane, as a share of the bounding box diagonal
    Real maxAngle = 60;     ///< degrees a triangle may lean against its plane
    uint32_t size = 1024;   ///< of the images
    BakeSettings bake;
};
/// A billboard cloud (Decoret et al. 2003): planes that the triangles vote for by their area seen square to the plane,
/// those within the tolerance and angle; the best plane takes its triangles, and so on. What fits no plane goes to the
/// nearest. Each plane shows only its own triangles, on a quad for each side, in one cut-out material as billboards.
bool bakeBillboardCloud(const Mesh& source, const GltfAppearance& look, const CloudSettings& settings, Mesh& cloud,
                        MeshLoadInfo& result, std::string& error);

struct ImpostorSettings {
    uint32_t frames = 12;     ///< views along each side of the grid: frames x frames in all
    bool hemisphere = true;   ///< views from above only (+Y); for things that stand on the ground. Twice the detail
    uint32_t frameSize = 128; ///< of one frame; the images are frames x frameSize square, at most 8192
    BakeSettings bake;
};
/// An octahedral impostor: the model seen from frames x frames directions spread over the sphere or the upper half, one
/// square frame each, all as large as the bounding sphere, laid out by octahedral mapping (Brucks 2018). Writes the colour
/// with alpha, roughness and metal into `result`'s material, normals in the model's own space and the depth in front of
/// the middle (0.5) in units of the radius as separate images, and `description`: the layout and, for each frame, its
/// direction and up vector, so that a runtime need not know the mapping. `quad` faces the first view; an impostor shader
/// turns it to the viewer and blends the three frames nearest to the view.
bool bakeImpostor(const Mesh& source, const GltfAppearance& look, const ImpostorSettings& settings, Mesh& quad,
                  MeshLoadInfo& result, Image& normals, Image& depth, Json& description, std::string& error);
/// Distance from the processed surface to the source along the processed normal, outwards positive, as a
/// 16-bit grey image: 0.5 + 0.5 * distance / scale. A `scale` of 0 is set to the largest distance found. With
/// `settings.distances` the image holds the distances in the units of the model as 32-bit floats, and `scale` is 1.
/// The image means nothing without its scale. Project with ProjectionMode::Raycast for exact results.
bool bakeDisplacement(const Mesh& source, const Mesh& processed, const MappingImage& mapping, const BakeSettings& settings,
                      Real& scale, Image& out);
/// Opacity of everything within `searchDistance` (0 = 5% of the diagonal) of the processed surface along
/// its normal, all layers composited: 1 = opaque, 8-bit grey. `texture` gives the opacity of the source
/// in its last channel (its only one for a grey image); without one the source is opaque.
bool bakeOpacity(const Mesh& source, const Image* texture, const MeshQuery& sourceQuery, const Mesh& processed,
                 uint32_t width, uint32_t height, Real searchDistance, const BakeSettings& settings, Image& out);
/// Ambient occlusion by cosine-weighted hemisphere ray casting against the source surface.
bool bakeAmbientOcclusion(const Mesh& source, const MeshQuery& sourceQuery, const MappingImage& mapping,
                          uint32_t rays, Real maxDistance, const BakeSettings& settings, Image& out);
/// Bakes the source "color" corner attribute into a texture.
bool bakeVertexColors(const Mesh& source, const MappingImage& mapping, const BakeSettings& settings, Image& out);

/// Copies covered texels outward by `pixels` rings (only into unmapped texels).
void dilateImage(Image& image, const MappingImage& mapping, uint32_t pixels);
/// Fills unmapped texels from mapped neighbours. `Nearest` copies, `Interpolate` blends the
/// closest mapped texels in a growing frontier.
void fillUnmapped(Image& image, const MappingImage& mapping, FillMode mode);

/// Orthonormal tangent frame for a triangle; returns false for degenerate UVs.
bool triangleTangentFrame(Vec3 p0, Vec3 p1, Vec3 p2, Vec2 uv0, Vec2 uv1, Vec2 uv2, Vec3& tangent, Vec3& bitangent);

// ---------------------------------------------------------------- level-of-detail chains

struct LodLevel {
    Real triangleRatio = Real(0.5);
    uint32_t triangleCount = 0;      ///< used when > 0 and triangleRatio <= 0
    Real maxDeviation = Real(0);
    uint32_t onScreenSize = 0;
};

struct LodLevelOutput {
    Mesh mesh;
    SimplifyResult info;
};

/// Builds `levels.length()` successive reductions. Every level is produced from the *original*
/// mesh (not from the previous level) so errors do not compound.
std::vector<LodLevelOutput> buildLodChain(const Mesh& original, const SimplifySettings& base,
                                          const std::vector<LodLevel>& levels);

}  // namespace optima
