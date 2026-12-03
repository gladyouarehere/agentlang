---
id: tk-ef54da
type: task
status: done
priority: critical
title: [P3] al-check: types, ownership, second-class borrows, capabilities & platform check
created_at: 2026-12-02T23:23:48Z
updated_at: 2026-12-03T22:57:36Z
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
- 2026-12-03T22:16:37Z [claude] claimed (ttl=2h)
- 2026-12-03T22:22:27Z [claude] heartbeat (ttl=4h)
- 2026-12-03T22:44:47Z [claude] note: Decision (corpus alias-different-fields-below-arena-handles, alias-different-fields-below-array-indices): accepted. §5.3 rule 2 is applied literally: index projections compare equal, but a[i].left and a[j].right differ in a field step, so neither path is a prefix of the other and they do not overlap. This is memory safe even when i == j, because different fields of one element are disjoint. Both files move to check/pass with 'ok'.
- 2026-12-03T22:44:47Z [claude] note: Decision (corpus inout-of-temporary): E_MUTATE_IN @ 8:11, at the inout marker. §4.2 requires 'a mutable place' for inout and §5.3 rule 3 / §11 say E_MUTATE_IN covers every inout borrow of something not mutable; a temporary is not a mutable place. This reuses an existing code; no new code is needed.
- 2026-12-03T22:44:47Z [claude] note: Decision (corpus large-state-initializer-frame): accepted. §5.1 counts parameters, locals and temporaries. A value written directly into its destination (return value, let initializer, assignment right side, struct field, array element, Some payload, by-value/move argument) is constructed in place and is not a temporary, so 'return Large { data: [0; 65537] }' needs no frame bytes. Operands, conditions, in-arguments that are not places, cast operands and repeat elements do count. The file moves to check/pass with 'ok'. A local or parameter of that type still gives E_FRAME_TOO_LARGE.
- 2026-12-03T22:44:47Z [claude] note: Decision (corpus move-of-copy-place): E_TYPE_MISMATCH @ 5:12, at the move expression, with a fix that removes 'move '. §4.2 defines move only for Owned places, so applying it to a Copy type is an operand-type error. This reuses the existing code rather than adding a new one.
- 2026-12-03T22:44:47Z [claude] note: Decision (corpus mutating-owned-parameter): accepted. §5.3 rule 3 lists the immutable bindings exhaustively (in parameters, immutable let, by-value parameters, old, read-only state), and §4.7 says 'move parameters own their value'. A move parameter is therefore a mutable owned binding, so arena_alloc(inout a, 1) on it is valid. The file moves to check/pass with 'ok'.
- 2026-12-03T22:44:47Z [claude] note: Decision (corpus reinitialize-moved-out-local): E_USE_AFTER_MOVE @ 6:5, at the assigned place. There is no reinitialization. Assignment to an owned place destroys its old value (§4.7), and destruction is static with no drop flags (§5.2), so assigning to a moved-out binding would destroy a value it no longer owns. The diagnostic says this, and the fix is to bind the new value with a fresh let.
- 2026-12-03T22:44:47Z [claude] note: Decision (syntax/ UNSPECIFIED cases trailing_decimal_point, float_exponent_notation, float_separator): left open. These are lexer questions outside al-check; the conformance harness lists them and runs them without failing. syntax/ cases are run through the parser only, because the README says syntax/pass means 'parses', not 'type-checks'.
- 2026-12-03T22:44:47Z [claude] note: Decision: warnings W_UNUSED_VARIABLE and W_UNUSED_PARAM are not reported for names that start with '_'. This is the conventional opt-out and gives the warnings a documented fix.
- 2026-12-03T22:44:47Z [claude] note: Shared touch (al-syntax ast.rs/parser.rs): added Node.parts, a serde-skipped Option<Box<Vec<Span>>>, recorded by the parser. It holds parameter-name spans of fn/extern items, argument starts of calls (the in/inout marker when present), and struct-literal field names followed by the '..' span. Stmt and arm focus now also record the name bound by let, for and Some(x). Corpus diagnostics point at these tokens. The change affects source spans only; the AST JSON, formatting and hashes are unchanged.
- 2026-12-03T22:44:47Z [claude] note: Shared touch (al-ir layout.rs, lib.rs, tests/layout.rs): a duplicate declared struct field is now E_DUPLICATE_FIELD instead of E_DUPLICATE_DEF, as the corpus expects. E_DUPLICATE_FIELD is added to al-ir DIAG_CODES (it is already in the DESIGN §8.4 registry), and the al-ir layout test expectation is updated.
- 2026-12-03T22:44:47Z [claude] note: Shared touch (al-ir lib.rs, lower.rs): added ProgramIr.drops, a BTreeMap<String, DropPlan> with block_exits, jumps and assignments keyed by span start. It is derived by al-check, excluded from ir.json and hashes, and empty after lower/parse, so ir_hash and ir.json are unchanged.
- 2026-12-03T22:44:47Z [claude] note: Shared touch (tests/conformance): settled the 7 check/ UNSPECIFIED cases as recorded above. The four accepted files move from check/fail to check/pass with 'ok', the other three get exact expect lines, and README.md drops them from 'Open specification questions'.
- 2026-12-03T22:49:15Z [claude] note: Corpus defect found, outside this ticket's files: tests/conformance/run/c_long_identifiers.al does not type-check under DESIGN §4.7. 'let ..._left = 5;' has no expected type, so it is i64, and line 20 assigns the i64 expression to the i32 field s.value (E_TYPE_MISMATCH @ 20:15). The fix for the run-corpus owner is to annotate the lets as i32 or make value i64. al-check pins this as KNOWN_INVALID in tests/conformance.rs (runnable_programs_and_patch_bases_check_cleanly) and does not edit the file.
- 2026-12-03T22:55:42Z [claude] note: Decision (unit effects, DESIGN §5.5/§8.6): Scope gains `effects: Effects`, where `Effects::Pure(Purity::{Invariant,Migrate,Eval})` reports E_IMPURE_INVARIANT/E_IMPURE_MIGRATE/E_IMPURE_EVAL for each effectful call, and `Effects::Within(caps)` reports E_CAP_MISSING with the missing caps, as for an exec unit under the cell's ceiling. The default is Within([]), like a fn without a caps clause (§5.5 'default pure'), so effectful calls are E_CAP_MISSING. A call is an effect exactly when caps.rs says so, i.e. the callee (user fn or import) declares non-empty caps; caps.rs now builds that table in one shared helper. E_IMPURE_MIGRATE and E_IMPURE_EVAL are specified in §5.5 and are now registered in the al-check DIAG_CODES. If tk-2192cf also registers E_IMPURE_MIGRATE, the duplicate-registration test will flag it, and one of the two entries should go.
- 2026-12-03T22:55:42Z [claude] note: Decision (unit structure): check_body runs the structure pass's flow check through a shared structure::check_flow helper, which check_structure now uses as well. It reports E_BREAK_OUTSIDE_LOOP always, and E_MISSING_RETURN at the body's span when ret is Some.
- 2026-12-03T22:55:42Z [claude] note: Corpus fix (shared touch): tests/conformance/run/c_long_identifiers.al now annotates its two lets as i32 (§4.7: unannotated literals are i64), and the expected state 53 is unchanged. The known-defect pin is removed: every run/ program and patch base.al must check without errors.
- 2026-12-03T22:57:36Z [claude] done: Implemented in 6b8ed78. cargo test --workspace --locked: 79 passed, 0 failed (al-check 32 incl. the full syntax/ and check/ conformance harness, a check of every run/ program and patch base, and a ~9600-mutant no-panic sweep). Only the 3 lexer questions in syntax/ remain UNSPECIFIED and are listed. Build warnings: only the two pre-existing unused-dependency manifest warnings in al-cli and al-codegen-c.
