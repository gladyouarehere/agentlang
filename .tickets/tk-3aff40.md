---
id: tk-3aff40
type: bug
status: done
priority: medium
title: Host: the update point takes the request mutex on every pass; DESIGN.md §2 and §7.2 specify one predicted-not-taken atomic load
created_at: 2026-12-04T05:35:24Z
updated_at: 2026-12-04T06:10:46Z
created_by: claude
tags: runtime, v0.1, rpc, performance
depends_on:
---

## Problem
DESIGN.md §2 (principle 2: "*Patchability* costs one predicted-not-taken atomic check per update point") and §7.2 (hot path: `if (atomic_load_explicit(&host->pending, memory_order_acquire))`) specify the update point as one acquire load on the branch without work. In `runtime/src/rpc.c`, `al_rpc_run` calls `signalled()` and `claim()` on every pass; each locks and unlocks `s->mu`. The v0.1 audit (tk-b23522, row `host.update-point`) plans a code-inspection check for exactly this, and it fails against the current code.

## Goal
Make the pass without a pending request or stop perform one acquire load of an atomic pending word (set by the enqueue path and by stop/signal handling under the existing mutex), and take the mutex only when it is non-zero. Keep the request order, the early wake-up in `wait_until`, `E_CELL_BUSY` timeouts, shutdown and signal semantics unchanged.

## Dependencies
None.

## Owned Files
runtime/src/rpc.c (runtime/include/agentlang_rpc.h only if a declaration must change).

## Acceptance
- Code inspection: on the pass with nothing pending, the loop performs exactly one acquire load before dispatching the tick; record the line in this ticket's log for the audit row.
- `make -C runtime test asan check-compilers` passes, including the `test_rpc.c` cases `wake`, `update_point`, `schedules`, `busy`, `exits`, `signal_shutdown`, `parked_shutdown` and `default_timeout`.
- `bench/run.sh --quick` still reaches the reference results.

## Log
- 2026-12-04T05:35:24Z [claude] created
- 2026-12-04T05:53:07Z [claude] claimed (ttl=1h)
- 2026-12-04T06:10:46Z [claude] note: Audit row host.update-point: runtime/src/rpc.c:1078 (al_rpc_run) is the update point: one atomic_load_explicit(&s->pending, memory_order_acquire); the mutex is taken only when it is non-zero (claim loop). The pass with nothing pending runs al_host_should_exit (the loop condition, host->running in DESIGN.md §7.2), that one load, then the tick. publish_pending() republishes PENDING_REQUEST|PENDING_SIGNAL under mu wherever qhead or sig_stop changes (enqueue, timeout cancel, claim, signal, al_rpc_stop). wait_until keeps its mutex+condvar re-check (no lost wake-up) and skips the lock when the tick is already late.
- 2026-12-04T06:10:46Z [claude] done: Implemented in 391de6f (merged to main in 2def7b0). make -C runtime test asan check-compilers passes (incl. wake, update_point, schedules, busy, exits, signal_shutdown, parked_shutdown, default_timeout; test_rpc 30x repeated clean); bench/run.sh --quick all ok.
