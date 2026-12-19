// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <string>
#include <vector>

#include "optima/mesh.h"

namespace optima {

struct ClusterSettings {
    uint32_t maxTriangles = 128;  ///< per cluster
    /// Per cluster, counted by position: where corners of one position differ in normal or texture coordinates, a GPU
    /// needs more vertices than this.
    uint32_t maxVertices = 128;
    uint32_t groupSize = 8;       ///< clusters reduced together, their outer border locked
};

/// A cluster of a level of detail: a run of triangles of `ClusterLod::mesh`, how far it may lie from the full model
/// (`error`, 0 at level 0) and the sphere to judge that error with, and the same for its parent (`parentError` is
/// infinite for the coarsest). Draw a cluster when its error, seen from the view at its sphere, is small enough and its
/// parent's, at the parent's sphere, is not. The clusters made together share one error and one sphere, errors never
/// fall from child to parent and spheres contain their children's, so neighbours choose consistently and the clusters
/// drawn meet without cracks.
struct Cluster {
    Index firstTriangle = 0, triangleCount = 0;
    uint32_t level = 0;
    Real error = 0;
    Vec3 center{};
    Real radius = 0;
    Real parentError = 0;
    Vec3 parentCenter{};
    Real parentRadius = 0;
};

struct ClusterLod {
    Mesh mesh;                      ///< every level, one cluster after another
    std::vector<Cluster> clusters;  ///< in the order of their triangles
};

/// A hierarchy of clusters for continuous level of detail (Karis et al., "Nanite: A Deep Dive", 2021): the model in
/// clusters within the limits; then, level by level, groups of neighbouring clusters with their outer border locked are
/// reduced to half and split into clusters again, until one is left. Clusters in eight groups that got no smaller stay
/// as they are, as roots. Deterministic: the same bytes on every machine and with any number of threads. Fails on indices
/// out of range, attributes of the wrong size and positions that are not numbers.
bool buildClusterLod(const Mesh& input, const ClusterSettings& settings, ClusterLod& out, std::string& error);

}  // namespace optima
