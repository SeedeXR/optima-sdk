// optima - open-source geometry optimisation. Copyright (c) 2026 Seede XR & Contributors. MIT license.
#include <cmath>
#include <vector>

#include "optima/optima.h"
#include "test_util.h"

using namespace optima;
using namespace optima::test;

OPTIMA_TEST(math, quadric_plane_error_and_cross_terms) {
    // Directly verifies the cross-term factor-2 identity proved in Optima.Quadric.Proofs
    // (Quad.plane_error) that caught the missing factor-2 bug in the earlier header draft.
    Random rng(42);
    for (int i = 0; i < 200; ++i) {
        Vec3 n = normalize({rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)});
        double d = rng.range(-5, 5);
        double w = rng.range(0.1f, 10.0f);
        Quadric q = Quadric::plane(n, d, w);
        double x = rng.range(-3, 3), y = rng.range(-3, 3), z = rng.range(-3, 3);
        double s = double(n.x) * x + double(n.y) * y + double(n.z) * z - d;
        double expected = w * s * s;
        CHECK_NEAR(q.error(x, y, z), expected, 1e-9 * (1.0 + expected));
    }
}

OPTIMA_TEST(math, quadric_sum_and_unique_minimum) {
    // Three non-coplanar planes meeting at exact corner (1.5, -2.0, 0.75).
    Vec3 corner{1.5f, -2.0f, 0.75f};
    Vec3 n0 = normalize({1.0f, 0.2f, -0.1f});
    Vec3 n1 = normalize({-0.15f, 1.0f, 0.25f});
    Vec3 n2 = normalize({0.1f, -0.2f, 1.0f});
    Quadric Q = Quadric::plane(n0, dot(n0, corner), 2.0) +
                Quadric::plane(n1, dot(n1, corner), 3.0) +
                Quadric::plane(n2, dot(n2, corner), 4.0);
    CHECK(Q.gershgorinLower() > 0.0);

    Vec3 solved;
    CHECK(Q.minimum(solved));
    CHECK_NEAR(solved.x, corner.x, 1e-5);
    CHECK_NEAR(solved.y, corner.y, 1e-5);
    CHECK_NEAR(solved.z, corner.z, 1e-5);
    CHECK_NEAR(Q.error(solved), 0.0, 1e-9);

    // Every perturbation strictly increases the error (Quad.error_ge & eq_of_error_eq).
    Random rng(100);
    for (int i = 0; i < 100; ++i) {
        Vec3 off{rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)};
        if (length(off) > 1e-3f) {
            CHECK(Q.error(solved + off) > Q.error(solved));
        }
    }

    // Singular (two parallel planes) must return false.
    Quadric sing = Quadric::plane({0, 0, 1}, 0.0, 1.0) + Quadric::plane({0, 0, 1}, 1.0, 1.0);
    Vec3 dummy;
    CHECK(!sing.minimum(dummy));
}

OPTIMA_TEST(math, closest_point_on_triangle) {
    Vec3 a{0, 0, 0}, b{2, 0, 0}, c{0, 2, 0};
    Real u, v, w;

    // Directly above interior.
    Real d2 = closestPointOnTriangle({0.5f, 0.5f, 3.0f}, a, b, c, u, v, w);
    CHECK_NEAR(d2, 9.0, 1e-5);
    CHECK_NEAR(u + v + w, 1.0, 1e-5);
    Vec3 cp = a * u + b * v + c * w;
    CHECK_NEAR(cp.x, 0.5, 1e-5);
    CHECK_NEAR(cp.y, 0.5, 1e-5);
    CHECK_NEAR(cp.z, 0.0, 1e-5);

    // Beyond vertex A.
    d2 = closestPointOnTriangle({-1.0f, -1.0f, 0.0f}, a, b, c, u, v, w);
    CHECK_NEAR(d2, 2.0, 1e-5);
    CHECK_NEAR(u, 1.0, 1e-5);

    // Beyond hypotenuse BC.
    d2 = closestPointOnTriangle({2.0f, 2.0f, 0.0f}, a, b, c, u, v, w);
    CHECK_NEAR(d2, 2.0, 1e-5);
    CHECK_NEAR(v, 0.5, 1e-5);
    CHECK_NEAR(w, 0.5, 1e-5);
}

OPTIMA_TEST(math, ray_triangle_intersection) {
    Vec3 a{0, 0, 0}, b{1, 0, 0}, c{0, 1, 0};
    Real t, u, v;
    CHECK(intersectRayTriangle({0.25f, 0.25f, 2.0f}, {0, 0, -1}, a, b, c, t, u, v, true));
    CHECK_NEAR(t, 2.0, 1e-5);
    CHECK_NEAR(u, 0.25, 1e-5);
    CHECK_NEAR(v, 0.25, 1e-5);

    // Backface culled from below.
    CHECK(!intersectRayTriangle({0.25f, 0.25f, -2.0f}, {0, 0, 1}, a, b, c, t, u, v, true));
    CHECK(intersectRayTriangle({0.25f, 0.25f, -2.0f}, {0, 0, 1}, a, b, c, t, u, v, false));
    CHECK_NEAR(t, 2.0, 1e-5);

    // Miss outside triangle.
    CHECK(!intersectRayTriangle({1.5f, 0.5f, 2.0f}, {0, 0, -1}, a, b, c, t, u, v, false));
}
