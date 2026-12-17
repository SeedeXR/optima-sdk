/-
Copyright (c) 2026 Seede XR & Contributors. MIT license.

# The algebra of quadric error

The simplifier scores a vertex position with a quadric: ten real coefficients
`a00 a01 a02 a11 a12 a22 b0 b1 b2 c` (the symmetric matrix `A`, the vector `b` and the scalar `c`)
and the error function

    error(x, y, z) = x·(a00·x + 2·b0) + y·(a11·y + 2·b1) + z·(a22·z + 2·b2) + c
                   + 2·(a01·x·y + a02·x·z + a12·y·z),

which is exactly the formula in `include/optima/math.h` (`Quadric::error`), i.e. `vᵀAv + 2bᵀv + c`
for the symmetric matrix `A` with entries `aij`.  Over the reals this
file proves what the simplifier relies on:

* `Quad.plane_error`     – the coefficients built for a plane give `w·(n·v − d)²`, the weighted
                           squared distance to the plane;
* `Quad.add_error`       – summing the coefficients sums the errors (so accumulating one quadric
                           per adjacent plane gives the total squared distance);
* `Quad.error_nonneg`    – a quadric built from planes with non-negative weights never reports a
                           negative error;
* `Quad.error_eq`        – completing the square: any point where the gradient vanishes
                           (`A·s = −b`) turns the error into "minimum + quadratic form of the
                           offset";
* `Quad.quad_pos_of_gershgorin` – the Gershgorin row test used by the implementation really is a
                           certificate that the quadratic form is positive definite;
* `Quad.error_ge`, `Quad.eq_of_error_eq` – with such a certificate that point is the unique
                           minimiser, and its error is the minimum.

Floating point is not modelled here: the statements are about real arithmetic, which is the
specification the `double` implementation approximates.
-/
import Mathlib

namespace Optima.Quadric

/-- Ten coefficients of a symmetric quadric, as stored by the implementation. -/
structure Quad where
  a00 : ℝ
  a01 : ℝ
  a02 : ℝ
  a11 : ℝ
  a12 : ℝ
  a22 : ℝ
  b0 : ℝ
  b1 : ℝ
  b2 : ℝ
  c : ℝ
  deriving Inhabited

/-- The error of a position, as computed by `Quadric::error`. -/
def Quad.error (Q : Quad) (x y z : ℝ) : ℝ :=
  x * (Q.a00 * x + 2 * Q.b0) + y * (Q.a11 * y + 2 * Q.b1) + z * (Q.a22 * z + 2 * Q.b2) + Q.c +
    2 * (Q.a01 * x * y + Q.a02 * x * z + Q.a12 * y * z)

/-- The homogeneous part `vᵀAv` of the error. -/
def Quad.quad (Q : Quad) (x y z : ℝ) : ℝ :=
  Q.a00 * x ^ 2 + Q.a11 * y ^ 2 + Q.a22 * z ^ 2 +
    2 * (Q.a01 * x * y + Q.a02 * x * z + Q.a12 * y * z)

/-- The coefficients `Quadric::plane` builds for the plane `n·v = d` with weight `w`. -/
def Quad.plane (nx ny nz d w : ℝ) : Quad where
  a00 := w * nx * nx
  a01 := w * nx * ny
  a02 := w * nx * nz
  a11 := w * ny * ny
  a12 := w * ny * nz
  a22 := w * nz * nz
  b0 := -w * d * nx
  b1 := -w * d * ny
  b2 := -w * d * nz
  c := w * d * d

/-- Componentwise sum, as `operator+=` computes it. -/
def Quad.add (P Q : Quad) : Quad where
  a00 := P.a00 + Q.a00
  a01 := P.a01 + Q.a01
  a02 := P.a02 + Q.a02
  a11 := P.a11 + Q.a11
  a12 := P.a12 + Q.a12
  a22 := P.a22 + Q.a22
  b0 := P.b0 + Q.b0
  b1 := P.b1 + Q.b1
  b2 := P.b2 + Q.b2
  c := P.c + Q.c

