---
id: tk-c32d7d
type: bug
status: done
priority: medium
title: Fold known integer conversions for mandatory division/index diagnostics
created_at: 2026-12-04T07:05:12Z
updated_at: 2026-12-04T17:27:15Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §4.8: constant zero divisors and constant out-of-range indices are compile-time errors.

## Evidence at f4a3ccd
compiler/crates/al-check/src/consts.rs:36–78 handles integer literals and unary/binary operators but not cast or truncate. body.rs:998,1304–1310 uses it for both mandatory diagnostics; static_checks.rs:151–152 tests only bare constants.

## Impact and priority
MEDIUM (pre-v0.2): An otherwise constant mistake passes checking and becomes a runtime trap.

## Acceptance Criteria
- Test a nontrapping conversion of constant zero and a constant out-of-bounds index through cast and truncate. Require E_DIV_ZERO_CONST or E_INDEX_OOB_CONST respectively. Dynamic operands still get runtime checks.

## Owned Files
compiler/crates/al-check/src/consts.rs and body.rs, al-check/tests/static_checks.rs

## Dependencies
None pending.

## Related history
Closed tk-ef54da, tk-0048b7.

## Log
- 2026-12-04T07:05:12Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
- 2026-12-04T07:18:43Z [codex] note: Additional f4a3ccd audit evidence: Direct CLI probe: x / cast<i64>(0u8) in a complete program passed check (exit 0); no E_DIV_ZERO_CONST.
- 2026-12-04T17:22:02Z [codex] claimed (ttl=45m, pid=2108790)
- 2026-12-04T17:27:15Z [codex] done: Implemented in 9e69b97db1 on main. Static, conformance, unit and patch tests pass; dynamic converted divisors and indices still trap in the runtime.
