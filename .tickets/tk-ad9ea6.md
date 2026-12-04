---
id: tk-ad9ea6
type: task
status: done
priority: medium
title: Tests: guard, arena, reflection and ABI-header gaps from the v0.1 audit
created_at: 2026-12-04T03:49:28Z
updated_at: 2026-12-04T04:23:08Z
created_by: claude
tags: testing, v0.1, runtime
depends_on:
---

## Goal
Close the guard, arena, reflection and ABI-header coverage gaps from the v0.1 audit (tk-b23522, `tests/verification/coverage.md` "Audit evidence").

## Dependencies
None.

## Owned Files
runtime/tests/test_guard.c, runtime/tests/test_arena.c, runtime/tests/test_reflect.c, runtime/tests/test_abi.c; a one-line `check-portable` (or equivalent) addition to runtime/Makefile if needed for the portable overflow build (document the shared touch).

## Gaps
- abi.header (§7.1): assert the numeric trap constants 1–13 and `AL_TRAP_SIGNAL_BASE == 100`; literal layouts `Handle` 8/4 and `Arena` 40/8 (`sizeof`/`_Alignof`/`offsetof`); compile `agentlang_rt.h` as a standalone TU with gcc and clang strict flags.
- abi.integer-helpers (§4.8): the portable fallback `AL_FORCE_PORTABLE_OVERFLOW` (runtime/include/agentlang_rt.h) is never compiled; build and run test_abi with it defined. Bool cast out-of-range bounds.
- guard.return-trap (§7.4): the return-code path (not only `api->trap`) for each trap code.
- guard.handoff (§7.4): watchdog deadline expiry poised across the arm/release boundary; any accepted request belongs only to the old invocation.
- guard.stack (§7.4, A28): near-limit recursion with aggregate arguments/returns; unknown/overflowing/undersized stack bounds rejected before starting.
- guard.signals (§7.4): prior handler restored for every handled signal (only SIGBUS is checked today).
- memory.arena-life (§5.4): explicit never-used and out-of-range handle probes; deterministic free 0 then 2 → reallocate 2 then 0.
- memory.arena-size (§7.1): stride and byte-count overflow refuse growth without a partial publish (only slot-count overflow is tested).
- reflect.json (§8.7): `-Infinity` through the reflective walker.
- reflect.window (§8.7): default bound 64; the requested window applies to the first container only; the oracle fixture of coverage.md (occupied 0/2/7, high 9, cap 16).
- reflect.clone-validate (§7.7): visitor reports each arena once in fixed order with its element type; destroying the clone domain releases it.

## Acceptance
- Named assertions for each item; `make -C runtime test asan check-compilers` passes.
- Comment the test names on tk-b23522.

## Log
- 2026-12-04T03:49:28Z [claude] created
- 2026-12-04T03:59:46Z [claude] note: Also from the audit: stack.host-profile — provider/allocator stack extent, imports resolved before entry and no provider callback into cells (runtime/qualification/test_check.py); TRUST-platform — invoke imports requested in shuffled order by resolved index, and log multi-byte UTF-8 (runtime/tests/test_platform.c). Shared touch of those two files is part of this ticket.
- 2026-12-04T04:05:09Z [claude] claimed (ttl=2h)
- 2026-12-04T04:23:08Z [claude] note: Readings chosen (DESIGN.md silent/explicit): (1) abi.integer-helpers 'bool cast bounds': §4.8 has no int->bool cast, so tests pin bool->int = exactly 0/1 for every width and feeding checked ops; no int->bool helper added. (2) guard.return-trap: al_guard_fn returns void, there is no return-code channel for entries (§7.1/7.2/7.4); tested as normal return -> OK vs raw ctx->api->trap == al_trap wrapper result for every code, depth 0 and 3. (3) reflect.window: 'truncated' = page returned fewer than the first container's total (same as existing page_checks), so a window ending on the last occupied slot is still truncated; slots=high and total = first container follow tk-22f831 (open question in coverage.md, owner tk-7a1ff7 scope). -NaN serializes as "NaN". (4) stack.host-profile: check.py has no separate provider-callback check; tests pin its refusal of any indirect transfer outside dispatch entries. Not covered directly: 'no-deadline empty invocations do not arm via a system call' (still only test_fast_pa
- 2026-12-04T04:23:08Z [claude] done: Implemented in 52cc7c5 (merged to main as c03b3df); make -C runtime test asan check-compilers passes (default, ASan/UBSan, gcc, clang), test_guard 20x repeat clean
