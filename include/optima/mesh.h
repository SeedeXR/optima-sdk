// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <string>
#include <vector>

#include "optima/math.h"

namespace optima {

/// Well-known corner attribute names. Any other name is treated as a user attribute.
namespace attr {
inline constexpr const char* kNormal = "normal";  ///< dim 3
/// dim 2, primary texture coordinates. (0,0) is the top-left corner of the image and V points down,
/// as in glTF; the OBJ and PLY codecs convert from and to their V-up convention.
inline constexpr const char* kUv = "uv";
inline constexpr const char* kUv1 = "uv1";       ///< dim 2, second set of glTF, for light maps and the like
inline constexpr const char* kColor = "color";    ///< dim 4 (linear RGBA)
}  // namespace attr

/// Per-corner (triangle-vertex) attribute stream: `triangleCount * 3 * dim` floats, triangle-major.
struct CornerAttribute {
    std::string name;
    uint32_t dim = 0;
    std::vector<Real> data;

    bool empty() const { return data.empty(); }
    /// Pointer to the `dim` values of corner `k` (0..2) of triangle `t`.
    Real* at(Index t, uint32_t k) { return data.data() + (size_t(t) * 3 + k) * dim; }
    const Real* at(Index t, uint32_t k) const { return data.data() + (size_t(t) * 3 + k) * dim; }
    void resizeFor(Index triangleCount) { data.resize(size_t(triangleCount) * 3 * dim); }
    bool operator==(const CornerAttribute& o) const {
        return name == o.name && dim == o.dim && data == o.data;
    }
    bool operator!=(const CornerAttribute& o) const { return !(*this == o); }
};

/// Indexed triangle mesh with per-vertex positions and named per-corner attributes.
///
/// Vertices are shared positions; discontinuous data (UV seams, hard normals) is expressed by
/// giving the corners of a shared vertex different attribute values. Triangles are
/// counter-clockwise when viewed from the front.
class Mesh {
public:
    std::vector<Vec3> positions;              ///< per vertex
    std::vector<Index> indices;               ///< 3 per triangle, vertex ids
    std::vector<Index> materials;             ///< per triangle; empty, or exactly one id per triangle
    std::vector<CornerAttribute> corner;      ///< named per-corner attribute streams

    Mesh() = default;

    Index vertexCount() const { return Index(positions.size()); }
    Index triangleCount() const { return Index(indices.size() / 3); }
    bool empty() const { return triangleCount() == 0; }

    /// Index of the attribute called `name`, or -1.
    int findAttribute(const char* name) const;
    /// Finds or appends an attribute stream of the given dimension. Existing data is zero-filled.
    int requireAttribute(const char* name, uint32_t dim);
    void removeAttribute(const char* name);

    Index addVertex(Vec3 p) {
        positions.push_back(p);
        return vertexCount() - 1;
    }
    /// Appends a triangle; corner attributes of the new corners are zero-initialised.
    Index addTriangle(Index a, Index b, Index c, Index material = 0);

    void reserve(Index vertices, Index triangles);
    void clear();
    /// Appends every triangle of `other`, re-basing vertex ids; attributes are unioned by name.
    bool append(const Mesh& other);

    /// Removes triangles referencing out-of-range vertices or repeating a vertex.
    Index removeDegenerateTriangles();
    /// Drops unreferenced vertices and renumbers the rest. Returns the new vertex count.
    Index compact();
    /// Reverses the winding of every triangle and negates the "normal" attribute.
    void flipOrientation();

    AABB bounds() const;
    Real surfaceArea() const;
    /// Fills `material` with zeroes so every triangle carries a material id.
    void ensureMaterials();

    bool operator==(const Mesh& o) const {
        return positions == o.positions && indices == o.indices && materials == o.materials && corner == o.corner;
    }
    bool operator!=(const Mesh& o) const { return !(*this == o); }
};

/// Cone-of-neighbours adjacency, built once for a static mesh: O(T) expected time.
/// Half-edge h = 3*t + k runs from vertex indices[prev(h)] to indices[h].
class Topology {
public:
    static constexpr Index kNone = kInvalidIndex;

