---
id: tk-69f0da
type: task
status: open
priority: low
title: Spec: state the unit of the history entry timestamp (DESIGN.md §7.6, §8.2)
created_at: 2026-12-04T06:15:11Z
updated_at: 2026-12-04T06:15:11Z
created_by: claude
tags: spec, v0.1, host
depends_on:
---

DESIGN.md §7.6 lists a 'timestamp' on every history entry, and the §8.2 history row does not give its unit or format. The host writes Unix milliseconds from CLOCK_REALTIME (runtime/src/host.c, history entry construction), and test_history_timestamps in runtime/tests/test_host.c pins that reading (found in tk-9dad93). Acceptance: DESIGN.md names the unit (e.g. 'timestamp: Unix time in milliseconds, UTC'); if it chooses another unit, change host.c and the test together.

## Log
- 2026-12-04T06:15:11Z [claude] created
