---
id: tk-ef54da
type: task
status: open
priority: critical
title: [P3] Implement static type checker, 2nd-class borrow/ownership checker & capability verifier (al-check)
created_at: 2026-12-02T23:23:48Z
updated_at: 2026-12-02T23:23:48Z
created_by: architect
tags: phase-3, compiler, typecheck, borrowcheck, capabilities
---

## Goal
Implement the core static verification engine (`al-check`) enforcing all safety properties in `DESIGN.md` Section 5 (Sections 5.1–5.5): strict nominal typing, affine single-ownership / move tracking, non-escaping second-class borrows with disjoint-path exclusivity, `update_point` quiescence, and capability/purity enforcement.

## Dependencies
- `tk-032412` (`[P2]` `al-ir`).

## Owned Files
- `compiler/crates/al-check/src/lib.rs`
- `compiler/crates/al-check/src/types.rs`
- `compiler/crates/al-check/src/borrow.rs`
- `compiler/crates/al-check/src/caps.rs`
- `compiler/crates/al-check/tests/static_checks.rs`

## Detailed Requirements
1. **Strict Type Checking (`types.rs`):**
   - Nominal typing for `struct` and `enum`; zero implicit numeric conversions (require explicit `cast<T>(expr)`).
   - Exhaustive struct literal initialization (reject missing or unknown fields).
   - Validate built-in `Arena<T>` / `Handle<T>` / `Option<T>` operations (`arena_alloc`, `arena_free`, `arena_contains`, `arena_get`, `arena_set`, `Some`, `None`).
   - Verify all non-`void` control-flow paths return a value; validate `cell` hook signatures (`init`, `step`, optional `destroy`) and `invariant` expressions evaluate to `bool`.
2. **Single Ownership & Move Checking (`borrow.rs`):**
   - Classify `Copy` vs. `Owned` types (`Arena<T>` and any struct transitively containing an `Owned` field are `Owned`).
   - Track moved-out state across branches (`if`/`else`, `while`); reject any read/borrow/move of a moved-out binding with `E_USE_AFTER_MOVE`.
3. **Second-Class Borrow & Exclusivity Checking (`borrow.rs`):**
   - Enforce `E_BORROW_ESCAPE`: `in`/`inout` may never appear as struct/array/arena/option types or function return types.
   - Enforce `E_MUTATE_IN`: disallow assignments or `inout` passes through `in` parameters or immutable `let` bindings.
   - Enforce `E_ALIAS_CONFLICT`: in every call `f(a1, ..., an)`, if any argument is `inout`, reject overlapping root paths across arguments (allow provably disjoint struct fields like `s.a` and `s.b`; reject overlapping prefixes like `s` and `s.a` or dynamic array indices on the same root).
   - Enforce `E_BORROW_ACROSS_UPDATE_POINT`: reject `update_point;` inside any scope holding an active `in`/`inout` borrow of `cell.state`.
4. **Capability & Purity Checking (`caps.rs`):**
   - Require `caps(callee) ⊆ caps(caller)` (`E_CAP_MISSING`) and `caps(cell_hook) ⊆ caps(cell)` (`E_CELL_CAP_EXCEEDED`).
   - Enforce `caps == []` on all `invariant` expressions (`E_IMPURE_INVARIANT`) and `migrate` blocks (`E_IMPURE_MIGRATE`).
   - Enforce `extern` calls require the declared capability and only use C-ABI-safe types.
5. **Structured Diagnostics:**
   - Every check returns structured JSON-serializable `Diagnostic` objects with stable error codes, exact source spans, and machine-readable details (e.g., conflicting paths, expected/found types, missing capability).

## Acceptance Criteria
- Positive test suite passes for pure cells, `Arena<T>`/`Handle<T>` cells, disjoint-field `inout` calls, `extern` C-FFI with matching `caps`, and `counter.al`.
- Negative test suite explicitly asserts exact error codes for: implicit cast, missing struct field, `E_USE_AFTER_MOVE`, `E_BORROW_ESCAPE`, `E_MUTATE_IN`, `E_ALIAS_CONFLICT`, `E_BORROW_ACROSS_UPDATE_POINT`, `E_CAP_MISSING`, `E_CELL_CAP_EXCEEDED`, `E_IMPURE_INVARIANT`, `E_IMPURE_MIGRATE`.
- `cargo test -p al-check` passes cleanly.

## Log
- 2026-12-02T23:23:48Z [architect] created
