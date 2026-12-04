---
id: tk-ddb0e8
type: task
status: open
priority: medium
title: Check state and history after a rollback trial invariant failure
created_at: 2026-12-04T07:06:17Z
updated_at: 2026-12-04T07:11:56Z
created_by: codex
tags: v0.1-audit, test-gap, non-blocking
depends_on:
---

## Requirement
DESIGN §§7.3,7.6: a failed rollback probation restores the previous active state, preserves the rollback target and records the failed generation.

## Evidence at f4a3ccd
tests/verification/coverage.md:290 explicitly documents that rollback trial trap and timeout, but not invariant failure, are exercised in runtime/tests/test_host.c:test_rollback_trials.

## Impact and priority
MEDIUM (non-blocking): Passing trap/time-limit tests cannot exclude a broken invariant-specific rollback branch. No such defect is asserted.

## Acceptance Criteria
- Have a rollback trial step return normally but violate the candidate invariant; assert E_INVARIANT_VIOLATION, fault and recorded failed attempt, state/tick/grants/gen unchanged, target retained and usable on a successful retry.

## Owned Files
runtime/tests/test_host.c, tests/verification/coverage.md

## Dependencies
None pending.

## Related history
Closed tk-395c9c, tk-b23522.

## Log
- 2026-12-04T07:06:17Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
