// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <algorithm>

#include "optima/fpmath.h"

namespace optima {

inline Real linearToSRGB(Real c) {
    c = std::clamp(c, Real(0), Real(1));
    return c <= Real(0.0031308) ? c * Real(12.92) : Real(1.055) * fp::pow(c, Real(1.0 / 2.4)) - Real(0.055);
}

inline Real srgbToLinear(Real c) {
    c = std::clamp(c, Real(0), Real(1));
    return c <= Real(0.04045) ? c / Real(12.92) : fp::pow((c + Real(0.055)) / Real(1.055), Real(2.4));
}

}  // namespace optima
