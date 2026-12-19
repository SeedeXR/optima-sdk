/-
Copyright (c) 2026 Seede XR & Contributors. MIT license.

# Rounding in the quadric error

`Optima.Quadric.Proofs` is about real arithmetic. The engine computes `Quadric::error`
(`include/optima/math.h`) in `double`, every product and sum rounded on its own: the build turns
contraction into fused multiply-adds off (`-ffp-contract=off`), and C++ adds from left to right.
This file bounds how far that result can be from the exact error.

The model is the standard one of floating-point analysis: every operation's exact result is
rounded with a relative error of at most `u`. IEEE 754 round-to-nearest satisfies it with
`u = 2⁻⁵³` for `double` as long as no result falls into the subnormals or overflows.

* `Approx.add`, `Approx.mul` – forward error tracking: a value computed after `k` roundings in a
  row is within `((1 + u)^k − 1) · m` of the exact one, where `m` is the same computation on
  absolute values. A sum or product adds one rounding to the longer of its operands' chains.
* `flError_close` – the computed error is within `((1 + u)^7 − 1) · M` of the exact one, where `M`
  is the error formula on absolute values (`Quad.absError`): seven roundings in a row at most.
* `gamma7_le` – for `double`, `(1 + u)^7 − 1 ≤ 8u = 2⁻⁵⁰`.
* `flError_lt` – so the engine orders two positions as exact arithmetic would whenever their
  errors differ by more than the two bounds together.
-/
import Mathlib
import Optima.Quadric.Proofs

namespace Optima.Rounding

open Optima.Quadric

/-- The standard model of floating-point arithmetic: `fl` rounds every exact result with a
relative error of at most `u`. -/
structure Model where
  fl : ℝ → ℝ
  u : ℝ
  u_nonneg : 0 ≤ u
  rel : ∀ x, |fl x - x| ≤ u * |x|

variable (R : Model)

/-- The relative error after `k` roundings in a row. -/
def Model.γ (k : ℕ) : ℝ := (1 + R.u) ^ k - 1

theorem Model.one_le (R : Model) : 1 ≤ 1 + R.u := by linarith [R.u_nonneg]

theorem Model.γ_nonneg (R : Model) (k : ℕ) : 0 ≤ R.γ k := by
  unfold Model.γ
  linarith [one_le_pow₀ (n := k) R.one_le]

theorem Model.γ_mono (R : Model) {k k' : ℕ} (h : k ≤ k') : R.γ k ≤ R.γ k' := by
  unfold Model.γ
  linarith [pow_le_pow_right₀ R.one_le h]

/-- The computed `v` is within `γ k · m` of the exact `x`, and `m` bounds `x`: `m` is the same
computation on absolute values. -/
structure Approx (k : ℕ) (v x m : ℝ) : Prop where
  exact_le : |x| ≤ m
  err : |v - x| ≤ R.γ k * m

variable {R}

theorem Approx.m_nonneg {k : ℕ} {v x m : ℝ} (h : Approx R k v x m) : 0 ≤ m :=
  le_trans (abs_nonneg x) h.exact_le

/-- A number the computation starts from: no rounding yet. -/
theorem Approx.exact (x : ℝ) : Approx R 0 x x |x| :=
  ⟨le_rfl, by simp [Model.γ]⟩

theorem Approx.weaken {k k' : ℕ} {v x m : ℝ} (h : Approx R k v x m) (hk : k ≤ k') :
    Approx R k' v x m :=
  ⟨h.exact_le, le_trans h.err (mul_le_mul_of_nonneg_right (R.γ_mono hk) h.m_nonneg)⟩

/-- Rounding a value that is within `γ k · m` of `x` and bounded by `(1 + u)^k · m`. -/
theorem round_close {k : ℕ} {s x m : ℝ} (hs : |s - x| ≤ R.γ k * m)
    (hb : |s| ≤ (1 + R.u) ^ k * m) : |R.fl s - x| ≤ R.γ (k + 1) * m := by
  have hr := R.rel s
  have hu := R.u_nonneg
  calc |R.fl s - x| = |(R.fl s - s) + (s - x)| := by ring_nf
    _ ≤ |R.fl s - s| + |s - x| := abs_add_le _ _
    _ ≤ R.u * ((1 + R.u) ^ k * m) + R.γ k * m := by
        gcongr
        exact le_trans hr (mul_le_mul_of_nonneg_left hb hu)
    _ = R.γ (k + 1) * m := by unfold Model.γ; ring

