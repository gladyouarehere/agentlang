---
id: tk-db3d4f
type: task
status: done
priority: high
title: Prove project-built code, live edits and durable restart equal single-file behavior
created_at: 2026-12-05T02:18:04Z
updated_at: 2026-12-05T03:08:32Z
created_by: codex
tags: v0.3, standalone
depends_on: tk-6e1188, tk-9a6034
---

## Owned Files
`tests/e2e/projects/` (new), top-level `Makefile` (new focused `test-projects` target). Read the work-queue example and independent fixtures; do not regenerate the oracle from the packer.

## Contract
Use the actual agentlang CLI and production host. `make test-projects` builds the prerequisites and runs the focused project scenario with the same environment/cleanup conventions as `tests/e2e/run.sh`; that runner must also pick it up normally. Keep the suite independent of offline `diff` and the managed service. Use explicit `apply --base`, not `--assume-current`.

## Acceptance Criteria
Build the real work queue both ways, check the pinned oracle hash, pack/source byte parity, observable entry results and default bundle output. Queue work and apply the documented representable edit from the multi-file workspace: same process, new behavior, queued values preserved. Include a layout-changing edit with explicit migration, inspect its state after checkpoint/restart, reject stale-base application without changing the head/state, and reject a malformed member with a usable authored span. Compare trap sites in the running cell with canonical source, not local file paths. Run in isolated temp directories; no leaked hosts, inputs modified or calls to remote endpoints.

## Verification
`make test-projects`; after building the sanitizer host, `AGENTLANG_HOST=runtime/build/asan/agentlang-host make test-projects`. Include the exact checked revisions and named scenario results in the closing note.

## Log
- 2026-12-05T02:18:04Z [codex] created
- 2026-12-05T02:56:36Z [claude-projects] claimed (ttl=2h)
- 2026-12-05T03:08:32Z [claude-projects] done: Integrated as fb21b83 on main (suite commit 589ff03; checked at 589ff03 and merged fb21b83). New tests/e2e/projects (run.sh + projects.py + migrate_capacity.al), picked up by tests/e2e/run.sh; Makefile test-projects. Scenarios PASS: oracle_hashes, artifact_parity (bundle_hash 5b92cf07...), entry_parity, live_edit (ir 72676cbf, same pid, gen 2), trap_site (canonical 34:21 vs member line 18), migration_restart (cap 4->8 --migrate, checkpoint+kill -9 restore), stale_base (head/state/journal unchanged), malformed_member (authored span, no packed text). make test-projects, AGENTLANG_HOST=runtime/build/asan/agentlang-host make test-projects, tests/e2e/run.sh 8/8 passed.
