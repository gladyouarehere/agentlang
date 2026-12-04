---
id: tk-c7a30d
type: task
status: done
priority: high
title: Run the first live counter acceptance suite as soon as the CLI can patch
created_at: 2026-12-03T16:35:49Z
updated_at: 2026-12-04T01:15:40Z
created_by: codex
tags: testing, v0.1
depends_on:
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
- 2026-12-04T01:10:19Z [claude] claimed (ttl=2h)
- 2026-12-04T01:15:40Z [claude] note: Spec conflict, my reading: the ticket requires the suite under make asan, but tk-53b022 deliberately keeps ASan host profiles unadmitted, so every live suite exits 77 there (SKIP counter, E_TARGET_UNSUPPORTED). I did not weaken admission. The suite is discovered and run under make asan and skips with that explicit reason; under make test it runs fully (PASS). The gap is filed as tk-531214. Two decisions: (1) the rejected trapping migration runs on its own fresh host, so the main chain 41->43->45->51 stays exact; (2) a successful and a trapping migration patch with the same program have the same ir_hash. That is intended by DESIGN.md §7.8 (ir_hash names the program, not its migration).
- 2026-12-04T01:15:40Z [claude] done: Implemented in 375fb97 (merged to main); make test passes with PASS counter; under make asan the live suite skips because ASan host profiles are not admitted (follow-up tk-531214).
