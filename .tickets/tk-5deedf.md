---
id: tk-5deedf
type: task
status: done
priority: high
title: [P1] runtime: trap guard, safepoints, deadline watchdog & signal backstop (guard.c)
created_at: 2026-12-03T01:37:23Z
updated_at: 2026-12-03T22:21:03Z
created_by: design-review
tags: phase-1, runtime, c17, faults, watchdog
---

## Goal
Implement the fault guard of `DESIGN.md` §7.4: the mechanism that turns every failure of a guarded call into a result the host can act on. Tier 1 (language traps, safepoint polls, deadlines) must be sound and signal-free. Tier 2 (POSIX signals) is a best-effort backstop that marks the process tainted.

## Dependencies
- ``tk-c9575b`` (`[P0]` scaffold; provides `agentlang_rt.h` and `agentlang_host_base.h`).

## Owned Files
- `runtime/src/guard.c`
- `runtime/include/agentlang_guard.h` (runtime-internal)
- `runtime/tests/test_guard.c`

## Detailed Requirements
1. **API** (one guard per cell thread):
   ```c
   typedef struct al_guard al_guard_t;
   typedef void (*al_guard_fn)(al_ctx_t *ctx, void *arg);
   typedef struct al_guard_result {
       uint32_t kind;        /* AL_GUARD_OK, AL_GUARD_TRAP, AL_GUARD_SIGNAL */
       uint32_t code, site;  /* trap code and site id (kind == TRAP) */
       int      signo;       /* kind == SIGNAL */
       bool     tainted;     /* true after any tier-2 event */
       bool     forced;      /* deadline had to be enforced by a signal */
       uint64_t elapsed_ns;
   } al_guard_result_t;

   al_guard_t *al_guard_create(al_ctx_t *ctx, size_t usable_stack_bytes);  /* sets ctx->stack_limit and ((al_ctx_host_t *)ctx->host)->guard */
   void al_guard_destroy(al_guard_t *);
   void al_guard_run(al_guard_t *, al_guard_fn fn, void *arg, uint32_t deadline_ms, al_guard_result_t *out);  /* deadline 0 = none */
   void al_guard_trap(al_ctx_t *ctx, uint32_t code, uint32_t site);     /* implements al_host_api_t.trap; never returns */
   void al_guard_safepoint(al_ctx_t *ctx, uint32_t site);               /* implements al_host_api_t.safepoint */
   bool al_guard_request(al_guard_t *, uint32_t poll_flags);            /* callable from any thread; false and no effect when no guarded call is running */
   ```
2. **Tier 1 — traps and safepoints (no signals involved):**
   - `al_guard_run` arms a jump buffer, clears `ctx->poll`, calls `fn`, disarms. `al_guard_trap` records code and site and `longjmp`s back. This is a synchronous jump from a known point in generated code, which is well-defined C.
   - **Arming must not make a system call**: use `sigsetjmp(buf, 0)` / `setjmp`. The steady-state `step` path runs through here every tick.
   - gcc's `-Wclobbered` (in `-Wextra`) rejects functions that modify non-`volatile` locals across `setjmp`. Keep the `setjmp` in a minimal function and make any local that lives across it `volatile`.
   - `al_guard_safepoint` atomically reads and clears `ctx->poll` and raises `AL_TRAP_DEADLINE` or `AL_TRAP_INTERRUPT`.
3. **Deadline watchdog:**
   - One watchdog thread per guard. Arming a deadline is two atomic stores (deadline timestamp, armed flag); the watchdog wakes periodically (at most every 10 ms, or a quarter of the deadline if shorter), and when the deadline has passed sets `AL_POLL_DEADLINE` in `ctx->poll`.
   - **Escalation:** if the guarded call has neither returned nor trapped within a grace period after the flag was set (default 100 ms, settable), the watchdog interrupts the cell thread with a signal (`AL_GUARD_FORCE_SIGNAL`, default `SIGUSR2`) and the handler leaves through tier 2 with `forced = true`. This only happens when the call is stuck where no safepoint exists (native code).
