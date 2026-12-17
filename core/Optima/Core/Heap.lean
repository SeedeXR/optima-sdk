/-
Copyright (c) 2026 Seede XR & Contributors. MIT license.

# Binary min-heap — executable core

This module is written against Lean's core library only, so it is compiled to C and linked into
the C++ library (`liboptima`) without Mathlib.  The proofs are in the sibling `proofs` package
(`proofs/Optima/Heap/Proofs.lean`).

The heap is an `Array Entry` in which every parent is ordered before its children by `key`.
Each entry carries a payload `id` and a caller-chosen generation `ver`: a simplifier that
re-costs an element pushes a fresh entry and simply ignores an outdated one when it surfaces
("lazy invalidation").  Because the heap never has to delete from its middle, every operation
is a sequence of swaps between two slots, which keeps both the code and its proof small:

* `pushEntry`  appends and sifts the new element up;
* `popRoot`    swaps the root with the last slot, drops it, sifts the last element down.

## C ABI conventions (binding for every `@[export]` below)

Lean's compiler refuses `@[export]` on definitions with borrowed (`@&`) parameters, so **every
exported function below consumes its `Array` argument**: ownership moves to the callee, which
releases it when done.  Therefore:

* `optima_heap_push` / `optima_heap_pop` return the (possibly relocated) queue; callers must not
  use the old pointer afterwards;
* `optima_heap_size` / `optima_heap_top_*` consume the queue they inspect.  A caller that only
  wants to look must first retain it (`lean_inc`) — which is exactly what the C++ wrapper does:
  its public `optima_pq_size` / `optima_pq_top_*` take a borrowed pointer, retain it, and call
  the consuming export.

Getting this wrong is not a theoretical concern: calling a consuming accessor on a queue held
by a single reference frees that queue.  The C++ wrapper (`optima::PriorityQueue`) is the only
intended client and is exercised by differential tests against the native implementation.
-/

namespace Optima.Core

/-- One heap entry: sort key, payload id, and the caller's generation stamp. -/
structure Entry where
  key : UInt64
  id : UInt32
  ver : UInt64
  deriving DecidableEq, Inhabited

/-- Swap the contents of two slots.  Both elements are read *before* the first write: `getElem!`
hands out owned references, so the element displaced by the first write stays alive for the
second, and the array itself is referenced exactly once per write, which lets the runtime update
it in place instead of copying it (see the `exchange` lemma and the performance notes). -/
def exchange (a : Array Entry) (i j : Nat) : Array Entry :=
  let x := a[i]!
  let y := a[j]!
  (a.set! i y).set! j x

/-- Parent index of `i` in a binary heap (the root is its own parent). -/
@[inline] def parent (i : Nat) : Nat := (i - 1) / 2

/-- Index of the left child of `i`. -/
@[inline] def left (i : Nat) : Nat := 2 * i + 1

/-- Index of the right child of `i`. -/
@[inline] def right (i : Nat) : Nat := 2 * i + 2

/-- `c` is a child index of `i`. -/
def IsChild (i c : Nat) : Prop := c = left i ∨ c = right i

/-- Every parent is ordered before its children. -/
def IsHeap (a : Array Entry) : Prop := ∀ i c, IsChild i c → c < a.size → a[i]!.key ≤ a[c]!.key

/-- Moves the element at index `i` up while it is smaller than its parent.  `i < fuel` is enough
because the index strictly decreases. -/
def siftUp : Nat → Nat → Array Entry → Array Entry
  | 0, _, a => a
  | fuel + 1, i, a =>
    if i = 0 then a
    else if a[parent i]!.key ≤ a[i]!.key then a
    else siftUp fuel (parent i) (exchange a (parent i) i)

/-- The smaller of `i`'s existing children (`i` has at least one child). -/
def minChild (a : Array Entry) (i : Nat) : Nat :=
  if right i < a.size ∧ a[right i]!.key < a[left i]!.key then right i else left i

/-- Moves the element at index `i` down while a child is smaller.  `i < fuel` is enough because
the index strictly increases. -/
def siftDown : Nat → Nat → Array Entry → Array Entry
  | 0, _, a => a
  | fuel + 1, i, a =>
    if a.size ≤ left i then a
    else if a[minChild a i]!.key < a[i]!.key then siftDown fuel (minChild a i) (exchange a i (minChild a i))
    else a

/-- Removes the root (the minimum).  The root is swapped with the last slot and dropped; the
element that came last is sifted down from the root. -/
def popRoot (a : Array Entry) : Option (Entry × Array Entry) :=
  if 1 < a.size then
    some (a[0]!, siftDown (a.size - 1) 0 ((exchange a 0 (a.size - 1)).pop))
  else if a.size = 1 then some (a[0]!, #[])
  else none

/-- Appends `e` and restores the heap order. -/
def pushEntry (e : Entry) (a : Array Entry) : Array Entry :=
  let a := a.push e
  siftUp a.size (a.size - 1) a

/-- C ABI, raw layer (wrapped for C++ by `include/optima/verified.h`). -/
@[export optima_heap_create]
def createExport (capacity : UInt32) : Array Entry := Array.mkEmpty capacity.toNat

@[export optima_heap_push]
def pushExport (a : Array Entry) (id : UInt32) (key : UInt64) (ver : UInt64) : Array Entry :=
  pushEntry { key, id, ver } a

/-- `popRoot` without the removed entry.  `a` is used *linearly* (at most one owning use on every
path): returning `a` itself in the `none` branch after passing it to `popRoot` would force the
runtime to keep a second reference, and every in-place update inside would then copy the array. -/
def popEntry (a : Array Entry) : Array Entry :=
  if 1 < a.size then siftDown (a.size - 1) 0 ((exchange a 0 (a.size - 1)).pop)
  else if a.size = 1 then #[]
  else a

@[export optima_heap_pop]
def popExport (a : Array Entry) : Array Entry := popEntry a

@[export optima_heap_size]
def sizeExport (a : Array Entry) : UInt32 := a.size.toUInt32

@[export optima_heap_top_key]
def topKeyExport (a : Array Entry) : UInt64 := if 0 < a.size then a[0]!.key else 0

@[export optima_heap_top_id]
def topIdExport (a : Array Entry) : UInt32 := if 0 < a.size then a[0]!.id else 0

@[export optima_heap_top_ver]
def topVerExport (a : Array Entry) : UInt64 := if 0 < a.size then a[0]!.ver else 0

end Optima.Core
