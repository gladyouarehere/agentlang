---
id: tk-c68dca
type: bug
status: open
priority: high
title: Make surviving new store directory entries durable on retry
created_at: 2026-12-04T07:03:15Z
updated_at: 2026-12-04T07:11:55Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §7.8 publication: sync directories including newly created parent entries before acknowledging root publication.

## Evidence at f4a3ccd
runtime/src/store.c:986–1001 syncs the parent only on mkdir success; EEXIST after interruption between mkdir and fsync skips the unsynced entry. test_store.c:2655–2678 tests failure that removes the directory first.

## Impact and priority
HIGH (pre-v0.2): A successful retry may leave the acknowledged store reachable only through directory entries that were never made durable.

## Acceptance Criteria
- Interrupt creation after a new nested entry exists but before its parent is synced. On retry show that every relevant surviving unsynced entry is made durable before the first root commit.
- Exercise artifacts/checkpoints and top-level parents; preserve error reporting on a new barrier failure.

## Owned Files
runtime/src/store.c, runtime/tests/test_store.c

## Dependencies
None pending.

## Related history
Closed tk-02f360, tk-9abf8f.

## Log
- 2026-12-04T07:03:15Z [codex] created
- 2026-12-04T07:11:55Z [codex] updated
