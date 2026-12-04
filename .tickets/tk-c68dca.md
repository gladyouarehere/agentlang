---
id: tk-c68dca
type: bug
status: done
priority: high
title: Make surviving new store directory entries durable on retry
created_at: 2026-12-04T07:03:15Z
updated_at: 2026-12-04T16:09:15Z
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
- 2026-12-04T15:26:37Z [claude] claimed (ttl=90m, pid=1477099)
- 2026-12-04T15:35:50Z [claude] heartbeat (ttl=90m)
- 2026-12-04T16:03:07Z [claude] reclaimed: previous claim by claude expired (pid_dead)
- 2026-12-04T16:03:07Z [claude] claimed (ttl=90m, pid=1649376)
- 2026-12-04T16:07:41Z [claude] heartbeat (ttl=1h)
- 2026-12-04T16:09:15Z [claude] note: Fix in 2042ea3: al_store_open runs sync_surviving_entries while the journal has no commit (s->is_new), before repair_journal: fsync of the store dir (artifacts/, checkpoints/, journal), then fsync of the parent of the store and of each ancestor, nearest first, while the entry is a directory owned by euid; stops at the first foreign entry or at /. Failure -> E_STORE_WRITE, nothing journaled. New fault point store.entry.dirsync; documented with one comment line in runtime/include/agentlang_store.h (outside Owned Files, comment only).
- 2026-12-04T16:09:15Z [claude] note: Decision (DESIGN 7.8 does not say how far up 'newly created parent entries' reaches): ownership as the stop rule. It syncs a superset, at most one level above a pre-existing owned base (e.g. /home for /home/user). EACCES is not a safe cutoff (mkdir needs no read permission), so failures fail closed. Advisor consultation (Astra) confirmed fail-closed and barrier-at-open; a 'known durable base' does not exist in DESIGN for explicit --store. Not covered: legacy stores whose root commit was written by old code (AC: 'before the first root commit'). Artifacts and checkpoints: contents are synced before rename, reuse syncs artifacts/; nothing else missing.
- 2026-12-04T16:09:15Z [claude] note: Tests: test_store preappend (b.3): leftovers of four interruption stages (a; a/b/store; +artifacts/checkpoints; +empty journal); the open syncs store, b, a, the test root and its owned ancestors (count checked >= 5 and against the chain); every barrier sync fails once with FAIL/FAIL_AFTER -> E_STORE_WRITE, journal empty; retry commits; a store with a commit syncs nothing more. The test fails without the fix (stage 0: 0 entry syncs). Passed: make -C runtime test asan check-compilers, make test, make asan.
- 2026-12-04T16:09:15Z [claude] done: Implemented in 2042ea3; make test, make asan, runtime asan/check-compilers pass
