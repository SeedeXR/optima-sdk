// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
#pragma once

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <limits>

// Every float and double operation must round to its own type: reproducible output and the rounding proofs
// (proofs/Optima/Rounding) assume it. x87 excess precision does not.
#if defined(FLT_EVAL_METHOD) && FLT_EVAL_METHOD != 0
#error "optima needs FLT_EVAL_METHOD 0: each floating-point operation rounded to its own type"
#endif

namespace optima {

/// Single-precision is used for stored geometry; the simplifier accumulates in double.
using Real = float;
using Index = uint32_t;
constexpr Index kInvalidIndex = ~Index{0};

// ---------------------------------------------------------------- vectors

struct Vec2 {
    Real x{0}, y{0};
    constexpr Vec2() = default;
    constexpr Vec2(Real px, Real py) : x(px), y(py) {}
    constexpr Real operator[](int i) const { return i == 0 ? x : y; }
    constexpr Real& operator[](int i) { return i == 0 ? x : y; }
    constexpr bool operator==(const Vec2&) const = default;
};

struct Vec3 {
    Real x{0}, y{0}, z{0};
    constexpr Vec3() = default;
    constexpr Vec3(Real px, Real py, Real pz) : x(px), y(py), z(pz) {}
    constexpr explicit Vec3(Real s) : x(s), y(s), z(s) {}
    constexpr Real operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
    constexpr Real& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
    constexpr bool operator==(const Vec3&) const = default;
    static constexpr Vec3 zero() { return {}; }
};

struct Vec4 {
    Real x{0}, y{0}, z{0}, w{0};
    constexpr Vec4() = default;
    constexpr Vec4(Real px, Real py, Real pz, Real pw) : x(px), y(py), z(pz), w(pw) {}
    constexpr Real operator[](int i) const { return i == 0 ? x : (i == 1 ? y : (i == 2 ? z : w)); }
    constexpr Real& operator[](int i) { return i == 0 ? x : (i == 1 ? y : (i == 2 ? z : w)); }
    constexpr bool operator==(const Vec4&) const = default;
};

constexpr Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
constexpr Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
constexpr Vec3 operator-(Vec3 a) { return {-a.x, -a.y, -a.z}; }
constexpr Vec3 operator*(Vec3 a, Real s) { return {a.x * s, a.y * s, a.z * s}; }
constexpr Vec3 operator*(Real s, Vec3 a) { return a * s; }
constexpr Vec3 operator/(Vec3 a, Real s) { return {a.x / s, a.y / s, a.z / s}; }
constexpr Vec3& operator+=(Vec3& a, Vec3 b) { a = a + b; return a; }
constexpr Vec3& operator-=(Vec3& a, Vec3 b) { a = a - b; return a; }
constexpr Vec3& operator*=(Vec3& a, Real s) { a = a * s; return a; }

constexpr Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
constexpr Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
constexpr Vec2 operator*(Vec2 a, Real s) { return {a.x * s, a.y * s}; }
constexpr Vec2 operator*(Real s, Vec2 a) { return a * s; }
constexpr Vec2 operator/(Vec2 a, Real s) { return {a.x / s, a.y / s}; }

inline Real dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Real dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline Real length(Vec3 a) { return std::sqrt(dot(a, a)); }
inline Real length(Vec2 a) { return std::sqrt(dot(a, a)); }
inline Real distance(Vec3 a, Vec3 b) { return length(b - a); }

/// Unit-length copy, or the zero vector when `a` is (near) zero length.
inline Vec3 normalize(Vec3 a) {
    Real len = length(a);
    return len > Real(1e-30) ? a / len : Vec3::zero();
}
inline Vec2 normalize(Vec2 a) {
    Real len = length(a);
    return len > Real(1e-30) ? a / len : Vec2{0, 0};
}
inline Vec3 lerp(Vec3 a, Vec3 b, Real t) { return a + (b - a) * t; }

/// Unnormalized geometric normal of triangle (a,b,c) (right-handed, counter-clockwise winding).
inline Vec3 triangleNormal(Vec3 a, Vec3 b, Vec3 c) { return cross(b - a, c - a); }
inline Real triangleArea(Vec3 a, Vec3 b, Vec3 c) { return Real(0.5) * length(triangleNormal(a, b, c)); }
inline Real triangleArea(Vec2 a, Vec2 b, Vec2 c) {
    return Real(0.5) * std::fabs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
}

// ---------------------------------------------------------------- matrices

/// Row-major 3x3 matrix.
struct Mat3 {
    Real m[9]{1, 0, 0, 0, 1, 0, 0, 0, 1};
    constexpr Real& at(int r, int c) { return m[r * 3 + c]; }
    constexpr Real at(int r, int c) const { return m[r * 3 + c]; }
    static constexpr Mat3 identity() { return {}; }
    static constexpr Mat3 zero() { return {{0, 0, 0, 0, 0, 0, 0, 0, 0}}; }
    static constexpr Mat3 diagonal(Real a, Real b, Real c) { return {{a, 0, 0, 0, b, 0, 0, 0, c}}; }

