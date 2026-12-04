---
id: tk-5e72ba
type: bug
status: in_progress
priority: medium
title: Store: exec replies ok before its journal record is synced; uncertain event append does not stop service
created_at: 2026-12-04T04:16:59Z
updated_at: 2026-12-04T04:24:04Z
created_by: claude
claimed_by: claude
claimed_host: host-8e5fd4159b34
claim_token: cd71f2bf
claimed_at: 2026-12-04T04:24:04Z
lease_until: 2026-12-04T05:54:04Z
tags: store, host, v0.1
depends_on:
---

Found while writing tk-02f360 (runtime/tests/test_store.c:test_store_uncertain).

DESIGN.md §7.8 Publication: "A reply is never sent before the journal sync. The same prefix rule applies to checkpoints and other events."

Observed: with the store fault hook returning AL_STORE_FAIL_AFTER at journal.append, or AL_STORE_FAIL / AL_STORE_FAIL_AFTER at journal.sync, while the `exec` record is journaled, the `exec` reply is still ok:true. The host sends the reply before the store observer journals the event (runtime/src/host.c exec path vs the store observer in runtime/src/store.c). The store writer stops (later checkpoint/patch get writer_stopped), but the host keeps serving and ticking, whereas an uncertain commit makes the host exit with AL_HOST_EXIT_FAULT.

Expected: an exec whose journal record has an uncertain outcome gets no definite success reply (indeterminate E_STORE_WRITE, like an uncertain checkpoint request). Decide (and record in DESIGN.md §11 if it changes the reading) whether an uncertain event record also stops the service or only the writer.

Repro: in test_store.c, run uncertain_event() for the exec case and assert the reply; it is ok:true today.

Acceptance: exec reply reflects the journal outcome; test_store_uncertain asserts the reply; make -C runtime test asan check-compilers passes.

## Log
- 2026-12-04T04:16:59Z [claude] created
- 2026-12-04T04:24:04Z [claude] claimed (ttl=90m)
