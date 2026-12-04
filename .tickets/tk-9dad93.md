---
id: tk-9dad93
type: task
status: done
priority: high
title: Tests: host timing, parking, reclaim, history and unit-deadline gaps (v0.1 audit, round 2)
created_at: 2026-12-04T05:35:24Z
updated_at: 2026-12-04T06:15:16Z
created_by: claude
tags: testing, v0.1, host
depends_on:
---

## Goal
Close the host-level gaps left after the second v0.1 audit pass (tk-b23522, `tests/verification/coverage.md` "Audit evidence"). Each item is a DESIGN.md requirement that `runtime/tests/test_host.c` or `runtime/tests/test_unit.c` exercises only partly. Add regressions; if one exposes a host defect, file it separately.

## Dependencies
None (host and units are implemented).

## Owned Files
runtime/tests/test_host.c, runtime/tests/test_unit.c, new fixtures under runtime/tests/fixtures/ (one file per fixture).

## Gaps (case key → missing variant)
- host.dt (§§7.2, 8.3): in the default `--dt nominal` mode, sleep (e.g. 40 ms) *between* two steps and assert that the second step still receives 0.016. `test_dt` sleeps only before the first step and then runs two back-to-back ticks, so nominal and measured would pass alike.
- host.tick-control (§§7.2, 7.5, 8.2): (a) `tick {count:3}` where the *second* step exceeds `--step-deadline-ms` → `E_STEP_TIMEOUT` with `details.fault`, parked, no third step, the tick counter counts only the first step (today only a trap in the second step is tested, `test_tick_control`). (b) Step timing: run three steps of known, distinct durations (e.g. a fixture that sleeps 5/15/30 ms) and assert `timing` last, average and max against them within a stated tolerance (today only `last>0 && avg>0 && max>=last`).
- host.park (§7.5): after parking by `TRAP_DEADLINE` and by `TRAP_INTERRUPT` (`test_tick_config`), the state keeps what the step wrote before it spun (use a step that writes, then spins) and later `tick`s do not call `step` (step counter and tick unchanged).
- memory.trap-reclaim (§7.7; A23): (a) a rejected migration and a failed probation leave no candidate domain: domain count and per-domain bytes return to their values before the request (assert the per-domain entries, not `memory.total_bytes`, which `host.c` derives from them); (b) evicting a retained snapshot releases that snapshot domain's bytes; (c) nothing is reclaimed on a successful tick: an unreferenced block in the live domain survives a successful tick and is discarded only by a trap.
- swap.terminal-participant (§7.8; A29): a known pre-append store failure (`AL_HOST_STORE_VETO`, see `test_extension`) leaves code, state, tick, status and grants exactly as before (`expect_untouched`); proposed new grants are not published.
- history.retention (§7.6): entries of the host `history` reply carry a `timestamp` that is present, within the test's wall-clock window and non-decreasing with `seq`.
- history.rollback-snapshot (§7.6; A11, A29): (a) a snapshot rollback does not reduce grants, in a setup that tells them apart: commit a patch to a program that imports `clock` with `grant:["clock"]`, then snapshot-roll back to a program without `clock` → `clock` stays granted (today both sides declare `clock`). (b) An unnamed `rollback {"mode":"snapshot"}` whose newest ring entry has the active `ir_hash` (P→P repair history) skips that entry and selects the newest generation with a different `ir_hash` and a retained snapshot, or returns `E_ROLLBACK_UNAVAILABLE` if that generation has none (today only code mode is tested for the same-hash skip, `test_rollback_trials`).
- Forced signals (§7.4, §8.4): after the forced step timeout of `test_tier2` (`E_STEP_TIMEOUT`, `fault.forced`), `inspect` reports `tainted:true` and a non-null `restart_advice`; a forced *probation* timeout returns `E_PROBATION_TIMEOUT` with `details.fault.forced`; for the tier-2 null-dereference fault `fault.trap` is `"TRAP_SIGNAL"` (DESIGN.md §8.4; today only `kind:"signal"` is asserted).
- Cell stack at startup (§§6, 7.4): `al_host_run_cell_thread` with a known but undersized stack (below 2F+H) makes `al_host_create` fail with `E_INIT_FAILED` before any cell code runs (today only the initial thread with unknown bounds is tested, `test_host.c` main).
- UNIT-eval (§§7.4, 8.2, 8.6): (a) the default unit deadline, asserted behaviourally: an endless eval and an endless exec stop with `E_EVAL_TIMEOUT`/`E_EXEC_TIMEOUT` after 200 ms <= elapsed < 2 s; (b) a `deadline_ms` override changes the outcome: `deadline_ms: 25` stops the same units well before the default (e.g. elapsed < 150 ms), for eval and for exec (`runtime/tests/test_unit.c`; today the override and the default both time out, so nothing tells them apart).

## Acceptance
- Each item has a named assertion in runtime/tests/test_host.c or runtime/tests/test_unit.c, or a justified note in this ticket's log if DESIGN.md makes it untestable.
- `make -C runtime test asan check-compilers` passes.
- Comment the new test names on tk-b23522 so the audit table (`tests/verification/coverage.md`, "Audit evidence") can point to them.

## Log
- 2026-12-04T05:35:24Z [claude] created
- 2026-12-04T05:58:38Z [claude] claimed (ttl=2h)
- 2026-12-04T05:59:56Z [claude] note: Split into three parallel pieces on branches agent/9dad93-unit (UNIT-eval), agent/9dad93-timing (dt, tick-control, park, forced signals, stack startup), agent/9dad93-state (trap-reclaim, terminal participant, history retention, rollback-snapshot); integrated on agent/host-gaps-9dad93.
- 2026-12-04T06:04:51Z [claude] heartbeat (ttl=2h)
- 2026-12-04T06:06:18Z [claude] note: Readings (agent/9dad93-state): (1) §7.6/§8.2 give no unit for the history timestamp; the host writes Unix milliseconds (runtime/src/host.c:125-130) and test_hx_history_timestamps pins that. (2) §7.6 states the unnamed-rollback target rule under mode: code, but its E_ROLLBACK_UNAVAILABLE clause mentions a snapshot no longer retained, so I read it as applying to snapshot mode too: the target is the newest superseded generation with a different ir_hash; if that generation has no retained snapshot -> E_ROLLBACK_UNAVAILABLE, with no further search (host.c default_target). test_hx_snapshot_rollback_targets asserts this. (3) Destroyed candidate/evicted snapshot domains are not observable via inspect; the reclaim tests assert that no extra or stale domain entry appears and the remaining entries are unchanged, and ASan's leak check covers the actual freeing.
- 2026-12-04T06:15:16Z [claude] note: Notes: reading (2) is now settled by the merged DESIGN.md §7.6 (tk-8b1cfe: choose the target first, do not skip). Timestamp unit filed as tk-69f0da. The timing fixtures share one template header runtime/tests/fixtures/cell_tm_counter.h (three 4-line .c fixtures include it) because cell_fixture.h is not owned. No host defects found.
- 2026-12-04T06:15:16Z [claude] done: Implemented in e43b920 (9c43b9c, b845ae8, 9b0a257); make -C runtime test asan check-compilers passes; test names listed on tk-b23522
