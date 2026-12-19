// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

// Umbrella header: includes the whole public API.

#include "optima/bake.h"
#include "optima/clusters.h"
#include "optima/fpmath.h"
#include "optima/image.h"
#include "optima/io.h"
#include "optima/math.h"
#include "optima/mesh.h"
#include "optima/pipeline.h"
#include "optima/platform.h"
#include "optima/report.h"
#include "optima/simplify.h"
#include "optima/spatial.h"

#define OPTIMA_VERSION_MAJOR 0
#define OPTIMA_VERSION_MINOR 3
#define OPTIMA_VERSION_PATCH 0

namespace optima {
inline constexpr const char* versionString() { return "0.3.0"; }
}  // namespace optima
