---
id: tk-fe5ae0
type: task
status: done
priority: medium
title: [P8] Benchmark suite: steady-state overhead, patch latency & snapshot cost
created_at: 2026-12-03T01:37:23Z
updated_at: 2026-12-04T03:17:39Z
created_by: design-review
tags: phase-8, bench, performance
depends_on: tk-be4cdb, tk-3398c4, tk-9abf8f
---

## Goal
Measure what the design claims and what it costs: the steady-state overhead of traps, safepoints, and stack checks; patch latency broken down by phase; snapshot and checkpoint cost as a function of state size. `DESIGN.md` principle 2 promises systems-language performance; this ticket turns that into numbers that are tracked, and into a list of the optimizations that matter.

## Dependencies
- ``tk-be4cdb`` (`[P6]` CLI)
- ``tk-3398c4`` and ``tk-9abf8f`` (`[P7]`; `eval` latency and checkpoint cost are measured)
- May run in parallel with ``tk-a42307``.

## Owned Files
- `bench/**` (entry point `bench/run.sh`, called by `make bench`)
- `bench/README.md`, `bench/RESULTS.md`

## Detailed Requirements
1. **Workloads (`bench/programs/*.al`, each with a hand-written C reference `bench/ref/*.c` doing the same work with plain C arithmetic):**
   - `arith`: integer-heavy inner loop (checked add / mul / shift);
   - `particles`: iteration over an `Arena` with float math and handle lookups;
   - `calls`: deep and frequent calls of small functions (stack-check cost);
   - `arrays`: indexed array reads and writes (bounds-check cost);
   - `matrix`: nested counted loops (safepoint cost on back-edges).
2. **Steady-state overhead:** run each workload's `step` N times in-process through the mini harness and compare with the C reference at `-O2`, gcc and clang. Report the ratio and, by building variants with individual checks compiled out (benchmark-only macros in a private copy of the header — never in shipped code), the share attributable to overflow checks, bounds checks, back-edge safepoints, and the function-entry stack check and poll.
3. **Guard cost:** nanoseconds per guarded call of an empty function (the fixed cost per tick).
4. **Patch latency** against a real host, median and p95 over 30 runs, split into: verify, C generation, C compile, submit-to-commit inside the host (load, gates, migrate, invariants, probation). Report code-only and migrating patches for state sizes of 1 KiB, 1 MiB, and 100 MiB.
5. **Pause time:** the longest gap between two consecutive ticks across a patch (what a frame-synchronous application would see), for `snapshot: full` and `snapshot: none` at zero probation ticks, and separately for the default full-snapshot, one-tick path.
6. **Snapshot, eval, checkpoint:** clone time and memory per state size; `eval` round-trip latency; checkpoint write and restore time per state size.
7. **Output:** `bench/run.sh --json` prints one JSON document with all results and the machine description (CPU model, compiler versions); `bench/RESULTS.md` holds a table from one reference run and a short reading of it. Benchmarks are not part of `make test`; `bench/run.sh --quick` (under 60 s) is.
8. **Findings become tickets.** For each overhead above the budgets below, file a follow-up ticket with the measurement and a concrete proposal (for example: safepoint strip-mining for counted loops, hoisting bounds checks out of loops with constant bounds, a compile cache keyed by `bundle_hash`). Do not implement optimizations in this ticket.
   - Budgets (targets, not gates): steady-state ≤ 1.5× the C reference on every workload; guard cost ≤ 50 ns; code-only patch submit-to-commit ≤ 5 ms excluding the C compiler; pause ≤ one tick period for states up to 1 MiB.

## Acceptance Criteria
- Validate that each timed workload reaches the same specified result as its reference before interpreting timing results. Check all workload rows and units in JSON output, including the longest tick gap across migration; timing budgets stay measurements per the existing quick-mode policy.
- `make bench` runs all benchmarks and prints the table; `bench/run.sh --json` emits valid JSON.
- `bench/RESULTS.md` contains measured numbers for every item above from a named machine, each compared with its budget.
- The quick mode runs in `make test` and fails only on errors, never on timing.
- Follow-up tickets exist for every exceeded budget (or the results show none was exceeded).

## Why this is a new ticket (design revision 2)
Revision 2 added run-time checks that revision 1 did not have (`DESIGN.md` §11 A2, A3): trapping arithmetic, safepoint polls, stack checks. They are what makes rollback sound, and they are not free. Their price has to be known rather than assumed, and the C-compiler latency in the patch path (expected to dominate) has to be visible to justify the Cranelift milestone.

## Log
- 2026-12-03T01:37:23Z [design-review] created
- 2026-12-03T01:47:05Z [design-review] updated
- 2026-12-03T05:07:02Z [design-review] updated
- 2026-12-03T05:26:12Z [design-review] updated
- 2026-12-03T05:26:12Z [design-review] note: Updated after the consistency audit of DESIGN.md (see DESIGN.md section 11, A23).
- 2026-12-03T05:30:23Z [design-review] updated
- 2026-12-03T05:30:23Z [design-review] note: Updated after the ticket-vs-design audit: dependencies, file ownership and cross-ticket interfaces made explicit (see DESIGN.md section 11, A23).
- 2026-12-03T16:20:26Z [codex] updated
- 2026-12-03T16:35:49Z [codex] updated
- 2026-12-04T01:39:37Z [codex] updated
- 2026-12-04T02:48:13Z [claude] claimed (ttl=2h)
- 2026-12-04T02:53:29Z [claude] heartbeat (ttl=2h)
- 2026-12-04T02:53:29Z [claude] note: Plan: bench/steady (C harness, workloads, private-header check variants, guard, clone) and bench/latency (standalone Rust tool: patch phases, pause, eval, checkpoint) built in parallel; bench/run.sh merges both into one JSON document validated by bench/report.py. Shared sized state: bench/programs/state.al.tmpl.
- 2026-12-04T03:16:08Z [claude] heartbeat (ttl=1h)
- 2026-12-04T03:17:39Z [claude] done: Implemented in 669e88a (bench/run.sh, bench/steady, bench/latency, bench/report.py, README, RESULTS with reference run); make test passes incl. bench --quick (~18 s). Budgets exceeded -> follow-ups tk-6d7506, tk-06326c, tk-c3bac3, tk-a6740c, tk-85eba6; pause budget met.
