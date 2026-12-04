---
id: tk-96a0fe
type: bug
status: open
priority: high
title: Sync the surviving journal prefix before advertising a recovered head
created_at: 2026-12-04T07:00:38Z
updated_at: 2026-12-04T07:11:55Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §7.8, publication table: after an uncertain append/sync reopen under the exclusive lock and sync the valid surviving prefix. HEAD is only a cache.

## Evidence at f4a3ccd
runtime/src/store.c:881–887 only fsyncs when truncating a torn tail; :1126–1127 goes from load_journal to head_check for a complete line. runtime/tests/test_store.c:1003–1030 tests which complete record wins, not persistence of the recovered prefix.

## Impact and priority
HIGH (pre-v0.2): A complete line remaining only in the kernel cache may be served as the recovered head before it is durable. A second interruption can reverse an already-observed recovery.

## Acceptance Criteria
- Inject failure of the reopen journal sync with a complete surviving line: no ready, no repaired HEAD, no new record.
- On successful retry recover the surviving record once; a torn line still recovers its parent.

## Owned Files
runtime/src/store.c, runtime/tests/test_store.c

## Dependencies
None pending.

## Related history
Closed tk-246e7e, tk-5e72ba, tk-9e9689; tests/verification/coverage.md (store.uncertain).

## Log
- 2026-12-04T07:00:38Z [codex] created
- 2026-12-04T07:11:55Z [codex] updated
