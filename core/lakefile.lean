import Lake
open Lake DSL

/-!
# optima_core — executable verified core

Standalone, dependency-free Lake package holding the Lean code that is compiled to C and
linked into the shipped library (`Optima.Core.Heap`, `Optima.Core.Api`).  It imports only
Lean's core library, so building it needs nothing but the pinned toolchain: no Mathlib and
no network access.  `cmake -DOPTIMA_WITH_LEAN=ON` runs `lake build OptimaCore` here.

The machine-checked proofs about this code live in `../proofs`, which requires this package
locally: `cd proofs && lake build Optima audit && lake exe audit`.
-/

package «optima_core» where
  version := v!"0.3.0"

/-- Everything the C++ library links against is reachable from these two modules. -/
@[default_target]
lean_lib «OptimaCore» where
  roots := #[`Optima.Core.Heap, `Optima.Core.Api]
