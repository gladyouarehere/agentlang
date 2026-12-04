---
id: tk-7a1ff7
type: task
status: open
priority: high
title: Spec: settle the implementation readings found by the v0.1 audit
created_at: 2026-12-04T03:49:28Z
updated_at: 2026-12-04T03:49:28Z
created_by: claude
tags: spec, v0.1, design
depends_on:
---

## Goal
Settle the specification questions the v0.1 audit (tk-b23522) found where the implementation chose a reading that DESIGN.md does not state. Each needs a design decision (a DESIGN.md wording fix or a §11 amendment row if the meaning changes), then the corpus/test oracle is aligned with it. Do not change behavior silently.

## Dependencies
None.

## Owned Files
DESIGN.md (wording clarifications / §11 rows), tests/conformance/README.md and the six UNSPECIFIED fixtures it lists, AGENTS.md (verification command order only).

## Questions
1. Conformance UNSPECIFIED cases (tests/conformance/README.md "Open specification questions"): `run/arena_json_slot_count.al` and `run/handles_initial_slot_bound.al` (implementation: slots = high watermark, tk-22f831/tk-b077e4); `run/cast_float_integer_fractional_boundary.al` (255.75 / -0.75 → u8, range check before or after truncation); `syntax/fail/trailing_decimal_point.al` (implementation: `1.` is INT then Dot, parser error), `syntax/pass/float_exponent_notation.al` (implementation accepts E and signs), `syntax/pass/float_separator.al` (implementation allows `_` in every digit run). DESIGN.md §4.5 line "`_` separators allowed" is stated for integer literals only.
2. Shutdown of a *paused* cell: §8.2 says destroy runs "if the cell is running (skipped for a parked cell)"; §4.3 says "orderly shutdown ... never on a parked cell". runtime/tests/test_host.c test_lifecycle asserts destroy runs when paused. Confirm "running" means "not parked" and reword §8.2.
3. `eval`/`exec` against a different state type hash: runtime/src/unit.c returns `E_STATE_HASH_MISMATCH`, but the §8.2 eval/exec error list does not name it.
4. `TRAP_SIGNAL` and `TRAP_UNKNOWN` are emitted (runtime/include/agentlang_rt.h, al-cli/src/runtime_codes.rs) but DESIGN.md §7.1 only defines `AL_TRAP_SIGNAL_BASE + signo`; register or rename them.
5. tests/conformance/README.md points at tests that do not exist: `al-cli/tests/apply.rs` (E_APPLY_* is in tests/e2e/apply/run.sh), `al-cli/tests/repl.rs` for E_CALL_ARG (it is in tests/e2e/repl/arguments.sh), an al-syntax byte-input lexer test. Fix the pointers.
6. AGENTS.md lists `cargo test --workspace` as a verification command, but on a clean checkout 7 live tests in al-cli/tests/cli.rs fail with `E_HOST_NOT_FOUND` until `make -C runtime` has run (and cargo stops at the first failing test binary). Document the order (`make -C runtime` first, or use `make test-compiler`).

## Acceptance
- Each question has a recorded decision in this ticket's log and DESIGN.md/README text that states it; the UNSPECIFIED fixtures become exact oracles (or stay listed with the reason).
- `make test` passes.

## Log
- 2026-12-04T03:49:28Z [claude] created
