---
id: tk-85eba6
type: improvement
status: done
priority: medium
title: Host: code-only patch submit-to-commit is 52 ms at 100 MiB (full snapshot clone)
created_at: 2026-12-04T03:10:31Z
updated_at: 2026-12-04T03:50:30Z
created_by: claude
tags: performance, runtime, snapshot
depends_on: tk-fe5ae0
---

## Measurement (tk-fe5ae0, bench/RESULTS.md)
Code-only patch, `snapshot: full`, `probation_ticks: 1`, real `agentlang-host`: submit-to-commit median 0.44 ms (1 KiB), 1.12 ms (1 MiB), **52.5 ms (100 MiB nominal, ~151 MB live)**; budget 5 ms excluding the C compiler. The time is the reflective clone of the state into a new domain (`al_reflect_clone`: 47 ms for 100 MiB in-process, page faults included). With `snapshot: none` and zero probation ticks the pause across the patch at 100 MiB is 0.26 ms, with `full` 58 ms (tick 16 ms). Migrating patches cost 47 ms at 100 MiB because every element is converted (inherent).

## Proposal (pick after measuring)
1. Clone arenas with `memcpy` of only `[0, high)` slots and generations instead of the whole capacity (the 100 MiB arena has 4 Mi slots for 3.28 M elements) and allocate the destination with the exact size.
2. Pre-fault / reuse the snapshot domain: keep the previous superseded snapshot's buffers when `--snapshots 1` and the layout is unchanged, overwriting instead of allocating fresh pages (page faults dominate large clones).
3. Longer term (needs a design amendment, DESIGN.md §11): copy-on-write snapshots via `mmap`/`MAP_PRIVATE` of the state domain, or an incremental snapshot taken across several update points.

## Acceptance
- Rollback after a failed probation still restores the exact pre-patch state (tests/e2e and runtime tests).
- `bench/run.sh` shows the 100 MiB code-only submit-to-commit and pause improved; update bench/RESULTS.md.

## Log
- 2026-12-04T03:10:31Z [claude] created
- 2026-12-04T03:38:44Z [codex-snapshot] claimed (ttl=1h)
- 2026-12-04T03:39:59Z [codex-snapshot] note: Choosing proposal 1 with one ABI constraint: DESIGN §7.8 specifies the growth schedule for capacity, and domain quotas account for it. Keep the reservation/cap in both clones, but copy only slots and generations below high. Fresh anonymous domain mappings are zero-filled on demand; the unused pages need not be read or faulted in. This preserves post-rollback growth and OOM behavior.
- 2026-12-04T03:50:30Z [codex-snapshot] done: Implemented in 8fe8f48fef. Full snapshots preserve capacity and handle history but copy only assigned slots. Runtime test/asan/check-compilers, rollback E2E and full benchmark passed. See bench/RESULTS.md for comparative timings and remaining 5 ms budget miss.
