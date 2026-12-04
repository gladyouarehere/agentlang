---
id: tk-63ddd8
type: task
status: done
priority: high
title: Distinguish snapshot tick recovery and forced migration timeout in host tests
created_at: 2026-12-04T06:28:23Z
updated_at: 2026-12-04T06:48:23Z
created_by: codex-audit
tags: testing, v0.1
depends_on: tk-8b1cfe, tk-9dad93
---

Audit tk-b23522, DESIGN §§7.4–7.6 A36. Own runtime/tests/test_host.c and dedicated fixture(s) under runtime/tests/fixtures/ if needed. Prove automatic --on-fault restore restores the snapshot tick when live and snapshot ticks differ; assert discarded_ticks=0 for snapshot rollback to a later tick; exercise an uncooperative migration and assert E_MIGRATION_TIMEOUT, forced signal/TRAP_DEADLINE, taint, no activation, original state/code/tick retained. Use existing infrastructure; run focused host cases with ordinary and sanitizer builds. Report actual named cases.

## Log
- 2026-12-04T06:28:23Z [codex-audit] created
- 2026-12-04T06:29:00Z [HostRecovery] claimed (ttl=30m)
- 2026-12-04T06:45:41Z [HostRecovery] heartbeat (ttl=15m)
- 2026-12-04T06:48:23Z [HostRecovery] done: Integrated 8f82129. test_on_fault, test_rollback and test_forced_signals passed on normal, sanitized, GCC and Clang profiles at aa37689.
