// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <vector>

#include "optima/mesh.h"

namespace optima {

struct GltfAppearance;  // optima/io.h

// ---------------------------------------------------------------- reduction

/// How the targets combine: stop when any target is reached, or only when all are.
enum class StopCondition { Any, All };

/// How the deviation stop target is evaluated.
enum class DeviationMode {
    Exact,           ///< measure the distance both ways: result to original, original vertices to result
    QuadricEstimate, ///< accumulated quadric error: fast, but an average that can miss a large local error
};

/// Where collapsed vertices may be placed.
enum class Placement {
    Optimal,          ///< anywhere minimising the error (creates new vertex data)
    OriginalVertices, ///< keep one endpoint (no new positions: smallest memory footprint)
};

struct SymmetrySettings {
    bool keep = false;        ///< keep the mesh symmetric by collapsing mirrored edges in pairs
    int axis = -1;            ///< 0 = X, 1 = Y, 2 = Z; -1 detects the axis automatically
    Real offset = Real(0);    ///< plane position along the axis; ignored when `autoDetect`
    bool autoDetect = true;   ///< find the axis-aligned plane with the most mirrored vertices
    Real tolerance = Real(1e-4);  ///< matching tolerance relative to the bounding-box diagonal
};

struct SimplifySettings {
    // targets
    bool useTriangleRatio = true;
    Real triangleRatio = Real(0.5);
    bool useTriangleCount = false;
    uint32_t triangleCount = 0;
    bool useMaxDeviation = false;
    Real maxDeviation = Real(0);
    bool useOnScreenSize = false;
    uint32_t onScreenSize = 200;  ///< deviation budget = bounding-box diagonal / onScreenSize
    StopCondition stopCondition = StopCondition::Any;

    // error weights
    Real geometryImportance = Real(1);
    Real normalImportance = Real(1);
    Real textureImportance = Real(1);
    Real colorImportance = Real(0.5);
    bool preserveBoundary = true;

    // behaviour
    DeviationMode deviationMode = DeviationMode::Exact;
    Placement placement = Placement::Optimal;
    /// Given normals stay on the surface they belong to. True replaces them by computed ones, as happens anyway
    /// when the mesh has none.
    bool recomputeNormals = false;
    Real hardAngleDegrees = Real(60);
    bool respectVertexLocks = true;
    /// Refuses folds that build up over several collapses, each within the limit: every triangle is compared with the way
    /// it faced at the start, not after the last collapse. And no collapse joins three locked vertices in a new triangle:
    /// along a jagged locked border those are thin and stand up, and the part beyond the border may make the same one.
    /// For small pieces with much of them locked, as the groups of a cluster hierarchy; it may stop short of the target.
    bool noFolds = false;
    /// Many small open parts that point everywhere (64 or more of at most 8 triangles: the leaves of a tree) are kept or
    /// dropped as a whole, evenly spread, and enlarged to the area they all had. Panes, tiles and decals, which lie like
    /// their neighbours, are not, nor parts with a lock or a weight. Only with a number or ratio of triangles as the target,
    /// without a deviation limit and without symmetry.
    bool keepCardArea = true;
    /// Models of 400,000 triangles or more, with a number or ratio of triangles as the target: eight parts at once first,
    /// borders locked, to twice the target; then the whole. Three to six times faster on eight to ten cores, with the same
    /// or a smaller mean error; the single largest error can differ by about 45% either way, from the order of collapses.
    /// The parts depend on the model alone, so the result is the same on every machine.
    bool inParts = true;
    SymmetrySettings symmetry;

