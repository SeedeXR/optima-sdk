// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include "optima/math.h"

namespace optima::fp {

// Elementary functions whose results are the same bits on every platform.
//
// The C library's single-precision functions are not correctly rounded and the systems disagree:
// over 2^22 inputs per function, Apple's libm and glibc returned different results for acosf,
// asinf, atanf, sinf, cosf, tanf, powf, expf and logf, while their double-precision versions
// agreed (docs/results/reproducibility.md). Any output that depends on such a call therefore
// differs between platforms. These functions use IEEE-754 double arithmetic only: series with
// exact rational coefficients, range reductions whose products are exact, and sqrt. Together with
// OPTIMA_FP_CONTRACT=OFF (the default), which forbids fusing multiply-add pairs, every compiler
// and platform evaluates the same operations in the same order and returns the same bits.
//
// Errors are relative to the C library's double-precision functions: below 2^-45 for acos, sin
// and cos over all float arguments (sin and cos reduce exactly while |x| < 2^20 and fall back to
// the C library beyond), and below 2^-42 for exp, log, pow and cbrt over the float range.

/// Inverse cosine in [0, pi]; NaN outside [-1, 1].
Real acos(Real x);

/// Sine and cosine. Arguments of magnitude at least 2^20 use the C library.
Real sin(Real x);
Real cos(Real x);

Real exp(Real x);           ///< exp(-inf) = 0, overflow to +inf
Real log(Real x);           ///< log(0) = -inf, NaN for negative x
Real pow(Real x, Real y);   ///< x < 0 needs an integral y; otherwise NaN
double cbrt(double x);      ///< cube root, exact sign

}  // namespace optima::fp
