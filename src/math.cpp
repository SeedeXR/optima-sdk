// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#include "optima/math.h"

#include <cmath>

namespace optima {

bool Quadric::minimum(Vec3& out) const {
    // Cholesky factorisation L L^T = A succeeds iff A is symmetric positive definite,
    // which matches the unique global minimiser theorem in Optima.Quadric.Proofs.
    const double scale = std::fabs(a00) + std::fabs(a11) + std::fabs(a22);  // relative: models come in any unit
    const double tol = 1e-10 * scale;

    if (!(a00 > tol)) return false;
    const double l00 = std::sqrt(a00);
    const double l10 = a01 / l00;
    const double l20 = a02 / l00;

    const double d1 = a11 - l10 * l10;
    if (!(d1 > tol)) return false;
    const double l11 = std::sqrt(d1);
    const double l21 = (a12 - l20 * l10) / l11;

    const double d2 = a22 - l20 * l20 - l21 * l21;
    if (!(d2 > tol)) return false;
    const double l22 = std::sqrt(d2);

    // Solve L y = -b
    const double y0 = -b0 / l00;
    const double y1 = (-b1 - l10 * y0) / l11;
    const double y2 = (-b2 - l20 * y0 - l21 * y1) / l22;

    // Solve L^T x = y
    const double x2 = y2 / l22;
    const double x1 = (y1 - l21 * x2) / l11;
    const double x0 = (y0 - l10 * x1 - l20 * x2) / l00;

    if (!std::isfinite(x0) || !std::isfinite(x1) || !std::isfinite(x2)) return false;
    out = Vec3{Real(x0), Real(x1), Real(x2)};
    return true;
}

Real closestPointOnTriangle(Vec3 p, Vec3 a, Vec3 b, Vec3 c, Real& u, Real& v, Real& w) {
    // Ericson, Real-Time Collision Detection §5.1.5 (Voronoi regions of a triangle).
    const Vec3 ab = b - a;
    const Vec3 ac = c - a;
    const Vec3 ap = p - a;

    const Real d1 = dot(ab, ap);
    const Real d2 = dot(ac, ap);
    if (d1 <= Real(0) && d2 <= Real(0)) {
        u = Real(1);
        v = Real(0);
        w = Real(0);
        return dot(p - a, p - a);
    }

    const Vec3 bp = p - b;
    const Real d3 = dot(ab, bp);
    const Real d4 = dot(ac, bp);
    if (d3 >= Real(0) && d4 <= d3) {
        u = Real(0);
        v = Real(1);
        w = Real(0);
        return dot(p - b, p - b);
    }

    const Real vc = d1 * d4 - d3 * d2;
    if (vc <= Real(0) && d1 >= Real(0) && d3 <= Real(0)) {
        const Real denom = d1 - d3;
        const Real s = denom > Real(0) ? d1 / denom : Real(0);
        u = Real(1) - s;
        v = s;
        w = Real(0);
        const Vec3 q = a + ab * s;
        return dot(p - q, p - q);
    }

    const Vec3 cp = p - c;
    const Real d5 = dot(ab, cp);
    const Real d6 = dot(ac, cp);
    if (d6 >= Real(0) && d5 <= d6) {
        u = Real(0);
        v = Real(0);
        w = Real(1);
        return dot(p - c, p - c);
    }

    const Real vb = d5 * d2 - d1 * d6;
    if (vb <= Real(0) && d2 >= Real(0) && d6 <= Real(0)) {
        const Real denom = d2 - d6;
        const Real s = denom > Real(0) ? d2 / denom : Real(0);
        u = Real(1) - s;
        v = Real(0);
        w = s;
        const Vec3 q = a + ac * s;
        return dot(p - q, p - q);
    }

    const Real va = d3 * d6 - d5 * d4;
    if (va <= Real(0) && (d4 - d3) >= Real(0) && (d5 - d6) >= Real(0)) {
        const Real denom = (d4 - d3) + (d5 - d6);
        const Real s = denom > Real(0) ? (d4 - d3) / denom : Real(0);
        u = Real(0);
        v = Real(1) - s;
        w = s;
        const Vec3 q = b + (c - b) * s;
        return dot(p - q, p - q);
    }

    const Real sum = va + vb + vc;
    if (sum <= Real(1e-30)) {
        // Degenerate triangle: pick closest of the three vertices.
        const Real da = dot(p - a, p - a);
        const Real db = dot(p - b, p - b);
        const Real dc = dot(p - c, p - c);
        if (da <= db && da <= dc) {
            u = 1; v = 0; w = 0;
            return da;
        }
        if (db <= dc) {
            u = 0; v = 1; w = 0;
            return db;
        }
        u = 0; v = 0; w = 1;
        return dc;
    }

    const Real invSum = Real(1) / sum;
    v = vb * invSum;
    w = vc * invSum;
    u = Real(1) - v - w;
    const Vec3 q = a * u + b * v + c * w;
    return dot(p - q, p - q);
}

bool intersectRayTriangle(Vec3 origin, Vec3 dir, Vec3 a, Vec3 b, Vec3 c, Real& t, Real& u, Real& v,
                          bool cullBackfaces) {
    // On which side of each edge the ray passes. Neighbouring triangles compute the same products for their common
    // edge with the signs reversed, so the results are exactly opposite, and no ray slips between them.
    const double p[3][3] = {{double(a.x) - double(origin.x), double(a.y) - double(origin.y), double(a.z) - double(origin.z)},
                            {double(b.x) - double(origin.x), double(b.y) - double(origin.y), double(b.z) - double(origin.z)},
                            {double(c.x) - double(origin.x), double(c.y) - double(origin.y), double(c.z) - double(origin.z)}};
    const double d[3] = {double(dir.x), double(dir.y), double(dir.z)};
    // What is smaller than its own rounding is zero: on the edge, for both neighbours.
    auto side = [&](const double* q, const double* r) {
        double value = 0, size = 0;
        for (int k = 0; k < 3; ++k) {
            const double x = q[(k + 1) % 3] * r[(k + 2) % 3], y = q[(k + 2) % 3] * r[(k + 1) % 3];
            value += d[k] * (x - y);
            size += std::fabs(d[k]) * (std::fabs(x) + std::fabs(y));
        }
        return std::fabs(value) <= 1e-15 * size ? 0.0 : value;
    };
    const double wa = side(p[2], p[1]), wb = side(p[0], p[2]), wc = side(p[1], p[0]);
    if ((wa < 0 || wb < 0 || wc < 0) && (cullBackfaces || wa > 0 || wb > 0 || wc > 0)) return false;
    const double sum = wa + wb + wc;
    if (!(sum != 0)) return false;  // seen edge on

    auto along = [&](const double* q) { return q[0] * d[0] + q[1] * d[1] + q[2] * d[2]; };
    const double distance = (wa * along(p[0]) + wb * along(p[1]) + wc * along(p[2])) / (sum * along(d));
    if (!(distance >= 0)) return false;
    t = Real(distance);
    u = std::clamp(Real(wb / sum), Real(0), Real(1));
    v = std::clamp(Real(wc / sum), Real(0), Real(1) - u);
    return true;
}

}  // namespace optima
