---
id: tk-acf62c
type: bug
status: done
priority: medium
title: Keep later state containers paged at maximum public limit
created_at: 2026-12-04T07:06:17Z
updated_at: 2026-12-04T15:10:19Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §8.7: only the first array/arena takes the requested offset and limit; later containers start at 0 with limit 64. Units have a separate unpaged result contract.

## Evidence at f4a3ccd
runtime/src/reflect.c:19–27 overloads SIZE_MAX as its unpaged marker; runtime/src/host.c:1844–1860 forwards this accepted public u64 limit. runtime/tests/test_reflect.c:329–368 checks private unpaging and finite windows independently.

## Impact and priority
MEDIUM (pre-v0.2): Later containers may exceed the documented limit, changing response shape and the work done by state queries.

## Acceptance Criteria
- Read a state with two 65-item arrays using the largest public limit: first 65, second 64, truncated:true. The unpaged unit path should still return both completely.

## Owned Files
runtime/src/reflect.c, runtime/src/host.c, runtime/tests/test_reflect.c and test_unit.c

## Dependencies
None pending.

## Related history
Closed tk-22f831, tk-8b1cfe.

## Log
- 2026-12-04T07:06:17Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
- 2026-12-04T15:06:45Z [codex] claimed (ttl=45m, pid=1463959)
- 2026-12-04T15:07:53Z [codex] note: The private unpaged mode needs its own flag in runtime/include/agentlang_reflect.h; SIZE_MAX is a valid state limit. Updating the two positional test callers outside the owned files (runtime/tests/test_alstate.c and compiler/crates/al-codegen-c/tests/harness/mini_host.c) preserves their paged and unpaged behavior respectively. No change to the cell ABI or wire protocol.
- 2026-12-04T15:09:47Z [codex] note: Verification in the linked worktree: make -C runtime test asan check-compilers passed (including the existing two-array eval regression). A real paused host with two 65-element u8 arrays returned lengths 65/64, total 65 and truncated:true for state(limit=18446744073709551615); eval(state) returned both full arrays, 65/65. The mini-host C harness passed its strict C17 syntax check.
- 2026-12-04T15:10:19Z [codex] done: Implemented in 29a7091762, pushed to agent/tk-acf62c-1463959. Runtime tests, ASan/UBSan, GCC/Clang, and live state/eval checks passed.