/-- **A plane quadric measures the weighted squared distance to the plane.** -/
theorem Quad.plane_error (nx ny nz d w x y z : ℝ) :
    (Quad.plane nx ny nz d w).error x y z = w * (nx * x + ny * y + nz * z - d) ^ 2 := by
  simp only [Quad.error, Quad.plane]
  ring

/-- **Errors add when quadrics add.** -/
theorem Quad.add_error (P Q : Quad) (x y z : ℝ) :
    (P.add Q).error x y z = P.error x y z + Q.error x y z := by
  simp only [Quad.error, Quad.add]
  ring

/-- **A plane quadric with non-negative weight never reports a negative error.** -/
theorem Quad.error_nonneg {nx ny nz d w : ℝ} (hw : 0 ≤ w) (x y z : ℝ) :
    0 ≤ (Quad.plane nx ny nz d w).error x y z := by
  rw [Quad.plane_error]
  exact mul_nonneg hw (sq_nonneg _)

/-- **Completing the square.**  At any point `s` where the gradient vanishes (`A·s = −b`), the
error is the error at `s` plus the quadratic form of the offset. -/
theorem Quad.error_eq (Q : Quad) (sx sy sz : ℝ)
    (h0 : Q.a00 * sx + Q.a01 * sy + Q.a02 * sz + Q.b0 = 0)
    (h1 : Q.a01 * sx + Q.a11 * sy + Q.a12 * sz + Q.b1 = 0)
    (h2 : Q.a02 * sx + Q.a12 * sy + Q.a22 * sz + Q.b2 = 0) (x y z : ℝ) :
    Q.error x y z = Q.error sx sy sz + Q.quad (x - sx) (y - sy) (z - sz) := by
  simp only [Quad.error, Quad.quad]
  linear_combination
    2 * x * h0 + 2 * y * h1 + 2 * z * h2 - (2 * sx * h0 + 2 * sy * h1 + 2 * sz * h2)

