---
id: tk-f7a4ff
type: bug
status: done
priority: high
title: Retire the old native-stack record even if the qualification interpreter cannot start
created_at: 2026-12-05T07:24:10Z
updated_at: 2026-12-05T07:36:56Z
created_by: codex
model: openai-codex/gpt-6.2-astra
tags: post-v0.5, confirmed
depends_on:
---

On a rebuild after a previous successful qualification, a missing Python interpreter never enters check.py to retire the previous .profile. Make warns but leaves the old admission record beside the executable, contrary to runtime/qualification/README.md. The runtime still checks build IDs; this finding is about reuse of old evidence, not an observed unsafe host execution.

## Owned Files
`runtime/Makefile`, `runtime/qualification/test_check.py`.

## Acceptance and verification
Retire the stale record even when the checker cannot start. Preserve the documented build success on an unsupported host; do not loosen qualification. Exercise the real Make rule in a temporary build directory with a previous record and no Python; run the qualification unit file and a normal production-host qualification.

## Log
- 2026-12-05T07:24:10Z [codex] created
- 2026-12-05T07:24:10Z [codex] claimed (ttl=2h)
- 2026-12-05T07:36:56Z [codex] updated
- 2026-12-05T07:36:56Z [codex] done: Integrated on main in 0fbdda6. runtime/qualification/test_check.py: 23/23 including the real Make recipe with no Python. Both integrated host profiles qualified (no unbounded or over-budget service). No new host/ABI admission.
