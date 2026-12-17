/-
Copyright (c) 2026 Seede XR & Contributors. MIT license.

# Proofs for the binary min-heap

Everything the simplifier relies on from the priority queue is proved here about the *compiled*
definitions in `Optima.Core.Heap` (the module that is translated to C and linked into the
library), not about a re-statement:

* `siftUp_isHeap`, `siftDown_isHeap` – the two repair loops restore the heap order from the
  states `push` and `pop` create (`pushEntry_isHeap`, `popEntry_isHeap`);
* `IsHeap.root_min`                   – the root carries a smallest key;
* `pushEntry_toList`, `popEntry_toList` – an operation adds, respectively removes, exactly the
  one entry it should and leaves the rest untouched (as a permutation of the entry list);
* `siftUp_steps`, `siftDown_steps`    – each repair performs at most `log₂(index) + 1` swaps, so
  every queue operation is O(log n) swaps of O(1) cost each.

The lazy-invalidation policy that sits on top of this heap (re-costing an element pushes a
fresh entry; outdated entries are discarded when they surface) is specified and proved correct
at the end of the file, against these operations.
-/
import Mathlib
import Optima.Core.Heap

namespace Optima.Core

/-! ## Index arithmetic -/

theorem parent_eq_self_iff {i : Nat} : parent i = i ↔ i = 0 := by
  simp only [parent]; omega

theorem parent_lt {i : Nat} (h : i ≠ 0) : parent i < i := by
  simp only [parent] at *; omega

theorem isChild_pos {i c : Nat} (h : IsChild i c) : 0 < c := by
  rcases h with h | h <;> simp [left, right, h]

theorem isChild_lt {i c : Nat} (h : IsChild i c) : i < c := by
  rcases h with h | h <;> simp only [left, right, h] <;> omega

theorem parent_of_isChild {p c : Nat} (h : IsChild p c) : parent c = p := by
  rcases h with h | h <;> subst h <;> simp only [left, right, parent] <;> omega

theorem isChild_parent {i : Nat} (h : i ≠ 0) : IsChild (parent i) i := by
  simp only [IsChild, left, right, parent]; omega

/-- Two different children of the same parent are exactly its left and right child. -/
theorem children_eq {p c₁ c₂ : Nat} (h₁ : IsChild p c₁) (h₂ : IsChild p c₂) (hne : c₁ ≠ c₂) :
    c₁ = left p ∧ c₂ = right p ∨ c₁ = right p ∧ c₂ = left p := by
  rcases h₁ with h₁ | h₁ <;> rcases h₂ with h₂ | h₂ <;> simp [h₁, h₂, left, right] at *

/-! ## The swap `exchange` -/

theorem exchange_size (a : Array Entry) (i j : Nat) : (exchange a i j).size = a.size := by
  simp [exchange]

theorem exchange_get_ne (a : Array Entry) (i j k : Nat) (hik : i ≠ k) (hjk : j ≠ k) :
    (exchange a i j)[k]! = a[k]! := by
  simp only [exchange, Array.getElem!_set!_ne _ _ _ _ hjk, Array.getElem!_set!_ne _ _ _ _ hik]

theorem exchange_get_i (a : Array Entry) (i j : Nat) (hi : i < a.size) (hj : j < a.size) :
    (exchange a i j)[i]! = a[j]! := by
  by_cases hji : j = i
  · subst hji
    show ((a.set! j a[j]!).set! j a[j]!)[j]! = a[j]!
    exact Array.getElem!_set!_self _ _ _ (by simp; exact hj)
  · have h₁ := Array.getElem!_set!_ne (xs := a.set! i a[j]!) (i := j) (j := i) (x := a[i]!) (by omega)
    have h₂ : (a.set! i a[j]!)[i]! = a[j]! := Array.getElem!_set!_self _ _ _ hi
    show ((a.set! i a[j]!).set! j a[i]!)[i]! = a[j]!
    rw [h₁]; exact h₂

theorem exchange_get_j (a : Array Entry) (i j : Nat) (hj : j < a.size) :
    (exchange a i j)[j]! = a[i]! := by
  show ((a.set! i a[j]!).set! j a[i]!)[j]! = a[i]!
  exact Array.getElem!_set!_self _ _ _ (by simp; exact hj)

theorem exchange_eq_swap (a : Array Entry) {i j : Nat} (hi : i < a.size) (hj : j < a.size) :
    exchange a i j = a.swap i j hi hj := by
  simp only [exchange, Array.set!_eq_setIfInBounds, Array.setIfInBounds_def, Array.swap,
    getElem!_pos a j hj, getElem!_pos a i hi,
    dite_eq_left hi, Array.size_set, dite_eq_left hj]

/-- Swapping two slots never loses, duplicates or alters an entry. -/
theorem exchange_perm (a : Array Entry) {i j : Nat} (hi : i < a.size) (hj : j < a.size) :
    Array.Perm (exchange a i j) a := by
  rw [exchange_eq_swap a hi hj]; exact Array.swap_perm hi hj

/-! ## Reading in-bounds elements -/

theorem getElem!_push_lt {α : Type} [Inhabited α] {xs : Array α} {x : α} {i : Nat} (h : i < xs.size) :
    (xs.push x)[i]! = xs[i]! := by
  rw [getElem!_pos (xs.push x) i (by simp; omega), getElem!_pos xs i h, Array.getElem_push_lt h]

theorem getElem!_pop {α : Type} [Inhabited α] {xs : Array α} {i : Nat} (h : i < xs.pop.size) :
    (xs.pop)[i]! = xs[i]! := by
  rw [getElem!_pos xs.pop i h, getElem!_pos xs i (by simp at h; omega), Array.getElem_pop h]

/-- A non-empty array is its init followed by its last element. -/
theorem toList_pop_append {α : Type} [Inhabited α] {xs : Array α} (h : xs.size ≠ 0) :
    xs.toList = xs.pop.toList ++ [xs[xs.size - 1]!] := by
  have key : ∀ (p : Array α) (v : α), xs = p.push v → xs.toList = p.toList ++ [v] := by
    intro p v hv; subst hv; simp only [Array.toList_push]
  have h1 := key xs.pop xs.back! (Array.eq_push_pop_back!_of_size_ne_zero h)
  have h2 : xs.back! = xs[xs.size - 1]! := by
    rw [Array.back!_eq_back?, Array.back?_eq_getElem?,
      Array.getElem?_eq_some_getElem! _ _ (by omega), Option.getD_some]
  rw [← h2]; exact h1

/-! ## Sifting up -/

/-- Heap order holds for every parent/child pair except possibly the pair whose child is `i`
(the "bubble" that is on its way up). -/
def HeapExcept (a : Array Entry) (i : Nat) : Prop :=
  ∀ p c, IsChild p c → c < a.size → c ≠ i → a[p]!.key ≤ a[c]!.key

/-- The key of the bubble's parent is not larger than any child of the bubble.  This is what
makes the displaced parent a legal occupant of the bubble's old slot after the swap. -/
def ParentBelow (a : Array Entry) (i : Nat) : Prop :=
  ∀ c, IsChild i c → c < a.size → a[parent i]!.key ≤ a[c]!.key

theorem IsHeap.toHeapExcept {a : Array Entry} (h : IsHeap a) (i : Nat) : HeapExcept a i :=
  fun p c hc hb _ => h p c hc hb

theorem HeapExcept.toIsHeap {a : Array Entry} {i : Nat} (h : HeapExcept a i)
    (hpi : a[parent i]!.key ≤ a[i]!.key) : IsHeap a := by
  intro p c hc hb
  by_cases hci : c = i
  · have hq : p = parent c := (parent_of_isChild hc).symm
    rw [hci] at hq ⊢
    rw [hq]; exact hpi
  · exact h p c hc hb hci

