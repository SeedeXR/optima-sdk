/-
Copyright (c) 2026 Seede XR & Contributors. MIT license.

# When an edge collapse is safe

Collapsing an edge `(u, v)` moves `v` onto `u`.  Two things can go wrong, and the simplifier has
to test for both before accepting a collapse:

1. a triangle degenerates when it contained both `u` and `v` (two of its corners merge);
2. two different triangles become the *same* triangle when one contained `v` and the other is its
   mirror image with `u` in place of `v` — the "fold-over" that creates a duplicated triangle.

This file models a triangle as a set of three vertices and proves that the two tests the
implementation performs are exactly right:

* `collapseSet_card_eq_three_iff` – a triangle survives the collapse (still has three corners)
  iff it did not contain both endpoints;
* `collapseSet_injOn_of_no_mirror` – if no triangle of the mesh is the mirror image of a triangle
  around `v`, the collapse is injective on triangles, i.e. it creates no duplicate.

The implementation (`src/simplify.cpp`) rejects a collapse exactly when one of these preconditions
fails (plus its geometric deviation and lock tests, which are outside this model).
-/
import Mathlib

namespace Optima.Collapse

variable {V : Type*} [DecidableEq V]

/-- Collapse vertex `v` onto vertex `u`: every other vertex is unchanged. -/
def collapseMap (u v : V) : V → V := fun x => if x = v then u else x

/-- Image of a vertex set under the collapse. -/
def collapseSet (u v : V) (s : Finset V) : Finset V := s.image (collapseMap u v)

/-- `x ∈ A ∪ {u} ↔ x ∈ A` when `u ∈ A`. -/
private theorem mem_union_singleton_of_mem {u : V} {A : Finset V} (h : u ∈ A) (x : V) :
    x ∈ A ∪ {u} ↔ x ∈ A := by
  simp only [Finset.mem_union, Finset.mem_singleton]
  constructor
  · rintro (hx | rfl)
    · exact hx
    · exact h
  · exact Or.inl

/-- Collapsing `v` onto `u` replaces `v` by `u` if `v` was there, and changes nothing otherwise. -/
theorem collapseSet_eq {u v : V} (_huv : u ≠ v) (s : Finset V) :
    collapseSet u v s = if v ∈ s then s.erase v ∪ {u} else s := by
  unfold collapseSet collapseMap
  by_cases hv : v ∈ s
  · rw [ite_eq_left hv]
    ext x
    simp only [Finset.mem_image, Finset.mem_union, Finset.mem_erase, Finset.mem_singleton]
    constructor
    · rintro ⟨y, hy, hyx⟩
      by_cases hyv : y = v
      · rw [ite_eq_left hyv] at hyx
        exact Or.inr hyx.symm
      · rw [ite_eq_right hyv] at hyx
        exact Or.inl ⟨fun h => hyv (hyx.trans h), hyx ▸ hy⟩
    · rintro (⟨hxv, hxs⟩ | hxu)
      · exact ⟨x, hxs, ite_eq_right hxv⟩
      · exact ⟨v, hv, (ite_eq_left rfl).trans hxu.symm⟩
  · rw [ite_eq_right hv]
    ext x
    simp only [Finset.mem_image]
    constructor
    · rintro ⟨y, hy, hyx⟩
      rw [ite_eq_right (fun (hyv : y = v) => hv (hyv ▸ hy))] at hyx
      exact hyx ▸ hy
    · intro hx
      exact ⟨x, hx, ite_eq_right (fun (hxv : x = v) => hv (hxv ▸ hx))⟩

/-- The collapse map is injective on `s` exactly when `s` does not contain both `u` and `v`. -/
theorem collapseMap_injOn_iff {u v : V} (huv : u ≠ v) (s : Finset V) :
    Set.InjOn (collapseMap u v) s ↔ (v ∉ s ∨ u ∉ s) := by
  constructor
  · intro h
    by_contra hmem
    obtain ⟨hv, hu⟩ := not_or.mp hmem
    have hv' : v ∈ s := not_not.mp hv
    have hu' : u ∈ s := not_not.mp hu
    exact huv (h hu' hv' (by simp [collapseMap]))
  · intro h x hx y hy hxy
    by_cases hxv : x = v
    · rw [collapseMap, hxv, ite_eq_left rfl] at hxy
      by_cases hyv : y = v
      · exact hxv.trans hyv.symm
      · rw [collapseMap, ite_eq_right hyv] at hxy
        have hu : u ∈ s := hxy ▸ hy
        rcases h with hv | hu'
        · exact absurd (hxv ▸ hx) hv
        · exact absurd hu hu'
    · rw [collapseMap, ite_eq_right hxv] at hxy
      by_cases hyv : y = v
      · rw [collapseMap, hyv, ite_eq_left rfl] at hxy
        have hu : u ∈ s := hxy ▸ hx
        rcases h with hv | hu'
        · exact absurd (hyv ▸ hy) hv
        · exact absurd hu hu'
      · rw [collapseMap, ite_eq_right hyv] at hxy
        exact hxy

/-- **A triangle survives the collapse iff it did not contain both endpoints.** -/
theorem collapseSet_card_eq_three_iff {u v : V} (huv : u ≠ v) {s : Finset V} (hs : s.card = 3) :
    (collapseSet u v s).card = 3 ↔ (v ∉ s ∨ u ∉ s) := by
  rw [collapseSet, ← hs, Finset.card_image_iff, collapseMap_injOn_iff huv]

