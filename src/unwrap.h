// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <vector>

#include "optima/mesh.h"

namespace optima {

/// A connected piece of surface laid flat: `uv` holds three corners per triangle, in scene units.
struct FlatChart {
    std::vector<Index> triangles;
    std::vector<Vec2> uv;
};

/// Turns flat charts into fewer and better ones: each is relaxed, taken apart where it covers itself,
/// and joined with neighbours while the result stays a single sheet without flips or overlaps whose
/// stretch (symmetric Dirichlet, see measureStretch) is at most `maxStretch`. Triangles of different
/// materials stay apart when `separateByMaterial` is set. Independent of the number of threads.
std::vector<FlatChart> refineCharts(const Mesh& mesh, std::vector<FlatChart> charts, Real maxStretch, bool separateByMaterial);

}  // namespace optima
