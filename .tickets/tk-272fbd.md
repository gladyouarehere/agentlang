---
id: tk-272fbd
type: task
status: done
priority: high
title: Prove a source-only fixed-array migration under two distinct UIDs
created_at: 2026-12-05T03:50:53Z
updated_at: 2026-12-05T04:49:16Z
created_by: codex
tags: v0.4, managed
depends_on: tk-3d5f50, tk-28a925
---

## Owned Files
`tests/e2e/managed/array_extents.py` (new), `tests/e2e/managed/qualify.py` (one scenario registration and report), `tests/e2e/managed/README.md`. Reuse the launcher, private workspaces and FIFO fixtures. Do not change the wire, supervisor authorization or runtime ABI.

## Contract
DESIGN.md §§8.5.1, 10.3. Through actual operator/agent OS identities, bootstrap the frozen old program, adopt the four-slot v0.4 spelling, and have the agent derive an ordinary patch from one saved `source` reply for the 4→8 migration. Only patch text and the saved commit/hash pair cross the boundary. All other policy stays in force.

## Acceptance Criteria
Use a nonempty wrapped queue with distinct values and verify exact state/order and reflected length across approval/policy, activation, disconnect and durable reopen. Reuse the pre-existing operator-only grant proof; this array change itself needs no new capability. Exercise stale commit/hash and a failed migration without state/grant change; do not renew an old edit with a fresh commit ID. A local `.alproj` or path never becomes an operator-side read. Log actual distinct UIDs, selected host and named outcomes; no mocked FD, single-UID fallback or fake approval.

## Verification
`make test-managed` and `AGENTLANG_HOST=runtime/build/asan/agentlang-host make test-managed` with two real mapped UIDs and both qualified host binaries. Report the new scenario by name, include refusal and success postconditions, fail closed if the namespace or profile is unavailable.

## Log
- 2026-12-05T03:50:53Z [codex] created
- 2026-12-05T04:39:26Z [claude] claimed (ttl=2h)
- 2026-12-05T04:49:16Z [claude] done: Integrated in 00d61bc (scenario commit 6eef6fe): tests/e2e/managed/array_extents.py, registered in qualify.py (report lists 'scenarios'), README entry. make test-managed: ok, 257 checks, scenarios boundary/limits/recovery/projects/array_extents. AGENTLANG_HOST=runtime/build/asan/agentlang-host make test-managed: ok, 257 checks. Real distinct UIDs (operator 1000 / agent 100000 in the namespace map), host /proc exe checked. Pre-existing flake in recovery.checkpoint_lag (3 of 5 baseline runs on 5e5662b) filed as tk-880976.