/-- A rounded sum: one rounding more than the longer of the two chains. -/
theorem Approx.add {ka kb k : ℕ} {va a ma vb b mb : ℝ} (ha : Approx R ka va a ma)
    (hb : Approx R kb vb b mb) (hka : ka ≤ k) (hkb : kb ≤ k) :
    Approx R (k + 1) (R.fl (va + vb)) (a + b) (ma + mb) := by
  have ha' := ha.weaken hka
  have hb' := hb.weaken hkb
  have hs : |va + vb - (a + b)| ≤ R.γ k * (ma + mb) := by
    calc |va + vb - (a + b)| = |(va - a) + (vb - b)| := by ring_nf
      _ ≤ |va - a| + |vb - b| := abs_add_le _ _
      _ ≤ R.γ k * ma + R.γ k * mb := add_le_add ha'.err hb'.err
      _ = R.γ k * (ma + mb) := by ring
  have hx : |a + b| ≤ ma + mb := le_trans (abs_add_le _ _) (add_le_add ha.exact_le hb.exact_le)
  refine ⟨hx, round_close hs ?_⟩
  calc |va + vb| = |(a + b) + (va + vb - (a + b))| := by ring_nf
    _ ≤ |a + b| + |va + vb - (a + b)| := abs_add_le _ _
    _ ≤ (ma + mb) + R.γ k * (ma + mb) := add_le_add hx hs
    _ = (1 + R.u) ^ k * (ma + mb) := by unfold Model.γ; ring

/-- A rounded product: the two chains add up, plus one rounding. -/
theorem Approx.mul {ka kb : ℕ} {va a ma vb b mb : ℝ} (ha : Approx R ka va a ma)
    (hb : Approx R kb vb b mb) : Approx R (ka + kb + 1) (R.fl (va * vb)) (a * b) (ma * mb) := by
  have hma := ha.m_nonneg
  have hmb := hb.m_nonneg
  have hga := R.γ_nonneg ka
  have hgb := R.γ_nonneg kb
  have hea := ha.err
  have heb := hb.err
  have hx : |a * b| ≤ ma * mb := by
    rw [abs_mul]; exact mul_le_mul ha.exact_le hb.exact_le (abs_nonneg _) hma
  have hpow : (1 + R.u) ^ (ka + kb) = (1 + R.u) ^ ka * (1 + R.u) ^ kb := pow_add _ _ _
  have hs : |va * vb - a * b| ≤ R.γ (ka + kb) * (ma * mb) := by
    calc |va * vb - a * b| = |a * (vb - b) + b * (va - a) + (va - a) * (vb - b)| := by ring_nf
      _ ≤ |a * (vb - b)| + |b * (va - a)| + |(va - a) * (vb - b)| := abs_add_three _ _ _
      _ = |a| * |vb - b| + |b| * |va - a| + |va - a| * |vb - b| := by simp only [abs_mul]
      _ ≤ ma * (R.γ kb * mb) + mb * (R.γ ka * ma) + (R.γ ka * ma) * (R.γ kb * mb) := by
          gcongr
          · exact ha.exact_le
          · exact hb.exact_le
      _ = R.γ (ka + kb) * (ma * mb) := by unfold Model.γ; rw [hpow]; ring
  refine ⟨hx, round_close hs ?_⟩
  calc |va * vb| = |a * b + (va * vb - a * b)| := by ring_nf
    _ ≤ |a * b| + |va * vb - a * b| := abs_add_le _ _
    _ ≤ ma * mb + R.γ (ka + kb) * (ma * mb) := add_le_add hx hs
    _ = (1 + R.u) ^ (ka + kb) * (ma * mb) := by unfold Model.γ; ring

variable (R)

/-- `w · (a·w + 2·b)` as the engine computes each of the three squared terms. -/
def flTerm (a b w : ℝ) : ℝ := R.fl (w * R.fl (R.fl (a * w) + R.fl (2 * b)))

/-- `a01·x·y + a02·x·z + a12·y·z` as the engine computes it. -/
def flCross (Q : Quad) (x y z : ℝ) : ℝ :=
  R.fl (R.fl (R.fl (R.fl (Q.a01 * x) * y) + R.fl (R.fl (Q.a02 * x) * z)) + R.fl (R.fl (Q.a12 * y) * z))

/-- `Quadric::error` as the engine computes it, in its order of operations. -/
def flError (Q : Quad) (x y z : ℝ) : ℝ :=
  R.fl (R.fl (R.fl (R.fl (flTerm R Q.a00 Q.b0 x + flTerm R Q.a11 Q.b1 y) + flTerm R Q.a22 Q.b2 z) + Q.c) +
    R.fl (2 * flCross R Q x y z))

