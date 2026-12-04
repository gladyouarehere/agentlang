---
id: tk-c10d3a
type: task
status: done
priority: high
title: Settle log visibility and loss at a guarded activation boundary
created_at: 2026-12-04T06:57:55Z
updated_at: 2026-12-04T18:28:19Z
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
- 2026-12-04T17:24:22Z [claude] claimed (ttl=2h)
- 2026-12-04T17:34:18Z [claude] note: Decision (recommended reading adopted, DESIGN A37, §§7.3/8.5): visibility = end of the guarded activation that issued the line (never during it), on return/trap/timeout/signal, before the host acts on the outcome. Delivery = one sink line per accepted call, exactly once, in issue order. Overflow = 64 KiB per-thread staging (5 B + payload per record); the first record that does not fit and EVERY later record of the activation are dropped, so delivered lines are a gap-free prefix followed by one 'agentlang: N log records dropped'. Rollback never retracts a delivered line. Provider change: log_append drops once dropped != 0 (previously a later short record could still fit after a lost long one).
- 2026-12-04T17:34:18Z [claude] note: Shared touch outside owned files: runtime/tests/fixtures/cell_fixture.h gains three step variants (STEP_LOG_SPIN, STEP_LOG_BURST, STEP_LOG_BURST_TRAP) and IR_CL3..IR_CL5; three new one-line fixture files. Failed-exec visibility stays covered by test_unit.c (logs counted on trapped execs); not changed.
- 2026-12-04T17:34:18Z [claude] heartbeat (ttl=1h)
- 2026-12-04T17:34:22Z [claude] heartbeat (ttl=2h)
- 2026-12-04T17:52:32Z [claude] note: After merging main, the amendment row is A39 (A37/A38 were taken on main meanwhile); the decision comment above refers to it as A37.
- 2026-12-04T18:06:39Z [claude] heartbeat (ttl=2h)
- 2026-12-04T18:28:19Z [claude] done: Implemented in 70588c6, integrated into main at f37e698. DESIGN A44 (§§7.3, 8.5): delivery after every guarded activation on every outcome, gap-free prefix plus one loss line, rollback never retracts. Tests: make -C runtime test asan check-compilers, make test-e2e, make asan, bench quick and serial cargo tests pass; all four profiles requalified. Only the parallel ETXTBSY flake of tk-1872a1 remains (its fix e682eb9 is not on main yet).
