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
    const Vec3 e1 = b - a;
    const Vec3 e2 = c - a;
    const Vec3 pvec = cross(dir, e2);
    const Real det = dot(e1, pvec);

    // Parallel to the plane, judged by the angle and not by the size of the triangle or the ray.
    if (cullBackfaces && det <= Real(0)) return false;
    if (std::fabs(det) < Real(1e-4) &&  // larger ones pass for any triangle of a usual size
        double(det) * double(det) <= 1e-16 * double(dot(e1, e1)) * double(dot(e2, e2)) * double(dot(dir, dir))) return false;

    const Real invDet = Real(1) / det;
    const Vec3 tvec = origin - a;
    const Real bu = dot(tvec, pvec) * invDet;
    if (bu < Real(-1e-6) || bu > Real(1) + Real(1e-6)) return false;

    const Vec3 qvec = cross(tvec, e1);
    const Real bv = dot(dir, qvec) * invDet;
    if (bv < Real(-1e-6) || bu + bv > Real(1) + Real(1e-6)) return false;

    const Real bt = dot(e2, qvec) * invDet;
    if (bt < Real(0)) return false;

    t = bt;
    u = std::clamp(bu, Real(0), Real(1));
    v = std::clamp(bv, Real(0), Real(1) - u);
    return true;
}

}  // namespace optima
