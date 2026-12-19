import Lake
open Lake DSL

/-!
# optima — formal proofs

This Lake package holds the specifications and machine-checked proofs about `optima`'s
executable core (`../core`, required below) and about the mathematics the C++ engine
implements: the lazy-invalidation priority-queue policy, quadric error metrics, and
edge-collapse validity.  These modules may import Mathlib.

`lake build Optima audit && lake exe audit` checks every proof and prints the axioms each
audited theorem depends on.
-/

package «optima» where
  version := v!"0.3.0"

/-- All proof modules. -/
@[default_target]
lean_lib «Optima» where
  roots := #[`Optima.Quadric.Proofs, `Optima.Heap.Proofs, `Optima.Collapse.Proofs, `Optima.Rounding.Proofs]

/-- Prints the axioms every theorem depends on (should be only the standard three). -/
@[default_target]
lean_exe «audit» where
  root := `Audit
  supportInterpreter := true

require optima_core from ".." / "core"

require mathlib from git
  "https://github.com/leanprover-community/mathlib4.git" @ "v4.36.0"
