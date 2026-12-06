---
id: tk-f7efe2
type: bug
status: done
priority: high
title: Host stack qualification fails with the current glibc build, so the bench latency phase cannot run
created_at: 2026-12-06T01:56:09Z
updated_at: 2026-12-06T03:22:50Z
created_by: omp
model: openrouter/minimax/minimax-m4
tags: qualification, toolchain
depends_on:
---

Repro on origin/main (eb136ae) with the installed toolchain glibc 2.44+r78+gfcfb867c58ab (libc.so.6 build ID 6961407ef2e7877eabf5ed8c5a39aea9de7194c1), gcc 16.2.1:

    make -C runtime            # succeeds, but writes no runtime/build/agentlang-host.profile

runtime/build/agentlang-host.evidence.json then reports code E_TARGET_UNSUPPORTED with nine unbounded services (trap, safepoint, arena_alloc, arena_clone_shape, bytes_clone, bytes_grow, dispatch, dispatch_trap, __stack_chk_fail), each for the same edge:

    indirect call at libc.so.6:0x96a89 <__GI___pthread_cleanup_upto+0x69>: call *0x0(%r13)
      <- libc.so.6:0x3e460 <_longjmp_unwind> <- libc.so.6:0x3e2f0 <_longjmp> <- agentlang-host <al_guard_trap>

Cause: runtime/qualification/check.py looks reviewed machine-code facts up by (image.build_id, addr) (check.py:302). REVIEWED has an entry for that address only under LIBC_2_44_ARCH = d320029ad1a23be2f4bce117fd321cbd23a2014b, so with this libc build the edge stays unknown and every guard/trap path is unbounded.

Effect: the production host refuses every cell. `make bench BENCH_ARGS=--quick` (and therefore `make test`) fails in the latency phase with E_TARGET_UNSUPPORTED / native_stack_unqualified; the steady-state phase, which builds bench/harness/bench_host.c, passes. There is no override (runtime/qualification/README.md).

Fix direction: review the __GI___pthread_cleanup_upto edge of this libc build on a trusted build machine and add it to REVIEWED, or make the qualification independent of one exact libc build ID; then regenerate the evidence.

Verification: make -C runtime writes runtime/build/agentlang-host.profile, and make bench BENCH_ARGS=--quick completes.

## Log
- 2026-12-06T01:56:09Z [omp] created
- 2026-12-06T03:14:30Z [agy-qualify] claimed (ttl=45m)
- 2026-12-06T03:22:50Z [agy-qualify] done: Implemented in f0ad8d967b on origin/main; passed make -C runtime test asan check-compilers, qualification/check.py (all 4 GCC/Clang release+ASan profiles with zero reviewed_edges), make test-compiler, and make bench BENCH_ARGS=--quick.
