---
id: tk-81f0bd
type: task
status: done
priority: high
title: Ship the live counter example and exercise its published patches
created_at: 2026-12-04T01:33:54Z
updated_at: 2026-12-04T01:37:04Z
created_by: codex
tags: examples, e2e
depends_on: tk-c7a30d
---

## Goal
Deliver the independent counter demo from tk-a42307 while its store dependency is in progress. Reuse the proven counter fixtures rather than maintaining two copies. Parent retains the remaining proofs, live_sim and quickstart.

## Dependencies
tk-c7a30d (live counter runner; done).

## Owned Files
examples/counter/{counter.al,patch_code_only.al,patch_v2_migrate.al,README.md}; tests using the promoted fixtures.

## Acceptance Criteria
Document how to run a paused counter, capture live hashes from inspect, instantiate both templates and apply them without restarting. Drive the shipped examples through the real counter E2E suite. Preserve coverage for rollback, migrated state and stale bases.

## Log
- 2026-12-04T01:33:54Z [codex] created
- 2026-12-04T01:33:54Z [codex] claimed (ttl=45m, pid=1624814)
- 2026-12-04T01:37:04Z [codex] done: Implemented in 2442c388b0, integrated into main. All seven live counter cases and the README commands passed; migration preserved count 43 and the next tick reached 45.
