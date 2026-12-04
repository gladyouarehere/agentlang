---
id: tk-d6f45c
type: bug
status: open
priority: medium
title: Use the nominal dt for the first scheduled step after manual or probation steps
created_at: 2026-12-04T07:00:38Z
updated_at: 2026-12-04T07:11:55Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §7.2/A36: first scheduled step is nominal in measured mode; manual and probation steps always use nominal dt.

## Evidence at f4a3ccd
runtime/src/host.c:1067–1074 records prev_step_start for all steps. :1513–1526 then treats a prior manual/probation step as proof a scheduled step already ran. test_host.c:1197–1221 starts scheduled.

## Impact and priority
MEDIUM (pre-v0.2): The same program receives a different first scheduled dt depending on prior debugging or patch activation.

## Acceptance Criteria
- With controlled time start paused, run a manual step or probation, wait a non-nominal interval then resume. The first scheduled dt is nominal in both cases; subsequent scheduled intervals are measured/clamped as specified.

## Owned Files
runtime/src/host.c, runtime/tests/test_host.c

## Dependencies
None pending.

## Related history
Closed tk-8b1cfe, tk-9d3982.

## Log
- 2026-12-04T07:00:38Z [codex] created
- 2026-12-04T07:11:55Z [codex] updated
