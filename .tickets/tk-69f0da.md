---
id: tk-69f0da
type: task
status: done
priority: low
title: Spec: state the unit of the history entry timestamp (DESIGN.md §7.6, §8.2)
created_at: 2026-12-04T06:15:11Z
updated_at: 2026-12-04T06:17:49Z
created_by: claude
tags: spec, v0.1, host
depends_on:
---

DESIGN.md §7.6 lists a 'timestamp' on every history entry, and the §8.2 history row does not give its unit or format. The host writes Unix milliseconds from CLOCK_REALTIME (runtime/src/host.c, history entry construction), and test_history_timestamps in runtime/tests/test_host.c pins that reading (found in tk-9dad93). Acceptance: DESIGN.md names the unit (e.g. 'timestamp: Unix time in milliseconds, UTC'); if it chooses another unit, change host.c and the test together.

## Log
- 2026-12-04T06:15:11Z [claude] created
- 2026-12-04T06:16:33Z [codex] claimed (ttl=30m)
- 2026-12-04T06:17:49Z [codex] done: Specified integer Unix milliseconds in DESIGN.md §§7.6 and 8.2 (87bade9787); host: history_timestamps ok.