/-- Membership of `u` is the same on both sides of an identity `A ∪ {u} = B ∪ {u}` between
two-element sets. -/
private theorem mem_union_singleton_eq {u : V} {A B : Finset V} (h : A ∪ {u} = B ∪ {u})
    (hA : A.card = 2) (hB : B.card = 2) : u ∈ A → u ∈ B := by
  intro h1
  by_cases h2 : u ∈ B
  · exact h2
  · exfalso
    have e1 : A ∪ ({u} : Finset V) = A := Finset.ext (mem_union_singleton_of_mem h1)
    have e2 : (B ∪ ({u} : Finset V)).card = 3 := by
      rw [Finset.card_union_of_disjoint (Finset.disjoint_singleton_right.mpr h2), hB,
        Finset.card_singleton]
    rw [← h, e1, hA] at e2
    norm_num at e2

/-- **Two different triangles have the same image iff they are mirror images.**  Concretely, one
contains `v` but not `u`, the other contains `u` but not `v`, and the second is the first with
`v` replaced by `u`. -/
theorem collapse_duplicate {u v : V} (huv : u ≠ v) {t₁ t₂ : Finset V}
    (h₁ : t₁.card = 3) (h₂ : t₂.card = 3) (hne : t₁ ≠ t₂)
    (himg : collapseSet u v t₁ = collapseSet u v t₂) :
    (v ∈ t₁ ∧ u ∉ t₁ ∧ u ∈ t₂ ∧ v ∉ t₂ ∧ t₂ = t₁.erase v ∪ {u}) ∨
      (v ∈ t₂ ∧ u ∉ t₂ ∧ u ∈ t₁ ∧ v ∉ t₁ ∧ t₁ = t₂.erase v ∪ {u}) := by
  rw [collapseSet_eq huv, collapseSet_eq huv] at himg
  by_cases hv1 : v ∈ t₁
  · by_cases hv2 : v ∈ t₂
    · rw [ite_eq_left hv1, ite_eq_left hv2] at himg
      exfalso
      apply hne
      have hA : (t₁.erase v).card = 2 := by
        rw [Finset.card_erase_of_mem hv1, h₁]
      have hB : (t₂.erase v).card = 2 := by
        rw [Finset.card_erase_of_mem hv2, h₂]
      have key : ∀ x : V, x ∈ t₁.erase v ↔ x ∈ t₂.erase v := by
        intro x
        by_cases hxu : x = u
        · subst hxu
          exact ⟨mem_union_singleton_eq himg hA hB, mem_union_singleton_eq himg.symm hB hA⟩
        · have h1 : x ∈ t₁.erase v ∪ ({u} : Finset V) ↔ x ∈ t₂.erase v ∪ ({u} : Finset V) := by
            rw [himg]
          simpa [hxu] using h1
      ext x
      by_cases hxv : x = v
      · subst hxv
        simp [hv1, hv2]
      · constructor
        · intro h
          exact (Finset.mem_erase.mp ((key x).mp (Finset.mem_erase.mpr ⟨hxv, h⟩))).2
        · intro h
          exact (Finset.mem_erase.mp ((key x).mpr (Finset.mem_erase.mpr ⟨hxv, h⟩))).2
    · rw [ite_eq_left hv1, ite_eq_right hv2] at himg
      refine Or.inl ⟨hv1, ?_, ?_, hv2, himg.symm⟩
      · intro hu
        have hu' : u ∈ t₁.erase v := Finset.mem_erase.mpr ⟨huv, hu⟩
        have e1 : t₁.erase v ∪ ({u} : Finset V) = t₁.erase v :=
          Finset.ext (mem_union_singleton_of_mem hu')
        rw [← himg, e1, Finset.card_erase_of_mem hv1, h₁] at h₂
        norm_num at h₂
      · have hum : u ∈ t₁.erase v ∪ ({u} : Finset V) := by simp
        rw [himg] at hum
        exact hum
  · by_cases hv2 : v ∈ t₂
    · rw [ite_eq_right hv1, ite_eq_left hv2] at himg
      refine Or.inr ⟨hv2, ?_, ?_, hv1, himg⟩
      · intro hu
        have hu' : u ∈ t₂.erase v := Finset.mem_erase.mpr ⟨huv, hu⟩
        have e1 : t₂.erase v ∪ ({u} : Finset V) = t₂.erase v :=
          Finset.ext (mem_union_singleton_of_mem hu')
        rw [himg, e1, Finset.card_erase_of_mem hv2, h₂] at h₁
        norm_num at h₁
      · have hum : u ∈ t₂.erase v ∪ ({u} : Finset V) := by simp
        rw [← himg] at hum
        exact hum
    · rw [ite_eq_right hv1, ite_eq_right hv2] at himg
      exact absurd himg hne

/-- **No mirror triangle ⇒ no duplicate triangle.**  This is the correctness of the fold-over
test in the simplifier: before collapsing `v` onto `u`, it checks for every triangle `t` around
`v` (not containing `u`) that `t` with `v` replaced by `u` is not a triangle of the mesh. -/
theorem collapseSet_injOn_of_no_mirror {u v : V} (huv : u ≠ v) (T : Finset (Finset V))
    (hcard : ∀ t ∈ T, t.card = 3)
    (hmirror : ∀ t ∈ T, v ∈ t → u ∉ t → t.erase v ∪ {u} ∉ T) :
    Set.InjOn (collapseSet u v) T := by
  intro t₁ ht₁ t₂ ht₂ himg
  by_contra hne
  rcases collapse_duplicate huv (hcard t₁ ht₁) (hcard t₂ ht₂) hne himg with
    ⟨hv1, hu1, _, _, h⟩ | ⟨hv2, hu2, _, _, h⟩
  · exact hmirror t₁ ht₁ hv1 hu1 (h ▸ ht₂)
  · exact hmirror t₂ ht₂ hv2 hu2 (h ▸ ht₁)

end Optima.Collapse
