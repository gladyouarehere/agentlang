---
id: tk-c10d3a
type: task
status: open
priority: high
title: Settle log visibility and loss at a guarded activation boundary
created_at: 2026-12-04T06:57:55Z
updated_at: 2026-12-04T07:11:33Z
created_by: codex
tags: v0.1-audit, design-decision, pre-v0.2
depends_on:
---

## Requirement
DESIGN.md §7.3:840 (A26) says log imports write immediately and an issued line remains observable after failed probation/exec. tk-6e139b §3 requires one sink line per call. §6/A28 also requires a bounded native service path.

## Evidence at f4a3ccd
runtime/src/platform.c:64–86 stages records in 64 KiB of thread-local storage and counts records that do not fit; :116–146 flushes accepted records and emits one summary. runtime/src/host.c:643–644 calls flush after al_guard_run. runtime/tests/test_platform.c:177–218 explicitly asserts zero sink calls before flush and dropped records on overflow. runtime/qualification/README.md:82 documents this implementation choice.

## Impact and priority
HIGH (pre-v0.2): A cell can log before a long-running step returns and the observer sees nothing yet; a burst can lose distinct messages, including before a trap. The existing test proves different semantics from the canon. An unconditional external sink call on the checked cell stack is not an acceptable fix.

## Acceptance Criteria
- Choose and record the time of visibility, delivery guarantee and overflow behavior for successful, trapped and probationary activations. Recommended reading: bounded staging, explicit loss reporting, flush after guard on success or failure; cell rollback does not retract delivered lines. If adopted amend DESIGN §7.3/§8.5 and §11; otherwise supply a bounded implementation of immediate per-call delivery.
- Align provider, qualification notes and tests with the decision. Observe the sink before and after a synchronized activation, overflow a known record count, and verify ordering/overflow on an ordinary return and on a failed exec/probation. Preserve H and requalify affected profiles.

## Owned Files
DESIGN.md §§7.3, 8.5, 11; runtime/src/platform.c and host.c; runtime/tests/test_platform.c and test_host.c; runtime/qualification/README.md.

## Dependencies
None pending.

## Related history
tk-6e139b, tk-53b022 and tk-7a1ff7 (closed); A26 and A28 must both hold.

## Log
- 2026-12-04T06:57:55Z [codex] created
- 2026-12-04T07:11:33Z [codex] updated