theorem heapExcept_zero {a : Array Entry} (h : HeapExcept a 0) : IsHeap a := by
  intro p c hc hb
  exact h p c hc hb (by have := isChild_pos hc; omega)

/-- One sift-up step: after swapping the bubble with its (larger) parent, the heap order holds
everywhere except possibly above the bubble's new position, and the new position satisfies the
displacement invariant again. -/
theorem heapExcept_exchange_up {a : Array Entry} {i : Nat} (hi : i < a.size) (i0 : i ≠ 0)
    (he : HeapExcept a i) (hb : ParentBelow a i)
    (hlt : ¬ a[parent i]!.key ≤ a[i]!.key) :
    HeapExcept (exchange a (parent i) i) (parent i) ∧
      ParentBelow (exchange a (parent i) i) (parent i) := by
  have hpi : parent i < i := parent_lt i0
  have hp : parent i < a.size := Nat.lt_trans hpi hi
  have hlt' : a[i]!.key < a[parent i]!.key := by simpa using hlt
  refine ⟨?_, ?_⟩
  · intro q c hc hcN hcp
    rw [exchange_size] at hcN
    by_cases hci : c = i
    · have hq : q = parent i := by
        have h := (parent_of_isChild hc).symm; rw [hci] at h; exact h
      rw [hq, exchange_get_i a (parent i) i hp hi, hci, exchange_get_j a (parent i) i hi]
      exact UInt64.le_of_lt hlt'
    · have h1 : a[q]!.key ≤ a[c]!.key := he q c hc hcN hci
      by_cases hqi : q = i
      · have hc' : IsChild i c := by rw [← hqi]; exact hc
        rw [hqi, exchange_get_j a (parent i) i hi,
          exchange_get_ne a (parent i) i c (by have := isChild_lt hc'; omega) (by omega)]
        exact hb c hc' hcN
      · by_cases hqp : q = parent i
        · have h1' : a[parent i]!.key ≤ a[c]!.key := hqp ▸ h1
          rw [hqp, exchange_get_i a (parent i) i hp hi,
            exchange_get_ne a (parent i) i c (by omega) (by omega)]
          exact UInt64.le_trans (UInt64.le_of_lt hlt') h1'
        · rw [exchange_get_ne a (parent i) i q (by omega) (by omega),
            exchange_get_ne a (parent i) i c (by omega) (by omega)]
          exact h1
  · intro c hc hcN
    rw [exchange_size] at hcN
    by_cases hci : c = i
    · rw [hci, exchange_get_j a (parent i) i hi]
      by_cases hp0 : parent (parent i) = parent i
      · rw [hp0, exchange_get_i a (parent i) i hp hi]; exact UInt64.le_of_lt hlt'
      · have hp0' : parent i ≠ 0 := by
          intro h0
          apply hp0
          rw [h0]; simp [parent]
        rw [exchange_get_ne a (parent i) i (parent (parent i)) (by omega)
          (by have := parent_lt hp0'; omega)]
        have hci' : IsChild (parent (parent i)) (parent i) := isChild_parent hp0'
        exact he (parent (parent i)) (parent i) hci' hp (by omega)
    · have h1 : a[parent i]!.key ≤ a[c]!.key := he (parent i) c hc hcN hci
      rw [exchange_get_ne a (parent i) i c (by have := isChild_lt hc; omega) (by omega)]
      by_cases hp0 : parent (parent i) = parent i
      · rw [hp0, exchange_get_i a (parent i) i hp hi]; exact UInt64.le_trans (UInt64.le_of_lt hlt') h1
      · have hp0' : parent i ≠ 0 := by
          intro h0
          apply hp0
          rw [h0]; simp [parent]
        rw [exchange_get_ne a (parent i) i (parent (parent i)) (by omega)
          (by have := parent_lt hp0'; omega)]
        have hci' : IsChild (parent (parent i)) (parent i) := isChild_parent hp0'
        exact UInt64.le_trans (he (parent (parent i)) (parent i) hci' hp (by omega)) h1

theorem siftUp_size : ∀ (fuel i : Nat) (a : Array Entry), (siftUp fuel i a).size = a.size
  | 0, _, _ => rfl
  | fuel + 1, i, a => by
    simp only [siftUp]
    split
    · rfl
    · split
      · rfl
      · rw [siftUp_size fuel (parent i) (exchange a (parent i) i), exchange_size]

theorem siftUp_perm : ∀ (fuel i : Nat) (a : Array Entry), i < a.size →
    Array.Perm (siftUp fuel i a) a
  | 0, _, _, _ => Array.Perm.refl _
  | fuel + 1, i, a, hi => by
    simp only [siftUp]
    split
    · exact Array.Perm.refl _
    · next h0 =>
      split
      · exact Array.Perm.refl _
      · exact Array.Perm.trans
          (siftUp_perm fuel (parent i) (exchange a (parent i) i)
            (by rw [exchange_size]; exact Nat.lt_trans (parent_lt h0) hi))
          (exchange_perm a (Nat.lt_trans (parent_lt h0) hi) hi)

/-- **Sifting up restores the heap order.** -/
theorem siftUp_isHeap : ∀ (fuel i : Nat) (a : Array Entry), i < fuel → i < a.size →
    HeapExcept a i → ParentBelow a i → IsHeap (siftUp fuel i a)
  | 0, i, a, h, _, _, _ => absurd h (Nat.not_lt_zero i)
  | fuel + 1, i, a, hlt, hi, he, hb => by
    simp only [siftUp]
    by_cases h0 : i = 0
    · subst h0; exact heapExcept_zero he
    · rw [ite_eq_right h0]
      by_cases hstop : a[parent i]!.key ≤ a[i]!.key
      · rw [ite_eq_left hstop]; exact he.toIsHeap hstop
      · rw [ite_eq_right hstop]
        obtain ⟨he', hb'⟩ := heapExcept_exchange_up hi h0 he hb hstop
        exact siftUp_isHeap fuel (parent i) (exchange a (parent i) i)
          (Nat.lt_of_lt_of_le (parent_lt h0) (Nat.lt_succ_iff.mp hlt))
          (by rw [exchange_size]; exact Nat.lt_trans (parent_lt h0) hi) he' hb'

/-- **`push` keeps the heap a heap.** -/
theorem pushEntry_isHeap {a : Array Entry} (h : IsHeap a) (e : Entry) : IsHeap (pushEntry e a) := by
  have hpush : HeapExcept (a.push e) a.size := by
    intro p c hc hcN _
    have hc' : c < a.size := by have := isChild_lt hc; simp only [Array.size_push] at hcN; omega
    have hp : p < a.size := by have := isChild_lt hc; omega
    rw [getElem!_push_lt hp, getElem!_push_lt hc']
    exact h p c hc hc'
  have hb : ParentBelow (a.push e) a.size := by
    intro c hc hcN
    have := isChild_lt hc
    simp only [Array.size_push] at hcN
    omega
  exact siftUp_isHeap (a.push e).size ((a.push e).size - 1) (a.push e) (by simp) (by simp)
    (by simpa using hpush) (by simpa using hb)

theorem pushEntry_size (e : Entry) (a : Array Entry) : (pushEntry e a).size = a.size + 1 := by
  show (siftUp (a.push e).size ((a.push e).size - 1) (a.push e)).size = a.size + 1
  rw [siftUp_size]; simp

/-- **`push` adds exactly the given entry and changes nothing else.** -/
theorem pushEntry_toList (e : Entry) (a : Array Entry) :
    List.Perm (pushEntry e a).toList (a.toList ++ [e]) := by
  have hperm : Array.Perm (pushEntry e a) (a.push e) :=
    siftUp_perm (a.push e).size ((a.push e).size - 1) (a.push e) (by simp)
  have h1 := Array.perm_iff_toList_perm.mp hperm
  rw [Array.toList_push] at h1
  exact h1

/-! ## Sifting down -/

/-- Heap order holds for every parent/child pair except possibly the pairs whose parent is `i`
(the "bubble" that is on its way down). -/
def HeapExceptParent (a : Array Entry) (i : Nat) : Prop :=
  ∀ p c, IsChild p c → c < a.size → p ≠ i → a[p]!.key ≤ a[c]!.key

/-- `d` lies strictly below `i` in the heap. -/
inductive Descendant : Nat → Nat → Prop
  | child {i c : Nat} : IsChild i c → Descendant i c
  | trans {i c g : Nat} : IsChild i c → Descendant c g → Descendant i g

theorem Descendant.lt {i d : Nat} (h : Descendant i d) : i < d := by
  induction h with
  | child h => exact isChild_lt h
  | trans h _ ih => exact Nat.lt_trans (isChild_lt h) ih

/-- The bubble's parent is not larger than anything below the bubble.  When the bubble moves
down, the value in the bubble's old slot becomes the parent of the child that moved up, so it
has to be ≤ that whole subtree. -/
def ParentBelowSubtree (a : Array Entry) (i : Nat) : Prop :=
  ∀ d, Descendant i d → d < a.size → a[parent i]!.key ≤ a[d]!.key

/-- Below a child of the bubble the heap order is completely intact, so that child is not larger
than anything below it. -/
theorem HeapExceptParent.subtree {a : Array Entry} {x : Nat} (h : HeapExceptParent a x)
    {c d : Nat} (hxc : x < c) (hd : Descendant c d) (hdN : d < a.size) :
    a[c]!.key ≤ a[d]!.key := by
  revert hxc hdN
  induction hd with
  | child hcc => intro hxc hdN; exact h _ _ hcc hdN (by omega)
  | @trans c' e g hcc hdeg ih =>
      intro hxc hdN
      have he : e < a.size := by have := hdeg.lt; omega
      exact UInt64.le_trans (h c' e hcc he (by omega)) (ih (by have := isChild_lt hcc; omega) hdN)

theorem minChild_right {a : Array Entry} {i : Nat}
    (h : right i < a.size ∧ a[right i]!.key < a[left i]!.key) : minChild a i = right i := by
  show (if right i < a.size ∧ a[right i]!.key < a[left i]!.key then right i else left i) = right i
  exact ite_eq_left h

theorem minChild_left {a : Array Entry} {i : Nat}
    (h : ¬ (right i < a.size ∧ a[right i]!.key < a[left i]!.key)) : minChild a i = left i := by
  show (if right i < a.size ∧ a[right i]!.key < a[left i]!.key then right i else left i) = left i
  exact ite_eq_right h

theorem minChild_spec (a : Array Entry) {i : Nat} (hl : left i < a.size) :
    IsChild i (minChild a i) ∧ minChild a i < a.size ∧ i < minChild a i ∧
      ∀ c, IsChild i c → c < a.size → a[minChild a i]!.key ≤ a[c]!.key := by
  by_cases h : right i < a.size ∧ a[right i]!.key < a[left i]!.key
  · rw [minChild_right h]
    refine ⟨Or.inr rfl, h.1, by simp only [right]; omega, ?_⟩
    intro c hc hcN
    rcases hc with hc | hc
    · rw [hc]; exact UInt64.le_of_lt h.2
    · rw [hc]; exact UInt64.le_refl _
  · rw [minChild_left h]
    have him : i < left i := by simp only [left]; omega
    refine ⟨?_, ?_, him, ?_⟩
    · exact Or.inl rfl
    · exact hl
    intro c hc hcN
    rcases hc with hc | hc
    · rw [hc]; exact UInt64.le_refl _
    · rw [hc]
      have h2 : ¬ a[right i]!.key < a[left i]!.key := fun hlt => h ⟨hc ▸ hcN, hlt⟩
      simpa using h2

theorem HeapExceptParent.toIsHeap {a : Array Entry} {i : Nat} (h : HeapExceptParent a i)
    (hl : left i < a.size) (hstop : ¬ a[minChild a i]!.key < a[i]!.key) : IsHeap a := by
  intro p c hc hcN
  by_cases hpi : p = i
  · have hc' : IsChild i c := by rw [← hpi]; exact hc
    have h0 : a[i]!.key ≤ a[minChild a i]!.key := by simpa using hstop
    rw [hpi]
    exact UInt64.le_trans h0 ((minChild_spec a hl).2.2.2 c hc' hcN)
  · exact h p c hc hcN hpi

theorem heapExceptParent_leaf {a : Array Entry} {i : Nat} (h : HeapExceptParent a i)
    (hl : a.size ≤ left i) : IsHeap a := by
  intro p c hc hcN
  by_cases hpi : p = i
  · exfalso
    rw [← hpi] at hl
    have hlr : left p < right p := by simp [left, right]
    rcases hc with rfl | rfl <;> omega
  · exact h p c hc hcN hpi

/-- One sift-down step: after swapping the bubble with its smaller child, the heap order holds
everywhere except possibly below the bubble's new position, and the new position satisfies the
parent invariant (its parent now holds the child that moved up, which was a root of an intact
sub-heap). -/
theorem heapExceptParent_exchange_down {a : Array Entry} {i : Nat} (hi : i < a.size)
    (hl : left i < a.size)
    (he : HeapExceptParent a i) (hp : i ≠ 0 → ParentBelowSubtree a i)
    (hlt : a[minChild a i]!.key < a[i]!.key) :
    HeapExceptParent (exchange a i (minChild a i)) (minChild a i) ∧
      ParentBelowSubtree (exchange a i (minChild a i)) (minChild a i) := by
  obtain ⟨hmi, hmN, him, hmin⟩ := minChild_spec a hl
  refine ⟨?_, ?_⟩
  · intro q c hc hcN hqm
    rw [exchange_size] at hcN
    by_cases hqi : q = i
    · have hc' : IsChild i c := by rw [← hqi]; exact hc
      have e1 : (exchange a i (minChild a i))[q]! = a[minChild a i]! := by
        rw [hqi]; exact exchange_get_i a i (minChild a i) hi hmN
      by_cases hcm : c = minChild a i
      · have e2 : (exchange a i (minChild a i))[c]! = a[i]! := by
          rw [hcm]; exact exchange_get_j a i (minChild a i) hmN
        rw [e1, e2]; exact UInt64.le_of_lt hlt
      · have e2 : (exchange a i (minChild a i))[c]! = a[c]! :=
          exchange_get_ne a i (minChild a i) c (by have := isChild_lt hc'; omega) (by omega)
        rw [e1, e2]; exact hmin c hc' hcN
    · have e1 : (exchange a i (minChild a i))[q]! = a[q]! :=
        exchange_get_ne a i (minChild a i) q (Ne.symm hqi) (Ne.symm hqm)
      by_cases hcm : c = minChild a i
      · exfalso
        have h : q = i := by
          have h1 : q = parent c := (parent_of_isChild hc).symm
          rw [hcm, parent_of_isChild hmi] at h1
          exact h1
        exact hqi h
      · by_cases hci2 : c = i
        · have hi0 : i ≠ 0 := by
            intro h0
            rw [h0] at hci2
            rw [hci2] at hc
            exact absurd (isChild_pos hc) (Nat.lt_irrefl 0)
          have hq : q = parent i := by rw [← hci2]; exact (parent_of_isChild hc).symm
          have h4 : a[q]!.key ≤ a[minChild a i]!.key := by
            rw [hq]
            exact hp hi0 (minChild a i) (Descendant.child hmi) hmN
          have e2 : (exchange a i (minChild a i))[c]! = a[minChild a i]! := by
            rw [hci2]; exact exchange_get_i a i (minChild a i) hi hmN
          rw [e1, e2]; exact h4
        · have e2 : (exchange a i (minChild a i))[c]! = a[c]! :=
            exchange_get_ne a i (minChild a i) c (by omega) (by omega)
          rw [e1, e2]; exact he q c hc hcN hqi
  · intro d hd hdN
    rw [exchange_size] at hdN
    have hpm : parent (minChild a i) = i := parent_of_isChild hmi
    rw [hpm]
    have e1 : (exchange a i (minChild a i))[i]! = a[minChild a i]! :=
      exchange_get_i a i (minChild a i) hi hmN
    have e2 : (exchange a i (minChild a i))[d]! = a[d]! :=
      exchange_get_ne a i (minChild a i) d (by have := hd.lt; omega) (by have := hd.lt; omega)
    rw [e1, e2]
    exact he.subtree him hd hdN

theorem siftDown_size : ∀ (fuel i : Nat) (a : Array Entry), (siftDown fuel i a).size = a.size
  | 0, _, _ => rfl
  | fuel + 1, i, a => by
    simp only [siftDown]
    split
    · rfl
    · split
      · rw [siftDown_size fuel (minChild a i) (exchange a i (minChild a i)), exchange_size]
      · rfl

theorem siftDown_perm : ∀ (fuel i : Nat) (a : Array Entry), i < a.size →
    Array.Perm (siftDown fuel i a) a
  | 0, _, _, _ => Array.Perm.refl _
  | fuel + 1, i, a, hi => by
    simp only [siftDown]
    split
    · exact Array.Perm.refl _
    · next hl =>
      have hl' : left i < a.size := by omega
      have hmN : minChild a i < a.size := (minChild_spec a hl').2.1
      split
      · exact Array.Perm.trans
          (siftDown_perm fuel (minChild a i) (exchange a i (minChild a i))
            (by rw [exchange_size]; exact hmN))
          (exchange_perm a hi hmN)
      · exact Array.Perm.refl _

/-- **Sifting down restores the heap order.**  The fuel precondition `a.size ≤ i + fuel + 1` says
the fuel suffices to walk from `i` to a leaf: whenever fuel runs out, the bubble has reached a
leaf, where nothing is left to repair. -/
theorem siftDown_isHeap : ∀ (fuel i : Nat) (a : Array Entry), a.size ≤ i + fuel + 1 →
    i < a.size → HeapExceptParent a i → (i ≠ 0 → ParentBelowSubtree a i) →
    IsHeap (siftDown fuel i a)
  | 0, i, a, hP, hi, he, _ => by
      simp only [siftDown]
      exact heapExceptParent_leaf he (by simp only [left]; omega)
  | fuel + 1, i, a, hP, hi, he, hp => by
    simp only [siftDown]
    by_cases hl : a.size ≤ left i
    · rw [ite_eq_left hl]; exact heapExceptParent_leaf he hl
    · rw [ite_eq_right hl]
      have hl' : left i < a.size := by omega
      obtain ⟨_, hmN, him, _⟩ := minChild_spec a hl'
      by_cases hstop : a[minChild a i]!.key < a[i]!.key
      · rw [ite_eq_left hstop]
        obtain ⟨he', hp'⟩ := heapExceptParent_exchange_down hi hl' he hp hstop
        exact siftDown_isHeap fuel (minChild a i) (exchange a i (minChild a i))
          (by rw [exchange_size]; omega) (by rw [exchange_size]; exact hmN) he' (fun _ => hp')
      · rw [ite_eq_right hstop]; exact he.toIsHeap hl' hstop

/-! ## `pop` -/

/-- **The root is a minimum.** -/
theorem IsHeap.root_min {a : Array Entry} (h : IsHeap a) {k : Nat} (hk : k < a.size) :
    a[0]!.key ≤ a[k]!.key := by
  induction k using Nat.strong_induction_on with
  | ind k ih =>
    by_cases h0 : k = 0
    · rw [h0]; exact UInt64.le_refl _
    · have h1 : a[0]!.key ≤ a[parent k]!.key :=
        ih (parent k) (parent_lt h0) (Nat.lt_trans (parent_lt h0) hk)
      exact UInt64.le_trans h1 (h (parent k) k (isChild_parent h0) hk)

/-- The state `pop` hands to `siftDown`: the old last element sits at the root of an array from
which the old root has been removed, so heap order is intact below the root. -/
theorem pop_initial {a : Array Entry} (h : IsHeap a) (h2 : 1 < a.size) :
    HeapExceptParent ((exchange a 0 (a.size - 1)).pop) 0 := by
  have hsize : ((exchange a 0 (a.size - 1)).pop).size = a.size - 1 := by
    rw [Array.size_pop, exchange_size]
  have hb : ∀ k, k < ((exchange a 0 (a.size - 1)).pop).size →
      ((exchange a 0 (a.size - 1)).pop)[k]! = (exchange a 0 (a.size - 1))[k]! :=
    fun k hk => getElem!_pop hk
  intro p c hc hcN hp0
  have hcn : c < a.size - 1 := by rw [← hsize]; exact hcN
  rw [hb c hcN, hb p (by have := isChild_lt hc; omega),
    exchange_get_ne a 0 (a.size - 1) c (by have := isChild_pos hc; omega) (by omega),
    exchange_get_ne a 0 (a.size - 1) p (by omega) (by have := isChild_lt hc; omega)]
  exact h p c hc (by omega)

/-- **`pop` keeps the heap a heap.** -/
theorem popEntry_isHeap {a : Array Entry} (h : IsHeap a) (hpos : 0 < a.size) :
    IsHeap (popEntry a) := by
  rw [popEntry]
  by_cases h2 : 1 < a.size
  · rw [ite_eq_left h2]
    have hsize : ((exchange a 0 (a.size - 1)).pop).size = a.size - 1 := by
      rw [Array.size_pop, exchange_size]
    exact siftDown_isHeap (a.size - 1) 0 ((exchange a 0 (a.size - 1)).pop)
      (by simp only [hsize]; omega) (by simp only [hsize]; omega) (pop_initial h h2)
      (fun h0 => absurd rfl h0)
  · rw [ite_eq_right h2]
    by_cases h1 : a.size = 1
    · rw [ite_eq_left h1]; intro p c hc hcN; simp at hcN
    · exact absurd (show a.size = 1 from by omega) h1

theorem popEntry_size {a : Array Entry} (hpos : 0 < a.size) : (popEntry a).size = a.size - 1 := by
  rw [popEntry]
  by_cases h2 : 1 < a.size
  · rw [ite_eq_left h2, siftDown_size, Array.size_pop, exchange_size]
  · by_cases h1 : a.size = 1
    · rw [ite_eq_left h1]; simp [h1]
    · exact absurd (show a.size = 1 from by omega) h1

/-- **`pop` removes exactly the root and changes nothing else.** -/
theorem popEntry_toList {a : Array Entry} (hpos : 0 < a.size) :
    List.Perm ((popEntry a).toList ++ [a[0]!]) a.toList := by
  rw [popEntry]
  by_cases h2 : 1 < a.size
  · rw [ite_eq_left h2]
    have hn : a.size - 1 < a.size := by omega
    have hsize : (exchange a 0 (a.size - 1)).size = a.size := exchange_size a 0 (a.size - 1)
    have hlast : (exchange a 0 (a.size - 1))[(exchange a 0 (a.size - 1)).size - 1]! = a[0]! := by
      rw [hsize]; exact exchange_get_j a 0 (a.size - 1) hn
    have hsplit := toList_pop_append (xs := exchange a 0 (a.size - 1)) (h := by rw [hsize]; omega)
    rw [hlast] at hsplit
    have hperm : Array.Perm (siftDown (a.size - 1) 0 (exchange a 0 (a.size - 1)).pop)
        (exchange a 0 (a.size - 1)).pop :=
      siftDown_perm _ _ _ (by rw [Array.size_pop, exchange_size]; omega)
    have step1 := (Array.perm_iff_toList_perm.mp hperm).append_right [a[0]!]
    have step2 : List.Perm ((exchange a 0 (a.size - 1)).pop.toList ++ [a[0]!])
        (exchange a 0 (a.size - 1)).toList := by
      rw [hsplit]
    exact step1.trans
      (step2.trans (Array.perm_iff_toList_perm.mp (exchange_perm a (by omega) hn)))
  · rw [ite_eq_right h2]
    by_cases h1 : a.size = 1
    · rw [ite_eq_left h1]
      have hpop : a.pop = #[] := Array.size_eq_zero_iff.mp (by simp only [Array.size_pop, h1])
      have hsplit := toList_pop_append (xs := a) (h := by omega)
      have hlast : a[a.size - 1]! = a[0]! := by simp only [h1]
      have h2' : a.toList = [a[0]!] := by simp only [hsplit, hpop, hlast, Array.toList_empty,
        List.nil_append]
      show List.Perm ([a[0]!] : List Entry) a.toList
      rw [h2']
    · exact absurd (show a.size = 1 from by omega) h1

/-! ## The exported operations -/

/-- A fresh queue is a (trivially) valid heap. -/
theorem createExport_isHeap (capacity : UInt32) : IsHeap (createExport capacity) := by
  intro p c hc hcN
  simp [createExport] at hcN

theorem sizeExport_eq (a : Array Entry) : sizeExport a = a.size.toUInt32 := rfl

/-- Everything `push` promises. -/
theorem pushExport_spec {a : Array Entry} (h : IsHeap a) (id : UInt32) (key ver : UInt64) :
    IsHeap (pushExport a id key ver) ∧ (pushExport a id key ver).size = a.size + 1 ∧
      List.Perm (pushExport a id key ver).toList (⟨key, id, ver⟩ :: a.toList) := by
  refine ⟨pushEntry_isHeap h _, pushEntry_size _ _, ?_⟩
  have h1 := pushEntry_toList ⟨key, id, ver⟩ a
  have h2 : List.Perm (a.toList ++ [(⟨key, id, ver⟩ : Entry)]) (⟨key, id, ver⟩ :: a.toList) := by
    simp
  exact h1.trans h2

/-- Everything `pop` promises: the queue stays a heap, one entry fewer, exactly the root is gone,
and the accessors report that root (which `IsHeap.root_min` identifies with a smallest key). -/
theorem popExport_spec {a : Array Entry} (h : IsHeap a) (hpos : 0 < a.size) :
    IsHeap (popExport a) ∧ (popExport a).size = a.size - 1 ∧
      List.Perm ((popExport a).toList ++ [a[0]!]) a.toList ∧
      topKeyExport a = a[0]!.key ∧ topIdExport a = a[0]!.id ∧ topVerExport a = a[0]!.ver := by
  refine ⟨popEntry_isHeap h hpos, popEntry_size hpos, popEntry_toList hpos, ?_, ?_, ?_⟩ <;>
    simp [topKeyExport, topIdExport, topVerExport, hpos]

/-! ## Lazy invalidation: the client-side policy

The heap itself cannot delete from its middle, so a simplifier that re-costs a vertex pushes a
fresh entry and lets the outdated one surface later, where it is discarded.  This section
specifies that policy and proves it correct *against the compiled heap*:

* `popLive` pops until an entry the client still accepts surfaces (`popLive_some`), and reports
  "nothing left" only when no accepted entry remains (`popLive_none`);
* `Q` is the client state: the heap plus, for each id, the generation it currently accepts.
  `Q.push_ok_live`, `Q.remove_live`, `Q.pop_some`, `Q.pop_none` show that the live set changes
  exactly as intended and that `pop` returns a minimum of the live set.
-/

/-- Pops entries until one that the client still accepts surfaces; everything popped before it
was outdated and is discarded. -/
def popLive (cur : Entry → Bool) : Nat → Array Entry → Option (Entry × Array Entry)
  | 0, _ => none
  | fuel + 1, h =>
      if h.size = 0 then none
      else if cur h[0]! then some (h[0]!, popEntry h) else popLive cur fuel (popEntry h)

theorem popLive_some {cur : Entry → Bool} :
    ∀ (fuel : Nat) (h : Array Entry) (e : Entry) (h' : Array Entry),
      IsHeap h → popLive cur fuel h = some (e, h') →
      IsHeap h' ∧ cur e = true ∧ List.Subperm (h'.toList ++ [e]) h.toList ∧
        (∀ e' ∈ h.toList, cur e' = true → e.key ≤ e'.key) ∧
        List.Perm ((h'.toList.filter cur) ++ [e]) (h.toList.filter cur)
  | 0, h, e, h', _, hp => by simp [popLive] at hp
  | fuel + 1, h, e, h', hh, hp => by
      rw [popLive] at hp
      by_cases hs0 : h.size = 0
      · rw [ite_eq_left hs0] at hp
        exact absurd hp (by simp)
      · rw [ite_eq_right hs0] at hp
        have hpos : 0 < h.size := Nat.pos_of_ne_zero hs0
        by_cases hcur : cur h[0]! = true
        · rw [ite_eq_left hcur] at hp
          obtain ⟨he, hh'⟩ := Prod.mk.inj (Option.some.inj hp)
          subst he
          subst hh'
          refine ⟨popEntry_isHeap hh hpos, hcur, (popEntry_toList hpos).subperm, ?_, ?_⟩
          · intro e' hem _
            obtain ⟨k, hk, hke⟩ := Array.getElem_of_mem (Array.mem_toList_iff.mp hem)
            rw [← hke, ← getElem!_pos h k hk]
            exact hh.root_min hk
          · have hfilter := (popEntry_toList hpos).filter cur
            simpa [List.filter_append, hcur] using hfilter
        · rw [ite_eq_right hcur] at hp
          obtain ⟨h1, h2, h3, h4, h5⟩ :=
            popLive_some fuel (popEntry h) e h' (popEntry_isHeap hh hpos) hp
          have P2 : List.Perm ((popEntry h).toList ++ [h[0]!]) h.toList := popEntry_toList hpos
          have hstep : List.Subperm (popEntry h).toList h.toList :=
            (List.sublist_append_left (popEntry h).toList [h[0]!]).subperm.trans P2.subperm
          refine ⟨h1, h2, h3.trans hstep, ?_, ?_⟩
          · intro e' hem hcur'
            rcases List.mem_append.mp (P2.mem_iff.mpr hem) with hm | hm
            · exact h4 e' hm hcur'
            · have he' : e' = h[0]! := List.mem_singleton.mp hm
              rw [he'] at hcur'
              exact absurd hcur' hcur
          · refine h5.trans ?_
            have hfilter := P2.filter cur
            simpa [List.filter_append, hcur] using hfilter

theorem popLive_none {cur : Entry → Bool} :
    ∀ (fuel : Nat) (h : Array Entry), IsHeap h → h.size ≤ fuel →
      popLive cur fuel h = none → ∀ e' ∈ h.toList, cur e' = false
  | 0, h, _, hle, _, e', hem => by
      have h0 : h = #[] := Array.size_eq_zero_iff.mp (Nat.le_zero.mp hle)
      subst h0
      simp at hem
  | fuel + 1, h, hh, hle, hp, e', hem => by
      rw [popLive] at hp
      by_cases hs0 : h.size = 0
      · have h0 : h = #[] := Array.size_eq_zero_iff.mp hs0
        subst h0
        simp at hem
      · rw [ite_eq_right hs0] at hp
        have hpos : 0 < h.size := Nat.pos_of_ne_zero hs0
        by_cases hcur : cur h[0]! = true
        · rw [ite_eq_left hcur] at hp
          exact absurd hp (by simp)
        · rw [ite_eq_right hcur] at hp
          have hle' : (popEntry h).size ≤ fuel := by rw [popEntry_size hpos]; omega
          have hall := popLive_none fuel (popEntry h) (popEntry_isHeap hh hpos) hle' hp
          have P2 : List.Perm ((popEntry h).toList ++ [h[0]!]) h.toList := popEntry_toList hpos
          rcases List.mem_append.mp (P2.mem_iff.mpr hem) with hm | hm
          · exact hall e' hm
          · have he' : e' = h[0]! := List.mem_singleton.mp hm
            rw [he']
            simpa using hcur

/-- The client-side state: the heap plus, for each id, the generation it currently accepts. -/
structure Q where
  heap : Array Entry
  cur : UInt32 → Option UInt64

/-- An entry is current iff its id's accepted generation is the entry's generation. -/
def Q.curE (s : Q) (e : Entry) : Bool := decide (s.cur e.id = some e.ver)

/-- The entries the client would still accept, as a list (a multiset up to permutation). -/
def Q.live (s : Q) : List Entry := s.heap.toList.filter s.curE

/-- The invariant: a heap, no entry stored twice, and no generation used twice.  The last two
together give "at most one live entry per id". -/
def Q.Ok (s : Q) : Prop :=
  IsHeap s.heap ∧ s.heap.toList.Nodup ∧
    ∀ e₁ ∈ s.heap.toList, ∀ e₂ ∈ s.heap.toList, e₁.ver = e₂.ver → e₁ = e₂

/-- Insert (or re-cost) `id` with a never used generation `ver`. -/
def Q.push (s : Q) (id : UInt32) (key ver : UInt64) : Q :=
  ⟨pushEntry ⟨key, id, ver⟩ s.heap, fun x => if x = id then some ver else s.cur x⟩

/-- Forget `id`: its entry, if any, becomes outdated. -/
def Q.remove (s : Q) (id : UInt32) : Q :=
  ⟨s.heap, fun x => if x = id then none else s.cur x⟩

/-- Pop the smallest current entry; outdated entries that surface first are dropped. -/
def Q.pop (s : Q) : Option (UInt32 × UInt64 × Q) :=
  match popLive s.curE s.heap.size s.heap with
  | some (e, h) => some (e.id, e.key, ⟨h, fun x => if x = e.id then none else s.cur x⟩)
  | none => none

theorem Q.curE_push (s : Q) (id : UInt32) (key ver : UInt64) (e : Entry) :
    (Q.push s id key ver).curE e = if e.id = id then decide (ver = e.ver) else s.curE e := by
  by_cases h : e.id = id <;> simp [Q.curE, Q.push, h]

theorem Q.curE_remove (s : Q) (id : UInt32) (e : Entry) :
    (Q.remove s id).curE e = if e.id = id then false else s.curE e := by
  by_cases h : e.id = id <;> simp [Q.curE, Q.remove, h]

theorem Q.remove_ok {s : Q} (hok : s.Ok) (id : UInt32) : (Q.remove s id).Ok := hok

theorem Q.remove_live (s : Q) (id : UInt32) :
    (Q.remove s id).live = s.live.filter (fun e => !(e.id == id)) := by
  unfold Q.live
  rw [List.filter_filter]
  refine List.filter_congr (fun e _ => ?_)
  rw [Q.curE_remove]
  by_cases h : e.id = id <;> simp [h]

/-- **`push` keeps the invariant and updates the live set as intended**: the new entry is live,
and every earlier entry of the same id stops being live. -/
theorem Q.push_ok_live {s : Q} (hok : s.Ok) (id : UInt32) (key ver : UInt64)
    (hfresh : ∀ e ∈ s.heap.toList, e.ver ≠ ver) : (Q.push s id key ver).Ok ∧
    List.Perm (Q.push s id key ver).live ((s.live.filter fun e => !(e.id == id)) ++ [⟨key, id, ver⟩]) := by
  obtain ⟨hheap, hnodup, hver⟩ := hok
  have hmem : ∀ e' ∈ s.heap.toList, e' ≠ ⟨key, id, ver⟩ := by
    intro e' he' h
    exact hfresh e' he' (congrArg Entry.ver h)
  have hperm : List.Perm (pushEntry ⟨key, id, ver⟩ s.heap).toList
      (s.heap.toList ++ [(⟨key, id, ver⟩ : Entry)]) := pushEntry_toList _ _
  have hcur : ∀ e' ∈ s.heap.toList,
      (Q.push s id key ver).curE e' = (!(e'.id == id) && s.curE e') := by
    intro e' he'
    rw [Q.curE_push]
    by_cases h : e'.id = id
    · have hne : ver ≠ e'.ver := fun hv => hfresh e' he' hv.symm
      rw [ite_eq_left h]
      simp [hne, h]
    · rw [ite_eq_right h]
      simp [h]
  have hfilter : s.heap.toList.filter (Q.push s id key ver).curE =
      s.live.filter (fun e => !(e.id == id)) := by
    unfold Q.live
    rw [List.filter_filter]
    exact List.filter_congr hcur
  have hlive : List.Perm (Q.push s id key ver).live
      ((s.heap.toList.filter (Q.push s id key ver).curE) ++ [(⟨key, id, ver⟩ : Entry)]) := by
    unfold Q.live
    have hfilter' := hperm.filter (Q.push s id key ver).curE
    have h2 : ((s.heap.toList ++ [(⟨key, id, ver⟩ : Entry)]).filter (Q.push s id key ver).curE) =
        (s.heap.toList.filter (Q.push s id key ver).curE) ++ [(⟨key, id, ver⟩ : Entry)] := by
      simp [List.filter_append, Q.curE, Q.push]
    rw [h2] at hfilter'
    exact hfilter'
  refine ⟨⟨pushEntry_isHeap hheap _, ?_, ?_⟩, ?_⟩
  · refine hperm.nodup_iff.mpr (List.nodup_append.mpr ⟨hnodup, List.nodup_singleton _, ?_⟩)
    intro x hx y hy
    rw [List.mem_singleton.mp hy]
    exact hmem x hx
  · intro e₁ hm1 e₂ hm2 hve
    rcases List.mem_append.mp (hperm.mem_iff.mp hm1) with m1 | m1 <;>
      rcases List.mem_append.mp (hperm.mem_iff.mp hm2) with m2 | m2
    · exact hver e₁ m1 e₂ m2 hve
    · exact absurd (hve.trans (congrArg Entry.ver (List.mem_singleton.mp m2))) (hfresh e₁ m1)
    · exact absurd (hve.symm.trans (congrArg Entry.ver (List.mem_singleton.mp m1))) (hfresh e₂ m2)
    · rw [List.mem_singleton.mp m1, List.mem_singleton.mp m2]
  · rw [hfilter] at hlive
    exact hlive

/-- **A successful `pop` returns a smallest live entry and removes exactly it.** -/
theorem Q.pop_some {s : Q} (hok : s.Ok) {id : UInt32} {key : UInt64} {s' : Q}
    (hp : Q.pop s = some (id, key, s')) :
    s'.Ok ∧ ∃ ver : UInt64, s.cur id = some ver ∧
      List.Perm (s'.live ++ [⟨key, id, ver⟩]) s.live ∧ ∀ e' ∈ s.live, key ≤ e'.key := by
  obtain ⟨hheap, hnodup, hver⟩ := hok
  unfold Q.pop at hp
  split at hp
  · next e h heq =>
      obtain ⟨h1, h23⟩ := Prod.mk.inj (Option.some.inj hp)
      obtain ⟨h2, h3⟩ := Prod.mk.inj h23
      subst h1
      subst h2
      obtain ⟨hheap', hcur, hsub, hmin, hfilt⟩ :=
        popLive_some s.heap.size s.heap e h hheap heq
      have hcur' : s.cur e.id = some e.ver := of_decide_eq_true hcur
      obtain ⟨a, hpa, hps⟩ := hsub
      have ha_nodup : (h.toList ++ [e]).Nodup :=
        hpa.nodup_iff.mp (List.Nodup.sublist hps hnodup)
      have hnodup' : h.toList.Nodup := (List.nodup_append.mp ha_nodup).1
      have hnotmem : e ∉ h.toList := by
        intro hm
        obtain ⟨_, _, hdisj⟩ := List.nodup_append.mp ha_nodup
        exact hdisj e hm e (List.mem_singleton.mpr rfl) rfl
      have hmem' : ∀ e₁ ∈ h.toList, e₁ ∈ s.heap.toList := fun e₁ hm =>
        hps.subset (hpa.mem_iff.mpr (List.mem_append.mpr (Or.inl hm)))
      have hes : e ∈ s.heap.toList :=
        hps.subset (hpa.mem_iff.mpr (List.mem_append.mpr (Or.inr (List.mem_singleton.mpr rfl))))
      -- no live entry of the same id survives
      have hnone : ∀ x ∈ h.toList.filter s.curE, x.id ≠ e.id := by
        intro x hx hxe
        obtain ⟨hxm, hxc⟩ := List.mem_filter.mp hx
        have hxc' : s.cur x.id = some x.ver := of_decide_eq_true hxc
        have hxv : x.ver = e.ver := by
          rw [hxe] at hxc'
          exact (Option.some.inj (hcur'.symm.trans hxc')).symm
        have hxeq : x = e := hver x (hmem' x hxm) e hes hxv
        rw [hxeq] at hxm
        exact hnotmem hxm
      have hcurE' : ∀ x ∈ h.toList,
          (⟨h, fun y => if y = e.id then none else s.cur y⟩ : Q).curE x =
            (!(x.id == e.id) && s.curE x) := by
        intro x _
        by_cases hx : x.id = e.id <;> simp [Q.curE, hx]
      have hs1 : (⟨h, fun y => if y = e.id then none else s.cur y⟩ : Q).live =
          (h.toList.filter s.curE).filter (fun x => !(x.id == e.id)) := by
        simp only [Q.live]
        rw [List.filter_filter]
        exact List.filter_congr hcurE'
      rw [← h3]
      have hfilt' : (⟨h, fun y => if y = e.id then none else s.cur y⟩ : Q).live =
          h.toList.filter s.curE := by
        rw [hs1, List.filter_eq_self.mpr (fun x hx => by simp [hnone x hx])]
      refine ⟨⟨hheap', hnodup',
          fun e₁ hm1 e₂ hm2 hve => hver e₁ (hmem' e₁ hm1) e₂ (hmem' e₂ hm2) hve⟩,
        e.ver, hcur', ?_, ?_⟩
      · rw [hfilt']
        exact hfilt
      · intro e' hem
        exact hmin e' (List.mem_filter.mp hem).1 (List.mem_filter.mp hem).2
  · exact absurd hp (by simp)

/-- **`pop` reports "empty" only when nothing live is left.** -/
theorem Q.pop_none {s : Q} (hok : s.Ok) (hp : Q.pop s = none) : s.live = [] := by
  obtain ⟨hheap, _, _⟩ := hok
  unfold Q.pop at hp
  split at hp
  · exact absurd hp (by simp)
  · next heq =>
      have hall := popLive_none s.heap.size s.heap hheap (Nat.le_refl _) heq
      unfold Q.live
      exact List.filter_eq_nil_iff.mpr (fun e' he' => by simp [hall e' he'])

/-! ## Work bounds

A heap that is correct but slow is not what the simplifier needs, so the compiled kernel also
comes with bounds on the work it does.  `siftUpCount` and `siftDownCount` are copies of the two
sift functions that additionally return the number of swaps they perform.

* `siftUpCount_fst`, `siftDownCount_fst` show the copies return exactly what the compiled sift
  functions return (`pushEntry_eq_count`, `popEntry_eq_count` lift this to `push` and `pop`);
* `siftUpCount_le`, `siftDownCount_le` are the inductive invariants `2^k ≤ i + 1` and
  `2^k · (i + 1) ≤ size`, where `k` is the number of swaps started from index `i`;
* `pushEntry_swaps_le`, `popEntry_swaps_le` instantiate them at the root paths:

  * a `push` into an `n`-element heap performs at most `⌊log₂ (n + 1)⌋` swaps;
  * a `pop` from an `n`-element heap (`n > 1`) performs at most `⌊log₂ (n - 1)⌋` swaps.

A swap is a constant number of array reads and writes, so apart from the amortised `Array.push`
these bound the array traffic of each operation logarithmically.
-/

/-- `siftUp` plus the number of swaps it performs. -/
def siftUpCount : Nat → Nat → Array Entry → Array Entry × Nat
  | 0, _, a => (a, 0)
  | fuel + 1, i, a =>
      if i = 0 then (a, 0)
      else if a[parent i]!.key ≤ a[i]!.key then (a, 0)
      else
        ((siftUpCount fuel (parent i) (exchange a (parent i) i)).1,
          (siftUpCount fuel (parent i) (exchange a (parent i) i)).2 + 1)

/-- `siftDown` plus the number of swaps it performs. -/
def siftDownCount : Nat → Nat → Array Entry → Array Entry × Nat
  | 0, _, a => (a, 0)
  | fuel + 1, i, a =>
      if a.size ≤ left i then (a, 0)
      else if a[minChild a i]!.key < a[i]!.key then
        ((siftDownCount fuel (minChild a i) (exchange a i (minChild a i))).1,
          (siftDownCount fuel (minChild a i) (exchange a i (minChild a i))).2 + 1)
      else (a, 0)

/-- The instrumented copy computes the same array as `siftUp`. -/
theorem siftUpCount_fst (fuel : Nat) : ∀ (i : Nat) (a : Array Entry),
    (siftUpCount fuel i a).1 = siftUp fuel i a := by
  induction fuel with
  | zero => intro i _; rfl
  | succ fuel ih =>
      intro i a
      simp only [siftUpCount, siftUp]
      by_cases h0 : i = 0
      · simp [h0]
      · rw [ite_eq_right h0, ite_eq_right h0]
        by_cases hle : a[parent i]!.key ≤ a[i]!.key
        · rw [ite_eq_left hle, ite_eq_left hle]
        · rw [ite_eq_right hle, ite_eq_right hle]
          exact ih (parent i) (exchange a (parent i) i)

/-- The instrumented copy computes the same array as `siftDown`. -/
theorem siftDownCount_fst (fuel : Nat) : ∀ (i : Nat) (a : Array Entry),
    (siftDownCount fuel i a).1 = siftDown fuel i a := by
  induction fuel with
  | zero => intro i _; rfl
  | succ fuel ih =>
      intro i a
      simp only [siftDownCount, siftDown]
      by_cases hl : a.size ≤ left i
      · rw [ite_eq_left hl, ite_eq_left hl]
      · rw [ite_eq_right hl, ite_eq_right hl]
        by_cases hlt : a[minChild a i]!.key < a[i]!.key
        · rw [ite_eq_left hlt, ite_eq_left hlt]
          exact ih (minChild a i) (exchange a i (minChild a i))
        · rw [ite_eq_right hlt, ite_eq_right hlt]

/-- Starting a sift-up at index `i`, `k` swaps imply `2 ^ k ≤ i + 1`: every swap at least halves
`i + 1`, because `2 · (parent j + 1) ≤ j + 1` for `j ≠ 0`. -/
theorem siftUpCount_le : ∀ (fuel i : Nat) (a : Array Entry),
    2 ^ (siftUpCount fuel i a).2 ≤ i + 1 := by
  intro fuel
  induction fuel with
  | zero => intro i _; simp [siftUpCount]
  | succ fuel ih =>
      intro i a
      simp only [siftUpCount]
      by_cases h0 : i = 0
      · simp [h0]
      · rw [ite_eq_right h0]
        by_cases hle : a[parent i]!.key ≤ a[i]!.key
        · rw [ite_eq_left hle]; simp
        · rw [ite_eq_right hle]
          dsimp only
          have h := ih (parent i) (exchange a (parent i) i)
          have hpow : 2 ^ ((siftUpCount fuel (parent i) (exchange a (parent i) i)).2 + 1)
              = 2 * 2 ^ (siftUpCount fuel (parent i) (exchange a (parent i) i)).2 := by
            rw [Nat.pow_succ]; exact Nat.mul_comm _ _
          have hstep : 2 * (parent i + 1) ≤ i + 1 := by
            have h1 : 1 ≤ i := by omega
            simp only [parent]
            omega
          rw [hpow]
          calc 2 * 2 ^ (siftUpCount fuel (parent i) (exchange a (parent i) i)).2
              ≤ 2 * (parent i + 1) := Nat.mul_le_mul_left _ h
            _ ≤ i + 1 := hstep

/-- Starting a sift-down at index `i` in a heap of size `n`, `k` swaps imply `2 ^ k · (i + 1) ≤ n`:
every swap at least doubles `i + 1`, because the bubble moves to a child (`≥ left i = 2 i + 1`)
which must exist. -/
theorem siftDownCount_le : ∀ (fuel i : Nat) (a : Array Entry), i < a.size →
    2 ^ (siftDownCount fuel i a).2 * (i + 1) ≤ a.size := by
  intro fuel
  induction fuel with
  | zero =>
      intro i a hi
      simp only [siftDownCount, Nat.pow_zero, Nat.one_mul]
      omega
  | succ fuel ih =>
      intro i a hi
      simp only [siftDownCount]
      by_cases hl : a.size ≤ left i
      · rw [ite_eq_left hl]
        simp only [Nat.pow_zero, Nat.one_mul]
        omega
      · rw [ite_eq_right hl]
        have hl' : left i < a.size := by omega
        obtain ⟨_, hchildN, _, _⟩ := minChild_spec a hl'
        have hchild : 2 * (i + 1) ≤ minChild a i + 1 := by
          by_cases hr : right i < a.size ∧ a[right i]!.key < a[left i]!.key
          · rw [minChild_right hr]; simp only [right]; omega
          · rw [minChild_left hr]; simp only [left]; omega
        by_cases hlt : a[minChild a i]!.key < a[i]!.key
        · rw [ite_eq_left hlt]
          dsimp only
          have hex : (exchange a i (minChild a i)).size = a.size := exchange_size _ _ _
          have h := ih (minChild a i) (exchange a i (minChild a i)) (by rw [hex]; exact hchildN)
          have hpow : ∀ k : Nat, 2 ^ (k + 1) = 2 * 2 ^ k := by
            intro k; rw [Nat.pow_succ]; exact Nat.mul_comm _ _
          rw [hpow, hex] at *
          calc 2 * 2 ^ (siftDownCount fuel (minChild a i) (exchange a i (minChild a i))).2 * (i + 1)
              = 2 ^ (siftDownCount fuel (minChild a i) (exchange a i (minChild a i))).2 * (2 * (i + 1)) := by
                ring
            _ ≤ 2 ^ (siftDownCount fuel (minChild a i) (exchange a i (minChild a i))).2 * (minChild a i + 1) :=
                Nat.mul_le_mul_left _ hchild
            _ ≤ a.size := h
        · rw [ite_eq_right hlt]
          simp only [Nat.pow_zero, Nat.one_mul]
          omega

/-- Swaps performed by the sift-up inside `pushEntry e a`. -/
def pushEntrySwaps (e : Entry) (a : Array Entry) : Nat :=
  (siftUpCount (a.push e).size ((a.push e).size - 1) (a.push e)).2

/-- Swaps performed by the sift-down inside `popEntry a`. -/
def popEntrySwaps (a : Array Entry) : Nat :=
  (siftDownCount (a.size - 1) 0 ((exchange a 0 (a.size - 1)).pop)).2

theorem pushEntry_eq_count (e : Entry) (a : Array Entry) :
    pushEntry e a = (siftUpCount (a.push e).size ((a.push e).size - 1) (a.push e)).1 := by
  show siftUp (a.push e).size ((a.push e).size - 1) (a.push e) = _
  rw [siftUpCount_fst]

theorem popEntry_eq_count {a : Array Entry} (h2 : 1 < a.size) :
    popEntry a = (siftDownCount (a.size - 1) 0 ((exchange a 0 (a.size - 1)).pop)).1 := by
  rw [popEntry, ite_eq_left h2]
  exact (siftDownCount_fst _ _ _).symm

/-- **A push into an `n`-element heap performs at most `⌊log₂ (n + 1)⌋` swaps.** -/
theorem pushEntry_swaps_le (e : Entry) (a : Array Entry) :
    pushEntrySwaps e a ≤ Nat.log2 (a.size + 1) := by
  unfold pushEntrySwaps
  have h := siftUpCount_le (a.push e).size ((a.push e).size - 1) (a.push e)
  have hsz : (a.push e).size - 1 + 1 = a.size + 1 := by rw [Array.size_push]; omega
  rw [hsz] at h
  exact (Nat.le_log2 (by omega)).mpr h

/-- **A pop from an `n`-element heap (`n > 1`) performs at most `⌊log₂ (n - 1)⌋` swaps.** -/
theorem popEntry_swaps_le {a : Array Entry} (h2 : 1 < a.size) :
    popEntrySwaps a ≤ Nat.log2 (a.size - 1) := by
  have hs : ((exchange a 0 (a.size - 1)).pop).size = a.size - 1 := by
    rw [Array.size_pop, exchange_size]
  unfold popEntrySwaps
  have h := siftDownCount_le (a.size - 1) 0 ((exchange a 0 (a.size - 1)).pop) (by rw [hs]; omega)
  rw [hs] at h
  have h' : 2 ^ (siftDownCount (a.size - 1) 0 ((exchange a 0 (a.size - 1)).pop)).2 ≤ a.size - 1 := by
    simpa [Nat.zero_add, Nat.mul_one] using h
  exact (Nat.le_log2 (by omega)).mpr h'

end Optima.Core
