// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <vector>

#include "optima/simplify.h"

namespace optima {

/// Small open parts that stand alone, such as the leaves of a tree: each is a few triangles with a picture on it.
/// Collapsing their edges only destroys them, so they are kept or dropped as a whole.
struct CardSet {
    std::vector<std::vector<Index>> cards;  ///< triangles of each, in the order in which they are kept
    std::vector<Index> rest;                ///< all other triangles
};

/// An empty mesh with the attributes of `mesh`, and a copy of one of its triangles for such a mesh, with the vertex
/// numbers it has there.
Mesh emptyLike(const Mesh& mesh);
void copyTriangle(const Mesh& from, Index triangle, const Index (&vertices)[3], Mesh& to);

/// Empty unless the mesh has many of them (64 or more) that point everywhere, as leaves do.
CardSet findCards(const Mesh& mesh, const VertexInfluence* influence);

/// Appends as many of the first cards to `output` as `triangles` allows, each enlarged so that the area of all cards of its
/// material stays. `origin` gets the input vertex of each new one. Returns the number of cards.
Index appendCards(const Mesh& input, const CardSet& set, Index triangles, Mesh& output, std::vector<Index>& origin);

}  // namespace optima