    std::vector<Index> opposite;   ///< per half-edge: opposite half-edge, or kNone on an open boundary
    std::vector<Index> vertexEdge; ///< per vertex: one outgoing half-edge, or kNone

    void build(const Mesh& mesh);

    static Index triangleOf(Index h) { return h / 3; }
    static Index cornerOf(Index h) { return h % 3; }
    static Index next(Index h) { return (h % 3 == 2) ? h - 2 : h + 1; }
    static Index prev(Index h) { return (h % 3 == 0) ? h + 2 : h - 1; }
    Index source(const Mesh& m, Index h) const { return m.indices[prev(h)]; }
    Index target(const Mesh& m, Index h) const { return m.indices[h]; }
    bool isBoundary(Index h) const { return opposite[h] == kNone; }

    /// True when every edge is used by at most two triangles.
    bool isManifold(const Mesh& mesh) const;

    /// Signed volume enclosed by a closed, consistently oriented mesh (0 for open meshes).
    static Real enclosedVolume(const Mesh& mesh);
    /// Euler characteristic V - E + F (E counted as distinct undirected edges).
    static long long eulerCharacteristic(const Mesh& mesh);
    /// Number of undirected edges used by exactly one triangle.
    static size_t boundaryEdgeCount(const Mesh& mesh);
};

// ---------------------------------------------------------------- repair

struct WeldSettings {
    Real distance = Real(0);          ///< weld distance; 0 chooses 1e-6 * bounding-box diagonal
    bool onlyWithinMaterial = false;  ///< never weld across a material boundary
};

/// Merges vertices closer than `settings.distance`. Returns the number of merged vertices.
Index weldVertices(Mesh& mesh, const WeldSettings& settings = {});

struct TJunctionReport {
    Index splitEdges = 0;    ///< open edges that received at least one vertex
    Index skippedEdges = 0;  ///< open edges left alone because the split would fold or overlap the surface
};

/// Closes cracks where a vertex lies on the open edge of another triangle without being part of it:
/// the triangle is split there, reusing the vertex. No vertex moves and every attribute keeps its
/// value at every point. `distance` is how far the vertex may lie from the edge; 0 means 1e-6 of the
/// bounding-box diagonal. Weld first: vertices within `distance` of an edge's end are not considered.
TJunctionReport removeTJunctions(Mesh& mesh, Real distance = Real(0));

/// Splits vertices so that corners sharing a vertex have identical attributes (the "packed"
/// representation used by exporters that have no per-corner attributes). Returns the new vertex count.
Index splitVertexSeams(Mesh& mesh);

enum class NormalWeighting { None, Area, Angle };

struct NormalSettings {
    Real hardAngleDegrees = Real(60);     ///< edges above this angle are hard: corners are split there
    NormalWeighting weighting = NormalWeighting::Angle;
    bool keepExisting = false;            ///< recompute only when the attribute does not exist
};

/// Recomputes the "normal" corner attribute from geometry, splitting vertices along hard edges.
void computeNormals(Mesh& mesh, const NormalSettings& settings = {});

struct OrientationReport {
    Index components = 0;          ///< connected components processed
    Index flippedTriangles = 0;    ///< triangles that were re-wound
    size_t openEdges = 0;          ///< boundary half-edges (0 for a watertight mesh)
};

/// Makes winding consistent within each connected component and orients closed components outward.
/// Corners are re-ordered in place; per-corner attributes follow their corner.
OrientationReport fixOrientation(Mesh& mesh);

enum class ValidationIssue : uint32_t {
    None = 0,
    IndexOutOfRange = 1,
    DegenerateIndex = 2,
    ZeroAreaTriangle = 4,
    AttributeSizeMismatch = 8,
    MaterialSizeMismatch = 16,
    NonFinitePosition = 32,
};

struct ValidationOptions {
    bool checkZeroArea = true;
    Real zeroAreaEpsilon = Real(1e-16);  ///< relative to the squared bounding-box diagonal
};

/// Bit set of ValidationIssue values found in `mesh`.
uint32_t validate(const Mesh& mesh, const ValidationOptions& options = {});
const char* validationIssueName(ValidationIssue issue);

}  // namespace optima