/-- The error formula on absolute values: what the rounding errors are relative to. -/
def _root_.Optima.Quadric.Quad.absError (Q : Quad) (x y z : ℝ) : ℝ :=
  |x| * (|Q.a00| * |x| + 2 * |Q.b0|) + |y| * (|Q.a11| * |y| + 2 * |Q.b1|) +
    |z| * (|Q.a22| * |z| + 2 * |Q.b2|) + |Q.c| +
    2 * (|Q.a01| * |x| * |y| + |Q.a02| * |x| * |z| + |Q.a12| * |y| * |z|)

variable {R}

theorem two_exact : Approx R 0 2 2 2 := by
  simpa using (Approx.exact (R := R) (2 : ℝ))

theorem term_approx (a b w : ℝ) :
    Approx R 3 (flTerm R a b w) (w * (a * w + 2 * b)) (|w| * (|a| * |w| + 2 * |b|)) := by
  have h1 := (Approx.exact (R := R) a).mul (Approx.exact w)
  have h2 := (two_exact (R := R)).mul (Approx.exact b)
  have h3 := h1.add h2 (k := 1) le_rfl le_rfl
  exact (Approx.exact (R := R) w).mul h3

theorem cross_approx (Q : Quad) (x y z : ℝ) :
    Approx R 4 (flCross R Q x y z) (Q.a01 * x * y + Q.a02 * x * z + Q.a12 * y * z)
      (|Q.a01| * |x| * |y| + |Q.a02| * |x| * |z| + |Q.a12| * |y| * |z|) := by
  have p1 := ((Approx.exact (R := R) Q.a01).mul (Approx.exact x)).mul (Approx.exact y)
  have p2 := ((Approx.exact (R := R) Q.a02).mul (Approx.exact x)).mul (Approx.exact z)
  have p3 := ((Approx.exact (R := R) Q.a12).mul (Approx.exact y)).mul (Approx.exact z)
  exact (p1.add p2 (k := 2) le_rfl le_rfl).add p3 (k := 3) le_rfl (by norm_num)

/-- The engine's quadric error is within `((1 + u)^7 − 1) · M` of the exact error. -/
theorem flError_close (Q : Quad) (x y z : ℝ) :
    |flError R Q x y z - Q.error x y z| ≤ R.γ 7 * Q.absError x y z := by
  have tx := term_approx (R := R) Q.a00 Q.b0 x
  have ty := term_approx (R := R) Q.a11 Q.b1 y
  have tz := term_approx (R := R) Q.a22 Q.b2 z
  have s1 := tx.add ty (k := 3) le_rfl le_rfl
  have s2 := s1.add tz (k := 4) le_rfl (by norm_num)
  have s3 := s2.add (Approx.exact Q.c) (k := 5) le_rfl (by norm_num)
  have c2 := (two_exact (R := R)).mul (cross_approx (R := R) Q x y z)
  have e := s3.add c2 (k := 6) le_rfl (by norm_num)
  exact e.err

/-- For `double`, `u = 2⁻⁵³` and seven roundings give at most `8u = 2⁻⁵⁰`. -/
theorem gamma7_le (h : R.u ≤ (2 : ℝ)⁻¹ ^ 53) : R.γ 7 ≤ 8 * R.u := by
  have hu := R.u_nonneg
  have hs : R.u ≤ 1 / 1000 := by
    refine le_trans h ?_
    norm_num
  unfold Model.γ
  have h2 : R.u ^ 2 ≤ R.u / 1000 := by nlinarith
  have h3 : R.u ^ 3 ≤ R.u / 1000 := by nlinarith [pow_nonneg hu 2]
  have h4 : R.u ^ 4 ≤ R.u / 1000 := by nlinarith [pow_nonneg hu 3]
  have h5 : R.u ^ 5 ≤ R.u / 1000 := by nlinarith [pow_nonneg hu 4]
  have h6 : R.u ^ 6 ≤ R.u / 1000 := by nlinarith [pow_nonneg hu 5]
  have h7 : R.u ^ 7 ≤ R.u / 1000 := by nlinarith [pow_nonneg hu 6]
  nlinarith

/-- The engine orders two positions as exact arithmetic would once their errors are further apart
than the two rounding bounds together. -/
theorem flError_lt (Q₁ Q₂ : Quad) (x₁ y₁ z₁ x₂ y₂ z₂ : ℝ)
    (h : Q₁.error x₁ y₁ z₁ + R.γ 7 * (Q₁.absError x₁ y₁ z₁ + Q₂.absError x₂ y₂ z₂) <
      Q₂.error x₂ y₂ z₂) :
    flError R Q₁ x₁ y₁ z₁ < flError R Q₂ x₂ y₂ z₂ := by
  have h₁ := flError_close (R := R) Q₁ x₁ y₁ z₁
  have h₂ := flError_close (R := R) Q₂ x₂ y₂ z₂
  have := abs_le.mp h₁
  have := abs_le.mp h₂
  nlinarith

end Optima.Rounding