    /// Deviation at which processing must stop (0 = no deviation stop).
    Real deviationLimit(const Mesh& mesh) const;
    /// Triangle count at which processing must stop (0 = no count stop).
    uint32_t triangleTarget(const Mesh& mesh) const;
};

/// Per-vertex influence on the simplifier; both arrays are indexed by input vertex and optional.
struct VertexInfluence {
    std::vector<uint8_t> locks;   ///< 1: the vertex must survive
    std::vector<Real> weights;    ///< importance: 1 = normal, > 1 = keep, < 1 = cheap to remove
};

struct SimplifyResult {
    Index trianglesBefore = 0, trianglesAfter = 0, verticesBefore = 0, verticesAfter = 0;
    size_t collapses = 0, rejectedByValidity = 0, rejectedByDeviation = 0, rejectedByLock = 0;
    Real maxDeviation = Real(0);      ///< largest measured deviation among applied collapses
    bool deviationStopped = false;    ///< stopped because every remaining collapse exceeds the limit
    bool symmetryKept = false;        ///< symmetry was asked for, found, and held to the end
    double seconds = 0;
    const char* queueImplementation = "";  ///< heap that ordered the collapses ("lean-verified" or "native")
    Index cardsBefore = 0, cardsAfter = 0;  ///< see SimplifySettings::keepCardArea
    std::vector<Index> origin;        ///< per output vertex: the input vertex it descends from
};

/// Reduces the triangle count of `input` with quadric-error-metric edge collapses.
/// `respectVertexLocks` is honoured through `influence.locks` when provided.
SimplifyResult simplify(const Mesh& input, Mesh& output, const SimplifySettings& settings,
                        const VertexInfluence* influence = nullptr);

/// Order-preserving map from a double to an unsigned 64-bit key (IEEE-754 total order for
/// non-NaN values: a < b  ⟺  key(a) < key(b)). NaN sorts above +infinity.
uint64_t priorityKeyOf(double value);

// ---------------------------------------------------------------- remeshing

enum class RemeshTarget { OnScreenSize, MaxDeviation };
enum class HoleFilling { None, Low, Medium, High };
/// Which side of the input surface is rebuilt.
enum class RemeshSide { Outside, Inside };

struct RemeshSettings {
    RemeshTarget target = RemeshTarget::OnScreenSize;
    uint32_t onScreenSize = 200;        ///< resolution expressed as on-screen pixel size
    Real maxDeviation = Real(0);        ///< resolution expressed in scene units (with maxDerivedOnScreenSize)
    uint32_t maxDerivedOnScreenSize = 4000;
    Real voxelSize = Real(0);           ///< explicit voxel edge length; 0 derives it from the target
    HoleFilling holeFilling = HoleFilling::Medium;
    /// Deviation budget for the final reduction: 0.15 voxels at 1, or 0.5 when `maxTriangleCount` is set. 0 keeps
    /// the surface as extracted, in which neighbouring triangles may cut each other in narrow corners.
    Real geometricalAccuracy = Real(1);
    uint32_t maxTriangleCount = 0;      ///< 0 = no target; not reached when that would break the accuracy
    RemeshSide side = RemeshSide::Outside;
    bool preserveMaterials = false;     ///< assign each output triangle the material nearest its centroid
};

struct RemeshResult {
    uint32_t gridSize[3] = {0, 0, 0};
    Real voxelSize = Real(0);
    Index trianglesExtracted = 0, trianglesAfterReduction = 0;
    size_t sealedVoxels = 0;      ///< voxels turned solid by hole filling
    double seconds = 0;
};

/// Rebuilds the surface as a closed proxy in which every edge has exactly two triangles (single vertices may still join
/// two parts): solid voxelisation of the input, optional sealing of narrow openings, extraction of its faces with their
/// corners moved onto the input, then reduction. Open parts that enclose nothing and stand alone, such as cloth and leaves,
/// are reduced on their own surface and get a back joined along the border. Both sides of any other sheet, fused with a
/// body, close to another part or with gaps to fill, come from the voxels and may cut each other.
RemeshResult remesh(const Mesh& input, Mesh& output, const RemeshSettings& settings);

/// Removes parts that cannot be reached from outside. The surface is voxelised with `resolution`
/// voxels along the bounding-box diagonal and the free space is flooded from the border; openings
/// wider than about two voxels let the flood in, so `resolution` decides what counts as closed: a part
/// that shows only through narrower slits counts as enclosed. A part is a set of triangles connected
/// through shared positions and goes or stays as a whole, so no surface the flood reaches gets a hole.
/// In doubt it stays: a part that comes within about a voxel of the outer surface is kept.
/// Degenerate triangles go too. Returns the number removed.
Index removeInteriorTriangles(Mesh& mesh, uint32_t resolution = 256);

struct OccluderSettings {
    uint32_t resolution = 128;  ///< voxels along the diagonal of the bounding box; more cover more, also of thin parts
    uint32_t triangles = 256;   ///< the goal; met by giving up volume first, more triangles only after that
};
struct OccluderResult {
    double volumeShare = 0;     ///< of the volume inside the model, counted in voxels; 0 when it encloses none
};
/// A closed mesh for occlusion culling that lies entirely inside the model, so that it never hides what can be seen:
/// made from the voxels that are inside and touch no triangle, less one layer, reduced, and checked triangle by triangle
/// against the model. Where the goal does not fit, it shrinks by further layers. A model with holes encloses nothing and
/// gets none: a hole that were closed could show what the occluder hides. Gaps narrower than a voxel count as closed,
/// such as those around eyes in their sockets. Parts thinner than a few voxels get none, and so do models so far from
/// the origin that their coordinates are about a voxel apart.
OccluderResult makeOccluder(const Mesh& input, Mesh& output, const OccluderSettings& settings = {});

/// By material id; materials beyond the end are opaque and one-sided.
struct VisibilitySettings {
    uint32_t rays = 128;              ///< for each point and side; points are a 256th of the diagonal apart, three or more
    std::vector<uint8_t> seeThrough;  ///< hides nothing: glass, leaves with holes
    std::vector<uint8_t> twoSided;    ///< hides what is on either side; others only what is behind them, as engines draw them
};
/// What the materials of a glTF file say about that.
VisibilitySettings visibilityOf(const GltfAppearance& look);

/// Removes the triangles that cannot be seen from outside, wherever the viewer stands: those that no line from outside
/// meets first and from which no ray gets out on either side. Neighbours of a visible triangle try to reach the same
/// viewer, or one beside it, so that what shows through a window or deep in a pipe is found from what shows near it;
/// one ring around all visible triangles stays as well. It samples: a part seen only through an opening that is very
/// small from where it is can still lose triangles, fewer with more rays. Unlike `removeInteriorTriangles` it also cuts
/// parts that only reach inside. Returns the number removed, degenerate ones included.
Index removeHiddenTriangles(Mesh& mesh, const VisibilitySettings& settings = {});

}  // namespace optima