    constexpr Vec3 operator*(Vec3 v) const {
        return {m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z,
                m[6] * v.x + m[7] * v.y + m[8] * v.z};
    }
    constexpr Mat3 operator*(const Mat3& o) const {
        Mat3 r = zero();
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                for (int k = 0; k < 3; ++k) r.at(i, j) += at(i, k) * o.at(k, j);
        return r;
    }
    constexpr Mat3 transposed() const {
        return {{m[0], m[3], m[6], m[1], m[4], m[7], m[2], m[5], m[8]}};
    }
    constexpr Mat3 operator*(Real s) const {
        Mat3 r = *this;
        for (auto& v : r.m) v *= s;
        return r;
    }
    constexpr Vec3 row(int r) const { return {m[r * 3], m[r * 3 + 1], m[r * 3 + 2]}; }
};

/// Double-precision symmetric quadratic form used for error accumulation:
///   e(v) = v^T A v + 2 b.v + c   with A = [[a00,a01,a02],[a01,a11,a12],[a02,a12,a22]].
struct Quadric {
    double a00 = 0, a01 = 0, a02 = 0, a11 = 0, a12 = 0, a22 = 0;
    double b0 = 0, b1 = 0, b2 = 0;
    double c = 0;

    /// Quadric whose error is w * (n . v - d)^2 — the squared distance to the plane n.x = d for unit n.
    static Quadric plane(double nx, double ny, double nz, double d, double w) {
        Quadric q;
        q.a00 = w * nx * nx; q.a01 = w * nx * ny; q.a02 = w * nx * nz;
        q.a11 = w * ny * ny; q.a12 = w * ny * nz; q.a22 = w * nz * nz;
        q.b0 = -w * d * nx; q.b1 = -w * d * ny; q.b2 = -w * d * nz;
        q.c = w * d * d;
        return q;
    }

    static Quadric plane(Vec3 n, double d, double w) { return plane(n.x, n.y, n.z, d, w); }

    /// Sum of two quadrics; the error of the sum is the sum of the errors (proved in Optima.Quadric.Proofs).
    Quadric& operator+=(const Quadric& o) {
        a00 += o.a00; a01 += o.a01; a02 += o.a02; a11 += o.a11; a12 += o.a12; a22 += o.a22;
        b0 += o.b0; b1 += o.b1; b2 += o.b2; c += o.c;
        return *this;
    }
    Quadric& operator-=(const Quadric& o) {
        a00 -= o.a00; a01 -= o.a01; a02 -= o.a02; a11 -= o.a11; a12 -= o.a12; a22 -= o.a22;
        b0 -= o.b0; b1 -= o.b1; b2 -= o.b2; c -= o.c;
        return *this;
    }
    friend Quadric operator+(Quadric a, const Quadric& b) { return a += b; }

