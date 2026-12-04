---
id: tk-c97cfe
type: bug
status: done
priority: high
title: Materialize earlier by-value aggregate arguments before later ownership transfers
created_at: 2026-12-04T07:05:12Z
updated_at: 2026-12-04T17:25:12Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §§4.7,5.2,6: left-to-right argument evaluation obtains a value at its evaluation point; generated C must not retain an invalidated arena-backed lvalue.

## Evidence at f4a3ccd
compiler/crates/al-codegen-c/src/lower.rs:745–763,1017–1019 defers copying aggregate lvalues when later operands are considered nonmutating. :1189–1193 detects only inout calls, not later consuming calls. tests/conformance/check/pass/projected-copy-before-move.al:13 checks an inline scalar.

## Impact and priority
HIGH (pre-v0.2): A previously evaluated Copy aggregate can depend on backing storage whose ownership has since transferred. This invalidates defined-behavior guarantees for accepted code.

## Acceptance Criteria
- Capture the earlier by-value aggregate before ownership of its backing value transfers; retain the valid source ordering and normal borrow checks. Add an independent expected-value case alongside the scalar neighbor, including native sanitizer coverage.

## Owned Files
compiler/crates/al-codegen-c/src/lower.rs, al-codegen-c tests and tests/conformance/run

## Dependencies
None pending.

## Related history
Closed tk-b077e4, tk-ef54da.

## Log
- 2026-12-04T07:05:12Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
- 2026-12-04T17:13:36Z [claude] claimed (ttl=2h)
- 2026-12-04T17:25:12Z [claude] done: Implemented in 12ae7e2, merged to main in 67b4aa0. lower.rs mutates() now treats any move in a later operand like an inout call, so an earlier by-value aggregate is copied at its evaluation point. New run case owned_move_after_aggregate_read (parked with a signal before the fix) passes under gcc/clang -O0/-O2 and the sanitized corpus. make test-compiler and make test-e2e passed on the branch. On merged main the only failure is launcher::live_run_measured_dt_reaches_the_cell, which also fails on 5f25972 without this change (tk-d6f45c; tracked by tk-6a6f0b/tk-4ab4ed).
