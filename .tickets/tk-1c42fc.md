---
id: tk-1c42fc
type: task
status: done
priority: high
title: Tests: model replay rows, sidecar store_dir, root-runner foreign-uid probe and update-point thread (v0.1 audit, round 2)
created_at: 2026-12-04T05:35:24Z
updated_at: 2026-12-04T06:04:34Z
created_by: claude
tags: testing, v0.1, rpc
depends_on:
---

## Goal
Close the control-socket gaps left after the second v0.1 audit pass (tk-b23522, `tests/verification/coverage.md` "Audit evidence").

## Dependencies
None (the RPC server is implemented).

## Owned Files
runtime/tests/test_rpc.c, new fixtures under runtime/tests/fixtures/ (one file per fixture).

## Gaps (case key → missing variant)
- model.queue (§§7.3, 7.5–7.6, 8.2; `tests/model/README.md` "Replay inputs"): replay the rows with the model's writers. A is the migrating writer (commits `{count:42, step:2}`), B the code-only one.
  - `[A!, R, B]`: A migrates, then its probation tick writes 999 and traps → `E_PROBATION_TRAP`, generation 2 rolled back; R sees the original `{count:41}`; B commits generation 3. This needs a migrating fixture whose step writes 999 and traps. Today `schedule_failure(dir, false)`, labelled `[A!, R, B]`, uses the code-only `rpc_counter_p999` followed by the code-only `cell_counter_v2`: relabel it.
  - `[B!, R, A]`: code-only B writes 999 and traps (restored from the full snapshot); R sees `{count:41}`; migrating A commits generation 3 with `{count:42, step:2}`.
  - `Am! → B → R` in the model's order: R after B sees `{count:43}` (today R is queued before B and reads 41).
- WIRE-1 (§8.1): with `--store DIR` the sidecar's `store_dir` is the absolute store directory (only `null` without a store is asserted, `test_end_to_end`).
- WIRE-1 (§8.1): implement the root-runner branch of the foreign-uid probe in `test_units` (today it prints `SKIP foreign-uid connection test: not implemented for root runners`): as root, fork clients that drop to an unused uid/gid and connect → each foreign connection is refused at its accept (two in a row, so the check is per accept, not at startup), while a same-uid client still works. It stays a SKIP for unprivileged runners; keep the log line explicit.
- host.update-point (§§4.4, 7.2): a request is serviced on the cell thread, between two steps: record the thread that services a request (for example, a method registered through the host extension interface that stores `pthread_self()`) and the thread that runs `step`, and assert they are the same and that no step runs while the request executes. The one-acquire-load property of the same row is owned by the update-point bug ticket filed with this one.

## Acceptance
- Each item is a named case selectable with `AL_TEST_RPC_ONLY`.
- `make -C runtime test asan check-compilers` passes.
- Comment the new test names on tk-b23522 so the audit table (`tests/verification/coverage.md`, "Audit evidence") can point to them.

## Log
- 2026-12-04T05:35:24Z [claude] created
- 2026-12-04T05:53:50Z [codex-rpc-rows] claimed (ttl=45m, pid=4030531)
- 2026-12-04T06:04:34Z [codex-rpc-rows] done: Implemented in 1bc83bdf77, integrated into main. Runtime test, asan, and check-compilers (gcc and clang) passed. The foreign_uid case also passed in an isolated root container without skipping.
