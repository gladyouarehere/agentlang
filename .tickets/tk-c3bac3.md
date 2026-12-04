---
id: tk-c3bac3
type: improvement
status: done
priority: medium
title: Codegen: cheaper function-entry checks and overflow checks in recursive code
created_at: 2026-12-04T03:10:13Z
updated_at: 2026-12-04T05:06:18Z
created_by: claude
tags: performance, codegen, runtime
depends_on: tk-fe5ae0
---

## Measurement (tk-fe5ae0, bench/RESULTS.md)
`bench/programs/calls.al` (fib(25) plus a 2000-deep recursion per step) runs at 4.04x (gcc 16) and 3.00x (clang 23) of C; budget 1.5x. With all checks removed it matches C. With clang, the entry stack check + poll and the overflow checks each explain ~50-58% of the overhead; with gcc no single check explains it (the checks together block the recursion-to-loop transformation and inlining C gets: 26 call sites vs 5). `arith` (checked add/mul/shift loop) is 1.45x on gcc but 2.01x on clang, 60% of it the overflow checks.

## Proposal
1. Fold the entry poll into the stack-limit comparison (DESIGN.md §7.4 mentions Go's approach): to request a safepoint the host raises `ctx->stack_limit` above any frame address, so one compare+branch covers both; the cold path distinguishes a real overflow from a poll request. Needs care with the §7.4 two-frame stack argument and the AL_POLL flags; may need a design amendment row in DESIGN.md §11 if the ABI meaning of `stack_limit` changes.
2. Mark trap paths cold (`__builtin_expect` / `__attribute__((cold))` on `al_trap` call sites in the header helpers) so both compilers keep the hot path straight; measure clang's arith result.
3. Investigate why gcc does not inline/transform the checked recursion; check whether `al_trap` being an indirect call through `ctx->api` prevents it.

## Acceptance
- No change in trap behavior (TRAP_STACK_OVERFLOW, TRAP_DEADLINE, TRAP_INTERRUPT, TRAP_INT_OVERFLOW conformance cases pass under the real host; runtime ASan/UBSan clean).
- `bench/run.sh`: calls and arith improve on both compilers; record results in bench/RESULTS.md.

## Log
- 2026-12-04T03:10:13Z [claude] created
- 2026-12-04T03:10:31Z [claude] updated
- 2026-12-04T03:44:00Z [claude] claimed (ttl=2h)
- 2026-12-04T04:05:52Z [claude] heartbeat (ttl=1h)
- 2026-12-04T04:05:52Z [claude] note: Design choice: proposal 1 (fold the entry poll into stack_limit) is not implemented. Deleting the entry poll entirely, which bounds what folding could gain, saves 13% of the instructions of calls but only ~1% of its cycles with gcc and clang, so changing the ABI meaning of stack_limit (and adding a DESIGN §11 amendment) is not justified. Implemented instead, header only, with no change to generated code, ABI or trap behavior: cold out-of-line trap and safepoint slow paths, unlikely hints on the poll, stack and overflow tests, and a constant-operand overflow test for multiplication. Proposal 3: the indirect al_trap call is not what blocks gcc. With all traps and polls replaced by __builtin_trap(), gcc still runs calls at 3.7x, because the per-activation checks prevent the recursion-to-loop transformation. Details are in bench/RESULTS.md.
- 2026-12-04T04:41:46Z [claude] heartbeat (ttl=1h)
- 2026-12-04T04:58:01Z [claude] heartbeat (ttl=1h)
- 2026-12-04T05:06:18Z [claude] done: Implemented on branch agent/entry-checks-c3bac3, integrated into main at 5a98974 (commits 42fee70, 36d2f83). Header-only: constant-operand multiplication overflow test, cold out-of-line trap call, unlikely hints on poll/stack/overflow tests; no change to generated code, ABI or trap behavior. Entry-poll folding measured (<=1% of cycles) and rejected. Cycles vs C on current main: calls gcc 3.88x->3.76x, clang 2.91x->1.80x; arith gcc 1.31x->1.05x, clang 2.16x->1.72x; no workload slower. make test, make asan, runtime tests with gcc and clang pass; results in bench/RESULTS.md.