4. **Tier 2 — signal backstop:**
   - Handlers for `SIGSEGV`, `SIGBUS`, `SIGFPE`, `SIGILL`, `SIGABRT` (and the force signal) installed once per process with `SA_SIGINFO | SA_ONSTACK`; each cell thread gets an alternate signal stack of at least 64 KiB, allocated dynamically (`SIGSTKSZ` is not a constant on current glibc).
   - In the handler: if the current thread has an armed guard (thread-local pointer), record the signal and `siglongjmp` out. Because arming did not save the signal mask, **restore the thread's signal mask explicitly after landing** — otherwise the signal stays blocked and the next fault kills the process.
   - If no guard is armed, restore the default disposition and re-raise: a fault outside guarded code must still terminate the process.
   - Every tier-2 result has `tainted = true`.
   - Restore the previous handlers when the last guard is destroyed.
5. **Stack limit:** Follow A28 (§7.4): derive the actual writable interval on the executing cell thread, outside guard pages. Reject unknown or insufficient bounds. Set the passing frame limit at least 2*F+H above the writable floor (768 KiB); never infer the floor from the creating frame. Arm the guard and sample the dispatcher frame before the first wrapper call. Qualify dispatch, trap and native service paths including library callees. Test near-limit recursion, refusal before initial dispatch, and a healthy subsequent invocation.
6. **Hygiene:** needs `_XOPEN_SOURCE 700` (for `sigaltstack`, `SA_ONSTACK`); warning-free under the strict flags with gcc and clang; clean under ASan + UBSan.

## Acceptance Criteria
- Use synchronization between guard invocations to test deadline/interrupt requests at disarm and next-arm boundaries. A stale request for one invocation must never interrupt the next. Exercise both normal return and trap, then run another healthy guarded call.
`test_guard.c` proves, in the normal build and under ASan + UBSan, with gcc and clang:
- a normal return yields `AL_GUARD_OK`;
- `al_guard_trap` with each trap code yields that code and site;
- a loop that only calls `al_safepoint` is stopped by a 50 ms deadline within 100 ms, as `AL_TRAP_DEADLINE`, **not** forced and **not** tainted;
- `al_guard_request(AL_POLL_INTERRUPT)` from a second thread stops the same loop with `AL_TRAP_INTERRUPT`;
- recursion guarded by `al_stack_check` yields `AL_TRAP_STACK_OVERFLOW`, not a signal;
- a loop-free, doubly recursive function (`f(n) = f(n-1) + f(n-1)`, depth 64) that calls `al_stack_check` and `al_safepoint` on entry is stopped by a 50 ms deadline as `AL_TRAP_DEADLINE`, not forced and not tainted;
- `al_guard_request` made while no call is running returns `false`, and the next guarded call runs to completion;
- tier 2: `raise(SIGSEGV)`, a null dereference, an unchecked infinite recursion (real guard-page fault), `abort()`, and on x86-64 an integer division by zero are each recovered **twice in a row**, with `tainted` set; (a case that a sanitizer intercepts first may be skipped under that sanitizer only, with a comment saying why)
- a loop with no safepoint is stopped by the escalation path with `forced` and `tainted` set;
- after all of the above, a normal guarded call still succeeds;
- an unguarded fault terminates the process (checked in a forked child by its termination signal);
- one million guarded calls without a deadline finish in well under a second (no system call per call).
- `make -C runtime test asan` exits 0.

## Why this is a new ticket (design revision 2)
Split out of ``tk-2c263f``, and redesigned (`DESIGN.md` §11 A2, A3, A4). The original plan stopped runaway code with `SIGALRM` + `siglongjmp` and relied on hardware faults for division by zero. Jumping out of a handler that interrupted `malloc` or native code is undefined behavior, and integer division by zero raises no signal on ARM64 or RISC-V. The cooperative design here was prototyped before being specified: traps, deadline polls, checked recursion, and the alternate-stack backstop all recovered repeatedly under gcc, clang, and ASan/UBSan.

