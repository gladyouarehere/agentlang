---
id: tk-6edbfe
type: bug
status: done
priority: medium
title: Preserve E_OOM when the host cannot allocate a replay migration candidate
created_at: 2026-12-04T07:03:15Z
updated_at: 2026-12-04T17:35:08Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §§7.7–7.8: host allocation failure during restore is E_OOM, not a bad checkpoint or broken artifact lineage.

## Evidence at f4a3ccd
runtime/src/host.c:1272–1276 returns E_OOM before calling migrate; runtime/src/store.c:1667–1670 converts this to E_CHECKPOINT_LINEAGE_BROKEN, although :1720–1726 propagates decode E_OOM. test_alstate.c:1101–1144 injects failures only in decoder allocations.

## Impact and priority
MEDIUM (pre-v0.2): A quota-limited but healthy store is reported as having a broken chain.

## Acceptance Criteria
- Restore with a quota that fits the anchor but not the next migration root: top-level E_OOM, no journal/state changes. Retry with sufficient quota succeeds. Actual lineage errors retain their code.

## Owned Files
runtime/src/store.c, runtime/tests/test_store.c

## Dependencies
None pending.

## Related history
Closed tk-02f360, tk-9abf8f.

## Log
- 2026-12-04T07:03:15Z [codex] created
- 2026-12-04T07:11:55Z [codex] updated
- 2026-12-04T17:29:17Z [codex] claimed (ttl=45m, pid=2284678)
- 2026-12-04T17:31:20Z [codex] note: The existing Flock migration grows its root from 56 to 64 bytes, but the normal initial arena makes the anchor larger than both. Add a test-only empty-arena Flock fixture and a minimal opt-in in cell_fixture.h so the test can deny the migration root while still decoding the anchor. No production files beyond store.c.
- 2026-12-04T17:35:08Z [codex] done: Implemented in 813d4a96de. Focused store cases replay_oom, replay and lineage_broken passed under strict GCC and Clang ASan/UBSan; low-quota failure preserves journal, checkpoint and HEAD, and retry restores the committed generation.
