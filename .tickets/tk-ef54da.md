---
id: tk-ef54da
type: task
status: open
priority: critical
title: [P3] al-check: types, ownership, second-class borrows, capabilities & platform check
created_at: 2026-12-02T23:23:48Z
updated_at: 2026-12-03T22:08:02Z
created_by: architect
tags: phase-3, compiler, typecheck, borrowcheck, capabilities
---

## Goal
Implement the static verifier (`al-check`) for complete programs: every rule of `DESIGN.md` §4.7, the static parts of §4.8, and §5.1–5.5. It type-checks and elaborates the IR, checks ownership and second-class borrows, and enforces capabilities against the platform manifest. Its diagnostics must let an agent fix a program in one step.

## Dependencies
- tk-dd0085 (cell and hook contracts), tk-272af7 (returns and loop control); integrate the structural pass.
- tk-2dc597 (platform import checking) and tk-acc2b3 (capability checking); integrate their existing pass rather than duplicating requirement 4.
- ``tk-032412`` (`[P2]` `al-ir`)
- ``tk-6e139b`` (`[P1]` platform manifest `runtime/platform/base.alplatform.json`)
- ``tk-1f0411`` (`[P1]` conformance corpus)

## Owned Files
- `compiler/crates/al-check/src/{lib.rs,types.rs,consts.rs,own.rs,borrow.rs,caps.rs,platform.rs}`
- `compiler/crates/al-check/tests/{static_checks.rs,conformance.rs}`

## Detailed Requirements
1. **Types and elaboration (`types.rs`, `consts.rs`):**
   - Fill in the type of every expression. Literal typing by suffix, then by expected type, then default (`i64` / `f64`); `None` and `arena_new()` need an expected type (`E_TYPE_ANNOTATION_NEEDED`). The two bounds of a `for` range type each other. The element of a repeat literal `[e; N]` must be `Copy`.
   - Operators, comparisons, and compound assignment per §4.7; no implicit conversions (`E_TYPE_MISMATCH` with expected and found types, and a `cast<T>(…)` fix when one applies). Cast validity per the table in §4.8 (`E_CAST_INVALID`).
   - Built-ins of §4.7 with their special typing; built-in names cannot be redefined (`E_RESERVED_NAME`).
   - Struct literals: `E_MISSING_FIELD`, `E_UNKNOWN_FIELD`, `E_DUPLICATE_FIELD`. Enum values `Name::Variant` (`E_UNKNOWN_VARIANT`).
   - Statements: `let` rules, mutability (`E_MUTATE_IN`, the single code for every write through something immutable), no shadowing (`E_SHADOW`: a name cannot be bound while another binding of it is in scope; disjoint sibling scopes may reuse it), `break` / `continue` only in loops, both `for` forms, `match` exhaustiveness and duplicate arms (`E_MATCH_NOT_EXHAUSTIVE` listing the missing variants, `E_MATCH_DUPLICATE_ARM`), return-path completeness (`E_MISSING_RETURN`).
   - Constant folding sufficient for `E_LITERAL_RANGE` (including `-128i8`), `E_DIV_ZERO_CONST`, and `E_INDEX_OOB_CONST`.
   - Cell rules: exactly one `cell` (`E_CELL_COUNT`); hook signatures (`E_HOOK_SIG` with the expected signature); entries; invariants are `bool` expressions with `state` predefined and read-only.
   - `str` only as a literal passed to an `in str` parameter. `Name#hash`, `..old`, and `migrate(…)` are rejected outside `migrate` bodies (`E_MIGRATE_ONLY_SYNTAX`). Their typing rules live here, behind a *migrate context* (the old program, the `old` binding, and a callback that answers "is there a conversion from old type A to new type B?"), which ``tk-2192cf`` supplies; without a context the forms are errors. Frame size limit (`E_FRAME_TOO_LARGE`).
2. **Ownership (`own.rs`):** `Copy` versus `Owned` classification; `move` required for owned places used as values (`E_MOVE_REQUIRED`, with fix); `E_USE_AFTER_MOVE`, `E_PARTIAL_MOVE`, `E_CONDITIONAL_MOVE`, `E_MOVE_IN_LOOP`. Record in the IR which bindings are destroyed at each scope exit and before each `return`, and that assignment to an owned place destroys the old value, so the code generator does not recompute it.
3. **Borrows (`borrow.rs`):**
   - Call-site markers must match parameter modes (`E_ARG_MODE_MISMATCH`, with the fix that inserts or removes `in` / `inout`).
   - `inout` needs a mutable place; no write or `inout` borrow through `in` parameters, immutable bindings, by-value parameters, `old`, or `state` in invariants and `eval` units (`E_MUTATE_IN`). The scope hook of requirement 6 must let a caller bind `state` as `inout` (for `exec` units).
   - Exclusivity per §5.3 on access paths, including arena-element and array-element projections and the built-in `swap` (`E_ALIAS_CONFLICT`, with both paths in `details`).
   - **Nested calls (§5.3 rule 2):** no argument expression of a call — at any nesting depth, including index expressions inside its `in` / `inout` places — may contain a call or built-in that takes an `inout` argument overlapping any `in` / `inout` argument path of the enclosing call. `f(inout s.ents[h], arena_free(inout s.ents, h))` must be rejected: accepting it lets the inner call free or reallocate what the outer call borrowed. The fix suggestion hoists the inner call into a `let`.
