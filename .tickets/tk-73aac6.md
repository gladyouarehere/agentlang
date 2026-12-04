---
id: tk-73aac6
type: task
status: done
priority: medium
title: Decide whether --snapshots N counts commits or available snapshots
created_at: 2026-12-04T07:03:15Z
updated_at: 2026-12-04T17:58:01Z
created_by: codex
tags: v0.1-audit, design-decision, pre-v0.2
depends_on:
---

## Requirement
DESIGN §7.6 specifies pre-commit snapshots of the last N commits. The tested host policy keeps the last N nonempty snapshots instead.

## Evidence at f4a3ccd
runtime/src/host.c:987–992 skips generations without a snapshot; runtime/tests/test_host.c:978–980 explicitly relies on the older snapshot for automatic recovery after a snapshot:none commit.

## Impact and priority
MEDIUM (pre-v0.2): The recovery target after an unsnapshotted commit depends on which contract is used. Neither interpretation should become canonical just because its test passes.

## Acceptance Criteria
- Decide deliberately: retain last N commits (current design) or last N available snapshots (current runtime); specify the no-snapshot gap in §7.6/§11 if changed.
- Assert both explicit rollback and on-fault restore with N=1 and a full commit followed by a snapshot:none commit.

## Owned Files
DESIGN.md §§7.5–7.6,11; runtime/src/host.c and runtime/tests/test_host.c

## Dependencies
None pending.

## Related history
Closed tk-9d3982, tk-395c9c.

## Log
- 2026-12-04T07:03:15Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
- 2026-12-04T17:43:44Z [claude] claimed (ttl=1h)
- 2026-12-04T17:50:44Z [claude] heartbeat (ttl=1h)
- 2026-12-04T17:58:01Z [claude] note: Decision: --snapshots N counts retained snapshots (the runtime policy), not the last N commits. N is a memory budget (A11); a commit that takes no snapshot (snapshot:none, on-fault restore, invalid parent state) adds no copy, so evicting an older snapshot saves nothing and removes the only state recovery point. Under the commit reading, an on-fault restore (itself a commit without a snapshot) would leave nothing for a repeated fault. Explicit snapshot rollback is unchanged: the default target is still chosen first and a target without a snapshot is E_ROLLBACK_UNAVAILABLE, no skip. On-fault restore takes the newest retained snapshot, which may be older than the parent. Specified in DESIGN.md 7.5/7.6, row A41 (A38-A40 were taken by parallel merges).
- 2026-12-04T17:58:01Z [claude] done: Implemented in 52344ca, merged to main at ecf9b95: DESIGN 7.5-7.6 + A41; test_host.c:test_snapshot_gap covers N=1, full commit then snapshot:none: default snapshot rollback unavailable, named rollback to gen 1, on-fault restore to gen 1 with the snapshot kept. make -C runtime test asan check-compilers pass; check_evidence has 2 unresolved refs from main, filed as tk-d7f85b. Rust: no changes.