## Log
- 2026-12-03T01:37:23Z [design-review] created
- 2026-12-03T01:47:05Z [design-review] updated
- 2026-12-03T05:26:12Z [design-review] updated
- 2026-12-03T05:26:12Z [design-review] note: Updated after the consistency audit of DESIGN.md (see DESIGN.md section 11, A23).
- 2026-12-03T16:35:49Z [codex] updated
- 2026-12-03T18:37:08Z [codex] updated
- 2026-12-03T19:52:34Z [codex-plan] note: Acceptance (stack.host-profile): include the actual linked providers, libc and dispatch/trap paths in the H qualification report; pin compiler, runtime and sanitizer profile. A guarded sentinel call after a near-limit synchronous trap checks recovery but is not a proof of native stack bounds.
- 2026-12-03T20:42:26Z [codex] claimed (ttl=1h, pid=951820)
- 2026-12-03T20:43:18Z [codex] note: A28 takes precedence over the old size parameter: create on the executing cell pthread, query its actual fixed stack, reject the initial auto-growing Linux stack, and treat a nonzero usable_stack_bytes as a smaller budget within those bounds (0 = whole stack). Dispatcher site 0. Taint is process-wide and sticky; forced describes this event only. Ordinary deadlines remain cooperative. The watchdog serializes delivery with disarm and drains a late forced notification before reuse.
- 2026-12-03T20:52:05Z [codex] note: A28 qualification report (x86-64 Linux, 4 KiB pages): GCC 16.2.1 / Clang 23.1.3, glibc 2.44 build ID d320029ad1a23be2f4bce117fd321cbd23a2014b, libm 0bfcc0196d8a6c5c136f692de4532583239a5dae, ld.so c609e8ec75de304410d3c69f79d96c7bd4d4fdf8, vDSO f4829126618f311e96bb67ee5f18c5a617e9a250. Strict C17 -O2 and separately -O1 -fsanitize=address,undefined -fno-omit-frame-pointer. GCC libasan b8a4241051a1621937fdc46e867ba7ecb56d96ea, libubsan 92c7a5e3280fcfa1e0425bbd4b31f0ac22cb02ca; Clang compiler-rt 23.1.3. Temporary linked platform/arena/domain probes and guard object inspected: GCC/Clang normal then GCC/Clang sanitized dispatch sample to callback ENTRY 424/344/568/<=744 bytes, not a bound to a wrapper sample. sigsetjmp(buf,0) pinned libc leaf; siglongjmp additionally takes <=96 bytes ONLY when no NPTL cleanup callback is crossed. Eagerly bound ordinary clock success <=160 bytes, resolved libc memory helpers leaves. H remains UNKNOWN: arbitrary replaceable log_sink and stdio stream/printf dispatch, allocator s
- 2026-12-03T20:56:59Z [codex] release: Guard implementation and acceptance tests in runtime/src/guard.c, runtime/include/agentlang_guard.h and runtime/tests/test_guard.c are present in the working tree. make -C runtime test asan check-compilers passed, and the Clang ASan+UBSan test_guard passed separately. All required normal, cooperative, forced, repeated-signal, stack-boundary, concurrent request, and throughput cases ran. Kept open: §6/A28 positive qualification of the final linked host and all reachable native paths is not established (see qualification note); the host does not yet exist. Do not equate passing these tests with admission.
- 2026-12-03T22:16:37Z [claude] claimed (ttl=1h)
- 2026-12-03T22:21:03Z [claude] note: Split: the H qualification of the final linked host (log sink, stdio/snprintf formatting, allocator behind the host API, every import with its libc/sanitizer callees) moved to tk-9a431f, which depends on tk-9d3982 and tk-8274c3. Keeping this ticket open until a host exists would deadlock tk-9d3982, which depends on it. The guard's own obligations (requirements 1-6, all acceptance tests) are met; this closes the implementation, not v0.1 admission of a profile. Watchdog change on review: it polled every 250 us even when idle (~3300 wakeups/s measured); it now sleeps until the next deadline/escalation event and otherwise polls at a quarter of the latest deadline, bounded to 0.25-10 ms (idle: ~100 wakeups/s measured).
- 2026-12-03T22:21:03Z [claude] done: Implemented in ad696bb. make -C runtime test asan check-compilers and a clang ASan+UBSan build pass from a clean tree; test_guard passed 100 consecutive runs (25 each in gcc, gcc-asan, clang, clang-asan). Host-profile H qualification continues in tk-9a431f.
