---
id: tk-4ab4ed
type: bug
status: done
priority: high
title: Update live_run_measured_dt_reaches_the_cell for nominal first scheduled dt (tk-d6f45c)
created_at: 2026-12-04T17:22:23Z
updated_at: 2026-12-04T17:32:03Z
created_by: claude
model: claude-opus-5-5
tags: regression, tests, scheduler
depends_on:
---

## Problem
Since 8a8b56d (tk-d6f45c, DESIGN §7.2/A36: the first scheduled step is nominal even after a manual or probation step), `make test-compiler` fails on main:

    launcher::live_run_measured_dt_reaches_the_cell ... FAILED
    compiler/crates/al-cli/tests/cli_modules/launcher.rs:75: expected clamped measured dt (0.1 s), got 0.01 s

The test does tick (manual) -> sleep 125 ms -> resume and expects the first resumed step to see the clamped measured dt (0.1 s). Under the new rule that step is nominal (0.01 s), so the test encodes the old behaviour.

## Acceptance Criteria
- Rewrite the test so it still proves that measured dt reaches the cell: the first scheduled step after resume gets the nominal dt, and a later scheduled interval longer than 100 ms (for example a pause/resume or a slow step, if the spec admits it) is clamped to 0.1 s. Do not weaken the runtime rule.
- `make test-compiler` passes.

## Owned Files
compiler/crates/al-cli/tests/cli_modules/launcher.rs (and fixtures/launch_flags.al if needed)

## Dependencies
None pending.

## Log
- 2026-12-04T17:22:23Z [claude] created
- 2026-12-04T17:23:33Z [claude] claimed (ttl=1h)
- 2026-12-04T17:32:03Z [claude] done: Implemented in 3d33ff1 (merged to main as 41b70b5): first scheduled step after a manual tick asserts nominal 0.01 s; a 125 ms pause/resume then asserts the clamped 0.1 s via a new max_dt fixture field. make test-compiler passes; test not skipped, 5/5 stable runs.