4. **Capabilities and platform (`caps.rs`, `platform.rs`):**
   - Load the platform manifest (the checked-in base manifest is embedded at compile time; a path may override it).
   - `extern` declarations must match a platform import exactly (`E_EXTERN_UNKNOWN` with the nearest names, `E_EXTERN_SIG_MISMATCH` with expected and found signature strings, `E_EXTERN_CAP_MISMATCH`). Unknown capability names anywhere are `E_CAP_UNKNOWN`.
   - `caps(callee) ⊆ caps(caller)` (`E_CAP_MISSING`, with the fix that adds the capability to the caller's clause); hooks and entries within the cell's ceiling (`E_CELL_CAP_EXCEEDED`); invariants pure (`E_IMPURE_INVARIANT`).
   - Warnings: `W_CAP_UNUSED`, `W_UNUSED_VARIABLE`, `W_UNUSED_PARAM`.
5. **Diagnostics:** code names are those of `DESIGN.md` (§4, §5, and the registry in §8.4); every violation is a `Diagnostic` with a stable code, exact span, machine-readable `details`, and `fixes` whenever the correction is unambiguous. All diagnostics of a program are reported, in source order; one error must not cascade into dozens of follow-up errors (poison types instead). `DIAG_CODES` documents every code with a minimal example.
6. **API:** `check_program(&mut ProgramIr, &Platform, &Options) -> Vec<Diagnostic>`, plus the building blocks later tickets need: checking a single function or expression in the context of an already checked program (``tk-2192cf`` for `migrate` bodies, ``tk-3398c4`` for units), with a hook to bring extra names into scope (`old`, `state`).
7. **Conformance harness (`tests/conformance.rs`):** run every file under `tests/conformance/syntax/` and `tests/conformance/check/` and compare codes and positions with the annotations. A parser defect found this way is fixed in `al-syntax` as a declared shared touch (note it in a ticket comment). Where a case and `DESIGN.md` disagree, fix the case and note it in a ticket comment; where `DESIGN.md` is ambiguous, escalate with a comment instead of choosing silently.

## Acceptance Criteria
- Pair move/borrow conflicts with a minimal accepted neighbor, including nested moves during argument evaluation (§5.3 A24), loop exits and branch joins. Verify forbidden writes in eval/invariant/migration contexts through helpers as well as direct assignments, and ensure the diagnostic points at the offending access.
- Positive tests: `counter.al`; a cell with `Arena<T>` / `Handle<T>` / `Option<T>` using every built-in; disjoint-field `inout` calls; `for` and `match` in all forms; externs matching the base platform; owned locals with `move` and `swap`.
- Negative tests assert the exact code, span start, and (where specified) fix for every code listed above.
- A program with five independent errors reports five diagnostics.
- The fixes are applicable: a test applies each suggested fix to its source and the error disappears.
- The conformance harness passes for all `syntax/` and `check/` cases (cases marked `UNSPECIFIED` are listed, not failed).
- `cargo test -p al-check` passes.

## Why this changed (design revision 2)
The language of revision 1 could not be checked as written: expressions were undefined, `Option` values could not be consumed, arena access returned a forbidden borrow, and `update_point` could never be legal (`DESIGN.md` §11 A1, A8, A9). `E_BORROW_ACROSS_UPDATE_POINT` no longer exists; quiescence is structural (§4.4). `extern` declarations are now checked against the platform manifest (A5), and diagnostics carry machine-applicable fixes (§8.4).

## Log
- 2026-12-02T23:23:48Z [architect] created
- 2026-12-03T01:47:05Z [design-review] updated
- 2026-12-03T01:47:05Z [design-review] note: Body rewritten for DESIGN.md revision 2 (see DESIGN.md section 11 for the amendments and reasons).
- 2026-12-03T05:26:12Z [design-review] updated
- 2026-12-03T05:26:12Z [design-review] note: Updated after the consistency audit of DESIGN.md (see DESIGN.md section 11, A23).
- 2026-12-03T05:30:23Z [design-review] updated
- 2026-12-03T05:30:23Z [design-review] note: Updated after the ticket-vs-design audit: dependencies, file ownership and cross-ticket interfaces made explicit (see DESIGN.md section 11, A23).
- 2026-12-03T16:20:26Z [codex] note: §5.3 A24: reject overlap of a borrowed argument with move anywhere in the same argument evaluation, including nested moves. Allow a completed scalar read before ownership transfer.
- 2026-12-03T16:35:49Z [codex] updated
- 2026-12-03T19:52:34Z [codex-plan] note: Acceptance (lang.source-frame and open corpus questions): test 64 KiB inclusive using params, locals AND temporaries; do not infer native frame safety from source checks. Record decisions for large-state init, projected aliasing, inout temporary, move-Copy/move-parameter/reinitialization and non-C extern rejection; promote each UNSPECIFIED pair to an exact oracle only after settling the rule.
- 2026-12-03T21:40:15Z [codex] note: Requirement 4 split into tk-2dc597 (platform/extern) and tk-acc2b3 (effects/ceilings). Shared touch: source-only capability locations and AST traversal if needed for exact diagnostics. The parent stays open for the full program verifier.
- 2026-12-03T21:43:09Z [codex] note: The previous UNSPECIFIED syntax/fail/invalid_ffi_abi.al is now check/fail/extern-non-c-abi.al: STRING is grammar-valid; a known import with the wrong calling convention fails platform checking with E_EXTERN_SIG_MISMATCH. The corpus index points at the new oracle.
- 2026-12-03T21:43:41Z [codex] updated
- 2026-12-03T22:08:02Z [codex] claimed (ttl=30m, pid=937061)
- 2026-12-03T22:08:02Z [codex] updated
- 2026-12-03T22:08:02Z [codex] release: Split two structural checks into tk-dd0085 and tk-272af7; parent remains open.
