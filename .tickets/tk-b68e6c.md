---
id: tk-b68e6c
type: bug
status: done
priority: high
title: Apply the loop ownership rule to a while condition
created_at: 2026-12-04T07:05:12Z
updated_at: 2026-12-04T07:49:35Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §§4.7,5.2: an outer owned binding cannot be moved by an expression that repeats in a loop; report E_MOVE_IN_LOOP.

## Evidence at f4a3ccd
compiler/crates/al-check/src/body.rs:447–448 checks the condition before setting loop_depth; :1198–1208 records the move as ordinary. al-codegen-c/src/lower.rs:389 reevaluates that condition every iteration. al-check/tests/static_checks.rs:161 checks the body only.

## Impact and priority
HIGH (pre-v0.2): The verifier can accept repeat consumption of a value. A green check cannot establish single ownership for the generated loop.

## Acceptance Criteria
- Verifier must reject an outer-owner-consuming while predicate at its move site as E_MOVE_IN_LOOP; a borrowing predicate remains valid. Cover both program and verified standalone-unit paths without running unverified code.

## Owned Files
compiler/crates/al-check/src/body.rs, al-check tests, tests/conformance/check

## Dependencies
None pending.

## Related history
Closed tk-ef54da, tk-0048b7.

## Log
- 2026-12-04T07:05:12Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
- 2026-12-04T07:46:46Z [codex-467721] claimed (ttl=45m, pid=467721)
- 2026-12-04T07:48:33Z [codex-467721] note: The checker now enters the existing loop ownership scope before verifying the while predicate. Range bounds and handles initializers remain outside that scope because they run once. static_checks covers both check_program and check_exec: the consuming predicate must report exactly E_MOVE_IN_LOOP at move a, and the borrowing predicate must verify. No unverified cell code was executed. Targeted static_checks and unit_checks: 24 tests passed.
- 2026-12-04T07:49:35Z [codex-467721] done: Implemented in 2cd6abd940, pushed on agent/tk-b68e6c-467721. Targeted static_checks and unit_checks: 24 passed. Repository make test-compiler passed.