    /// error(v) = v'Av + 2 b'v + c with A = [[a00,a01,a02],[a01,a11,a12],[a02,a12,a22]].
    /// The cross terms carry the factor 2: `plane()` stores a01 = w*nx*ny, and the squared
    /// distance w*(n.v - d)^2 contains 2*w*nx*ny*x*y (see Optima.Quadric.Proofs).
    double error(double x, double y, double z) const {
        return x * (a00 * x + 2 * b0) + y * (a11 * y + 2 * b1) + z * (a22 * z + 2 * b2) + c +
               2 * (a01 * x * y + a02 * x * z + a12 * y * z);
    }
    double error(Vec3 v) const { return error(v.x, v.y, v.z); }

    /// Location of the minimum of the error, when A is non-singular and positive definite.
    /// Returns false (leaving `out` untouched) when A is singular or indefinite.
    bool minimum(Vec3& out) const;

    /// Smallest eigenvalue bound of A (Gershgorin lower bound): > 0 implies positive definite.
    double gershgorinLower() const {
        double lo = std::numeric_limits<double>::infinity();
        lo = std::min(lo, a00 - std::fabs(a01) - std::fabs(a02));
        lo = std::min(lo, a11 - std::fabs(a01) - std::fabs(a12));
        lo = std::min(lo, a22 - std::fabs(a02) - std::fabs(a12));
        return lo;
    }
};

// ---------------------------------------------------------------- bounds

struct AABB {
    Vec3 mn{std::numeric_limits<Real>::infinity(), std::numeric_limits<Real>::infinity(),
            std::numeric_limits<Real>::infinity()};
    Vec3 mx{-std::numeric_limits<Real>::infinity(), -std::numeric_limits<Real>::infinity(),
            -std::numeric_limits<Real>::infinity()};

    void expand(Vec3 p) {
        mn = {std::min(mn.x, p.x), std::min(mn.y, p.y), std::min(mn.z, p.z)};
        mx = {std::max(mx.x, p.x), std::max(mx.y, p.y), std::max(mx.z, p.z)};
    }
    void expand(const AABB& o) {
        expand(o.mn);
        expand(o.mx);
    }
    bool empty() const { return !(mn.x <= mx.x && mn.y <= mx.y && mn.z <= mx.z); }
    Vec3 center() const { return empty() ? Vec3::zero() : (mn + mx) * Real(0.5); }
    Vec3 size() const { return empty() ? Vec3::zero() : mx - mn; }
    Real diagonal() const { return empty() ? Real(0) : length(mx - mn); }
    bool contains(Vec3 p) const {
        return !empty() && p.x >= mn.x && p.y >= mn.y && p.z >= mn.z && p.x <= mx.x && p.y <= mx.y && p.z <= mx.z;
    }
    Real area() const {
        if (empty()) return Real(0);
        Vec3 s = size();
        return Real(2) * (s.x * s.y + s.y * s.z + s.z * s.x);
    }
};

/// Ray with origin and (not necessarily unit) direction.
struct Ray {
    Vec3 origin;
    Vec3 dir;
};

/// Closest-point / ray-hit record shared by the spatial index.
struct SurfaceHit {
    Real t{std::numeric_limits<Real>::infinity()};  // ray parameter (distance along unit dir), or closest-point distance
    Index triangle{kInvalidIndex};
    Real u{0}, v{0};  // barycentric coordinates of the hit: p = (1-u-v) a + u b + v c
};

/// Squared distance from p to triangle (a,b,c) with barycentric coordinates of the closest point
/// (`closest = u*a + v*b + w*c`, `u + v + w = 1`).
Real closestPointOnTriangle(Vec3 p, Vec3 a, Vec3 b, Vec3 c, Real& u, Real& v, Real& w);

/// Moller–Trumbore intersection; returns true and fills t,u,v when the ray hits the triangle.
bool intersectRayTriangle(Vec3 origin, Vec3 dir, Vec3 a, Vec3 b, Vec3 c, Real& t, Real& u, Real& v,
                          bool cullBackfaces = false);

}  // namespace optima
