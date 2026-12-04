---
id: tk-b68e6c
type: bug
status: open
priority: high
title: Apply the loop ownership rule to a while condition
created_at: 2026-12-04T07:05:12Z
updated_at: 2026-12-04T07:11:56Z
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
