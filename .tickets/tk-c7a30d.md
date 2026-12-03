---
id: tk-c7a30d
type: task
status: open
priority: high
title: Run the first live counter acceptance suite as soon as the CLI can patch
created_at: 2026-12-03T16:35:49Z
updated_at: 2026-12-03T16:35:49Z
created_by: codex
tags: testing, v0.1
---

## Goal
Prove the smallest end-to-end loop at P6, before REPL, store and arena demos. Use a paused host, explicit ticks, distinct temporary paths, full snapshots and the real CLI/build pipeline.

## Dependencies
- tk-be4cdb (CLI, real host and discovering E2E runner).

## Owned Files
tests/e2e/counter/run.sh and tests/e2e/counter/fixtures/**. Later proof and demo tickets reuse this suite.

## Acceptance Criteria
- Begin at 41 with step +1. Check one ordinary tick in an independent baseline run. On a fresh host apply +2 with zero probation ticks, assert same PID, new active hash, still 41, then tick once to get 43.
- From 43 submit a full-snapshot patch whose first probation tick writes 999 and traps. Check the exact error, rolled_back flag, history and original active hash. Read 43, tick once with the recovered +2 code and expect 45.
- Add multiplier=3 by migration, preserve the counter value, and make the new entry add 2×3. With zero probation ticks the first explicit tick yields 51. Separately reject a trapping migration and show the old layout and behavior are still usable.
- Run the discovered suite under make test and make asan. Compare machine-readable values and guarantee cleanup on failure. P8 references the named results for these cases and supplies only additional interactions.

## Log
- 2026-12-03T16:35:49Z [codex] created