/-- **The Gershgorin row test certifies positive definiteness.**  If every diagonal entry exceeds
the sum of the absolute values in its row by at least `g > 0`, the homogeneous form is strictly
positive away from the origin.  (Proof without eigenvalues: the form is bounded below by
`g·(x² + y² + z²)` plus three squares with non-negative weights.) -/
theorem Quad.quad_pos_of_gershgorin {Q : Quad} {g : ℝ} (hg : 0 < g)
    (h00 : g + |Q.a01| + |Q.a02| ≤ Q.a00) (h11 : g + |Q.a01| + |Q.a12| ≤ Q.a11)
    (h22 : g + |Q.a02| + |Q.a12| ≤ Q.a22) {x y z : ℝ} (hne : x ≠ 0 ∨ y ≠ 0 ∨ z ≠ 0) :
    0 < Q.quad x y z := by
  have hx : 0 ≤ x ^ 2 := sq_nonneg x
  have hy : 0 ≤ y ^ 2 := sq_nonneg y
  have hz : 0 ≤ z ^ 2 := sq_nonneg z
  -- each cross term is bounded below by (minus) its absolute value
  have e1 : -(2 * (|Q.a01| * (|x| * |y|))) ≤ 2 * (Q.a01 * x * y) := by
    have := neg_abs_le (2 * (Q.a01 * x * y))
    simp only [abs_mul, abs_two] at this
    linarith
  have e2 : -(2 * (|Q.a02| * (|x| * |z|))) ≤ 2 * (Q.a02 * x * z) := by
    have := neg_abs_le (2 * (Q.a02 * x * z))
    simp only [abs_mul, abs_two] at this
    linarith
  have e3 : -(2 * (|Q.a12| * (|y| * |z|))) ≤ 2 * (Q.a12 * y * z) := by
    have := neg_abs_le (2 * (Q.a12 * y * z))
    simp only [abs_mul, abs_two] at this
    linarith
  have p00 : (g + |Q.a01| + |Q.a02|) * x ^ 2 ≤ Q.a00 * x ^ 2 :=
    mul_le_mul_of_nonneg_right h00 hx
  have p11 : (g + |Q.a01| + |Q.a12|) * y ^ 2 ≤ Q.a11 * y ^ 2 :=
    mul_le_mul_of_nonneg_right h11 hy
  have p22 : (g + |Q.a02| + |Q.a12|) * z ^ 2 ≤ Q.a22 * z ^ 2 :=
    mul_le_mul_of_nonneg_right h22 hz
  have s1 : 0 ≤ |Q.a01| * (|x| - |y|) ^ 2 := mul_nonneg (abs_nonneg _) (sq_nonneg _)
  have s2 : 0 ≤ |Q.a02| * (|x| - |z|) ^ 2 := mul_nonneg (abs_nonneg _) (sq_nonneg _)
  have s3 : 0 ≤ |Q.a12| * (|y| - |z|) ^ 2 := mul_nonneg (abs_nonneg _) (sq_nonneg _)
  have identity : (g + |Q.a01| + |Q.a02|) * x ^ 2 + (g + |Q.a01| + |Q.a12|) * y ^ 2 +
        (g + |Q.a02| + |Q.a12|) * z ^ 2 - 2 * (|Q.a01| * (|x| * |y|)) -
        2 * (|Q.a02| * (|x| * |z|)) - 2 * (|Q.a12| * (|y| * |z|)) =
      g * (x ^ 2 + y ^ 2 + z ^ 2) + |Q.a01| * (|x| - |y|) ^ 2 + |Q.a02| * (|x| - |z|) ^ 2 +
        |Q.a12| * (|y| - |z|) ^ 2 := by
    rw [show (|x| - |y|) ^ 2 = |x| ^ 2 - 2 * |x| * |y| + |y| ^ 2 by ring,
      show (|x| - |z|) ^ 2 = |x| ^ 2 - 2 * |x| * |z| + |z| ^ 2 by ring,
      show (|y| - |z|) ^ 2 = |y| ^ 2 - 2 * |y| * |z| + |z| ^ 2 by ring,
      sq_abs x, sq_abs y, sq_abs z]
    ring
  have step1 : Q.quad x y z = Q.a00 * x ^ 2 + 2 * (Q.a01 * x * y) + 2 * (Q.a02 * x * z) +
      Q.a11 * y ^ 2 + 2 * (Q.a12 * y * z) + Q.a22 * z ^ 2 := by
    rw [Quad.quad]
    ring
  have step2 : (g + |Q.a01| + |Q.a02|) * x ^ 2 + (g + |Q.a01| + |Q.a12|) * y ^ 2 +
      (g + |Q.a02| + |Q.a12|) * z ^ 2 - 2 * (|Q.a01| * (|x| * |y|)) -
      2 * (|Q.a02| * (|x| * |z|)) - 2 * (|Q.a12| * (|y| * |z|)) ≤ Q.quad x y z := by
    rw [step1]
    linarith
  have step4 : g * (x ^ 2 + y ^ 2 + z ^ 2) ≤
      g * (x ^ 2 + y ^ 2 + z ^ 2) + |Q.a01| * (|x| - |y|) ^ 2 + |Q.a02| * (|x| - |z|) ^ 2 +
        |Q.a12| * (|y| - |z|) ^ 2 := by linarith
  have hsum : 0 < x ^ 2 + y ^ 2 + z ^ 2 := by
    rcases hne with h | h | h
    · have := sq_pos_of_ne_zero h; linarith
    · have := sq_pos_of_ne_zero h; linarith
    · have := sq_pos_of_ne_zero h; linarith
  calc 0 < g * (x ^ 2 + y ^ 2 + z ^ 2) := mul_pos hg hsum
    _ ≤ g * (x ^ 2 + y ^ 2 + z ^ 2) + |Q.a01| * (|x| - |y|) ^ 2 + |Q.a02| * (|x| - |z|) ^ 2 +
        |Q.a12| * (|y| - |z|) ^ 2 := step4
    _ = (g + |Q.a01| + |Q.a02|) * x ^ 2 + (g + |Q.a01| + |Q.a12|) * y ^ 2 +
        (g + |Q.a02| + |Q.a12|) * z ^ 2 - 2 * (|Q.a01| * (|x| * |y|)) -
        2 * (|Q.a02| * (|x| * |z|)) - 2 * (|Q.a12| * (|y| * |z|)) := identity.symm
    _ ≤ Q.quad x y z := step2

