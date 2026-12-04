---
id: tk-dcffa5
type: bug
status: done
priority: low
title: test_guard: test_fast_path CPU-time bound fails under ASan on a loaded machine
created_at: 2026-12-04T04:20:59Z
updated_at: 2026-12-04T04:28:47Z
created_by: claude
tags: test, flaky, runtime
depends_on:
---

runtime/tests/test_guard.c test_fast_path asserts that 1,000,000 guarded healthy calls take < 500 ms of thread CPU time. Under `make asan` (ASan/UBSan, -O1) on a machine with load average ~15 it failed once (tests/test_guard.c:348, `clock_ns(CLOCK_THREAD_CPUTIME_ID) - start < 500 * MS`), then passed 3/3 standalone and in a full rerun of `make asan`. Thread CPU time still rises under SMT contention and lower clock frequencies, so the bound is not load-independent in sanitizer builds. Observed while verifying tk-c3bac3, whose header change makes the healthy entry path cheaper, not slower.

Expected: the test checks that the fast path has no system call or lock, without a wall/CPU-time bound that a shared CI machine can exceed. Options: a much larger bound for sanitizer builds (AL_SANITIZED_SERVICES / __SANITIZE_ADDRESS__), a bound relative to a calibration loop measured in the same run, or a structural check instead of a timing one.
Repro: run `make asan` while other heavy builds are running.

## Log
- 2026-12-04T04:20:59Z [claude] created
- 2026-12-04T04:26:20Z [codex-guard] claimed (ttl=30m)
- 2026-12-04T04:27:37Z [codex-guard] note: DESIGN.md §7.2 requires arming without saving the signal mask. The dispatcher deliberately takes delivery on exit to synchronize pending requests (guard.c), so a whole-call lock ban would be incorrect. Check the mutex-free entry through the healthy stack check and poll, and that a synchronous language trap does not restore an entry-time signal mask. Keep ns/call reporting in bench/steady.
- 2026-12-04T04:28:47Z [codex-guard] done: Implemented in e5d9ef4. test_guard passes with GCC, Clang and GCC ASan/UBSan.
