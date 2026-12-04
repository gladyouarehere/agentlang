---
id: tk-3aff40
type: bug
status: open
priority: medium
title: Host: the update point takes the request mutex on every pass; DESIGN.md §2 and §7.2 specify one predicted-not-taken atomic load
created_at: 2026-12-04T05:35:24Z
updated_at: 2026-12-04T05:35:24Z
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