/-- **A stationary point of a positive definite quadric is the global minimiser.** -/
theorem Quad.error_ge (Q : Quad) (sx sy sz : ℝ)
    (h0 : Q.a00 * sx + Q.a01 * sy + Q.a02 * sz + Q.b0 = 0)
    (h1 : Q.a01 * sx + Q.a11 * sy + Q.a12 * sz + Q.b1 = 0)
    (h2 : Q.a02 * sx + Q.a12 * sy + Q.a22 * sz + Q.b2 = 0)
    (hpos : ∀ X Y Z : ℝ, X ≠ 0 ∨ Y ≠ 0 ∨ Z ≠ 0 → 0 < Q.quad X Y Z) (x y z : ℝ) :
    Q.error sx sy sz ≤ Q.error x y z := by
  rw [Q.error_eq sx sy sz h0 h1 h2 x y z]
  have hq : 0 ≤ Q.quad (x - sx) (y - sy) (z - sz) := by
    by_cases h : x = sx ∧ y = sy ∧ z = sz
    · obtain ⟨r1, r2, r3⟩ := h
      rw [r1, r2, r3]
      simp [Quad.quad]
    · have hne : x - sx ≠ 0 ∨ y - sy ≠ 0 ∨ z - sz ≠ 0 := by
        rcases not_and_or.mp h with h' | h'
        · exact Or.inl (sub_ne_zero.mpr h')
        · rcases not_and_or.mp h' with h'' | h''
          · exact Or.inr (Or.inl (sub_ne_zero.mpr h''))
          · exact Or.inr (Or.inr (sub_ne_zero.mpr h''))
      exact le_of_lt (hpos _ _ _ hne)
  exact le_add_of_nonneg_right hq

/-- ... and it is the *only* point attaining that value. -/
theorem Quad.eq_of_error_eq (Q : Quad) (sx sy sz : ℝ)
    (h0 : Q.a00 * sx + Q.a01 * sy + Q.a02 * sz + Q.b0 = 0)
    (h1 : Q.a01 * sx + Q.a11 * sy + Q.a12 * sz + Q.b1 = 0)
    (h2 : Q.a02 * sx + Q.a12 * sy + Q.a22 * sz + Q.b2 = 0)
    (hpos : ∀ X Y Z : ℝ, X ≠ 0 ∨ Y ≠ 0 ∨ Z ≠ 0 → 0 < Q.quad X Y Z) {x y z : ℝ}
    (heq : Q.error x y z = Q.error sx sy sz) :
    x = sx ∧ y = sy ∧ z = sz := by
  have h1' : Q.quad (x - sx) (y - sy) (z - sz) = 0 := by
    have := Q.error_eq sx sy sz h0 h1 h2 x y z
    linarith
  by_cases h : x = sx ∧ y = sy ∧ z = sz
  · exact h
  · exfalso
    have hne : x - sx ≠ 0 ∨ y - sy ≠ 0 ∨ z - sz ≠ 0 := by
      rcases not_and_or.mp h with h' | h'
      · exact Or.inl (sub_ne_zero.mpr h')
      · rcases not_and_or.mp h' with h'' | h''
        · exact Or.inr (Or.inl (sub_ne_zero.mpr h''))
        · exact Or.inr (Or.inr (sub_ne_zero.mpr h''))
    have := hpos _ _ _ hne
    linarith

end Optima.Quadric
