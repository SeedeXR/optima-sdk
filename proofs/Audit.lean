/-
Copyright (c) 2026 Seede XR & Contributors. MIT license.

# Axiom audit

Imports every proof module and prints the axioms every public theorem depends on.
Also verifies programmatically during elaboration that no theorem depends on `sorryAx`
or any axiom outside Lean's three standard axioms (`propext`, `Classical.choice`, `Quot.sound`).
-/
import Lean
import Optima.Heap.Proofs
import Optima.Quadric.Proofs
import Optima.Collapse.Proofs
import Optima.Rounding.Proofs

open Lean

private def allowedAxioms : List Name :=
  [``propext, ``Classical.choice, ``Quot.sound]

private def auditedTheorems : List Name := [
  -- Compiled priority queue kernel (Optima.Core.Heap + Optima.Heap.Proofs)
  ``Optima.Core.createExport_isHeap,
  ``Optima.Core.sizeExport_eq,
  ``Optima.Core.pushExport_spec,
  ``Optima.Core.popExport_spec,
  ``Optima.Core.IsHeap.root_min,
  ``Optima.Core.siftUpCount_fst,
  ``Optima.Core.siftDownCount_fst,
  ``Optima.Core.pushEntry_eq_count,
  ``Optima.Core.popEntry_eq_count,
  ``Optima.Core.pushEntry_swaps_le,
  ``Optima.Core.popEntry_swaps_le,
  -- Lazy-invalidation client policy
  ``Optima.Core.popLive_some,
  ``Optima.Core.popLive_none,
  ``Optima.Core.Q.remove_ok,
  ``Optima.Core.Q.remove_live,
  ``Optima.Core.Q.push_ok_live,
  ``Optima.Core.Q.pop_some,
  ``Optima.Core.Q.pop_none,
  -- Quadric error metric algebra
  ``Optima.Quadric.Quad.plane_error,
  ``Optima.Quadric.Quad.add_error,
  ``Optima.Quadric.Quad.error_nonneg,
  ``Optima.Quadric.Quad.error_eq,
  ``Optima.Quadric.Quad.quad_pos_of_gershgorin,
  ``Optima.Quadric.Quad.error_ge,
  ``Optima.Quadric.Quad.eq_of_error_eq,
  -- Edge-collapse topological validity
  ``Optima.Collapse.collapseSet_eq,
  ``Optima.Collapse.collapseMap_injOn_iff,
  ``Optima.Collapse.collapseSet_card_eq_three_iff,
  ``Optima.Collapse.collapse_duplicate,
  ``Optima.Collapse.collapseSet_injOn_of_no_mirror,
  -- Rounding in the quadric error (standard model of floating point)
  ``Optima.Rounding.Approx.add,
  ``Optima.Rounding.Approx.mul,
  ``Optima.Rounding.flError_close,
  ``Optima.Rounding.gamma7_le,
  ``Optima.Rounding.flError_lt
]

run_meta do
  for thm in auditedTheorems do
    let axioms ← collectAxioms thm
    let bad := axioms.filter fun ax => !allowedAxioms.contains ax
    if !bad.isEmpty then
      throwError "theorem `{thm}` depends on disallowed axioms: {bad.toList}"
    logInfo m!"{thm}: {axioms.toList}"

def main : IO Unit :=
  IO.println s!"optima axiom audit passed: {auditedTheorems.length} theorems verified (only standard axioms)."
