---
id: tk-c3bac3
type: improvement
status: open
priority: medium
title: Codegen: cheaper function-entry checks and overflow checks in recursive code
created_at: 2026-12-04T03:10:13Z
updated_at: 2026-12-04T03:10:31Z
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
