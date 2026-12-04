---
id: tk-5e72ba
type: bug
status: done
priority: medium
title: Store: exec replies ok before its journal record is synced; uncertain event append does not stop service
created_at: 2026-12-04T04:16:59Z
updated_at: 2026-12-04T04:46:32Z
created_by: claude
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
- 2026-12-04T04:35:46Z [claude] heartbeat (ttl=90m)
- 2026-12-04T04:46:32Z [claude] note: Decision: no DESIGN.md amendment. §7.8 already says, for an uncertain append/sync, 'Stop the store writer and service without further mutations', and that the prefix rule applies to checkpoints and other events. So every uncertain journal record (exec, attempt, fault, checkpoint, reservation) now stops the service, not just the writer: E_SHUTTING_DOWN for later requests, no ticks, no shutdown checkpoint or destroy, exit status AL_HOST_EXIT_FAULT. A vetoed exec record (a known pre-append failure, a torn write that was repaired, or a writer stopped by a failed repair) restores the snapshot: E_STORE_WRITE with restored:true. New host API: al_host_history_publish (the event->publish slot) and al_host_stop_service.
- 2026-12-04T04:46:32Z [claude] done: Implemented in 34ec5a8 (+ merge 7d876f7, test_store_uncertain adapted in fdeb481), fast-forwarded to main; make -C runtime test asan check-compilers, make test-compiler and tests/e2e/run.sh pass (rpc 'exits' flake seen only under load avg >18, also tracked as tk-d0f0b1)
