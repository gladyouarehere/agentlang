---
id: tk-6a6f0b
type: bug
status: in_progress
priority: high
title: Update the measured-dt launcher test for the nominal first scheduled step
created_at: 2026-12-04T17:22:16Z
updated_at: 2026-12-04T17:23:33Z
created_by: claude
model: claude-opus-5-5
claimed_by: claude
claimed_host: host-8e5fd4159b34
claim_token: ecd28e74
claimed_at: 2026-12-04T17:23:33Z
lease_until: 2026-12-04T18:23:33Z
tags: regression, tests, cli
depends_on:
---

## Problem
After tk-d6f45c (8a8b56d, merged via c1fdf7c), `make test-compiler` fails on main:

    launcher::live_run_measured_dt_reaches_the_cell ... FAILED
    compiler/crates/al-cli/tests/cli_modules/launcher.rs:75: expected clamped measured dt (0.1 s), got 0.01 s

The test does a manual tick, sleeps 125 ms, resumes and expects the first scheduled step after resume to clamp a measured interval to 10 x nominal (0.1 s). Per DESIGN §7.2 as implemented by tk-d6f45c, the first scheduled invocation uses the nominal dt (0.01 s) and manual steps do not consume it, so the test asserts the old behavior.

## Acceptance Criteria
- Rewrite the test to match §7.2: the first scheduled step after manual ticks gets the nominal dt; a later scheduled step after a long pause clamps to 10 x nominal.
- `make test-compiler` passes on main.

## Owned Files
compiler/crates/al-cli/tests/cli_modules/launcher.rs, tests/conformance/live_flags/launch_flags.al if needed

## Dependencies
None.

## Log
- 2026-12-04T17:22:16Z [claude] created
- 2026-12-04T17:23:33Z [claude] claimed (ttl=1h)
