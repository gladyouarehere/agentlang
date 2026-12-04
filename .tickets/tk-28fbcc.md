---
id: tk-28fbcc
type: bug
status: done
priority: medium
title: Rollback reply reports zero probation ticks after a nonzero trial
created_at: 2026-12-04T02:54:41Z
updated_at: 2026-12-04T03:03:01Z
created_by: codex-proofs
tags: runtime, rollback
depends_on:
---

Observed on a paused counter: restore a retained snapshot at tick 2/count 50 with agentlang rollback --mode snapshot (no --probation-ticks). The reply reports discarded_ticks: 1 and probation_ticks: 0, but the restored code runs one probation step and the resulting state is tick 3/count 53. runtime/src/host.c:m_rollback emits t.probation after successful run_trial has called trial_free and zeroed the trial; target_gen and discarded are already saved before that call. Preserve and report the applied probation count for both code and snapshot rollback. Test omitted (default one), explicit zero and nonzero probation against reply and state.

## Log
- 2026-12-04T02:54:41Z [codex-proofs] created
- 2026-12-04T02:59:18Z [codex-rollback] claimed (ttl=30m, pid=2029847)
- 2026-12-04T03:00:06Z [codex-rollback] note: §8.2 lists the required rollback fields but does not list probation_ticks. Keep the existing response field and report the count actually applied, consistent with §7.6 probation semantics; no protocol change.
- 2026-12-04T03:03:01Z [codex-rollback] done: Fixed in be65fb6c9f. Host tests passed for code and snapshot rollback with omitted, zero and two probation ticks; reply, tick and state checked.
