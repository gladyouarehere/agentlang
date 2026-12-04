# v0.1 verification

This directory holds the v0.1 release audit. It records which test exercises each requirement of
[`DESIGN.md`](../../DESIGN.md); it adds no tests of its own.

| File | Content |
|---|---|
| [`coverage.md`](coverage.md) | The planned inventory (one row per testable behavior, with its oracle), followed by [Audit evidence](coverage.md#audit-evidence): the named tests per row, their status and the gap tickets. |
| [`check_evidence.py`](check_evidence.py) | Checks that every test cited in the evidence section exists (Rust `fn`, C function, Python `def`, e2e script or case, corpus fixture) and counts rows per status. |

Language rules are delegated to the [conformance corpus](../conformance/README.md); its
fixtures count through the tests that consume them (`al-syntax/tests/conformance.rs`,
`al-check/tests/conformance.rs`, `al-check/tests/patch_checks.rs`,
`al-codegen-c/tests/conformance.rs` and `tests/e2e/conformance/`).

## Re-running the audit

1. Start from a clean checkout and build nothing in advance.
2. Run the suites in this order, keeping each log:
   ```sh
   make -C runtime test asan check-compilers
   (cd compiler && cargo test --workspace --locked --no-fail-fast)
   make test
   make asan
   ./bench/run.sh            # full benchmark; ./bench/run.sh --json for the raw document
   ```
   Build the runtime first: on a checkout where it has not been built, 7 live tests in
   `al-cli/tests/cli.rs` fail with `E_HOST_NOT_FOUND`, and without `--no-fail-fast` cargo stops
   at the first failing test binary (`tk-7a1ff7` documents the order in AGENTS.md).
3. Check that the logs show real executions, not skips: each runtime build prints
   `production host profile: qualified` (otherwise the production host refuses cells and the
   live CLI tests and e2e suites skip); `tests/e2e/run.sh` ends with `0 skipped`; the cargo
   output has no `skipped:` notices from the live tests.
4. `python3 tests/verification/check_evidence.py` must report 0 unresolved references.
5. For each row whose cited tests changed, update the evidence table; when a gap ticket is
   done, move the variant out of "Missing" and cite the new test.

## Run record

**2026-12-04, commit `79ec382`**, clean linked worktree, by `tk-b23522`.

Platform: Linux 7.2.15 x86_64, Intel Core Ultra 7 255H (16 cores); gcc 16.2.1, clang 23.1.3,
rustc/cargo 1.100.1, Python 3.14.8.

| Command | Result | What ran |
|---|---|---|
| `cargo test --workspace --locked` before the runtime was built | **failed** (exit 101) | `al-cli --test cli`: 20 passed, 7 failed with `E_HOST_NOT_FOUND`; cargo stopped there. An ordering requirement, not a code defect (see step 2). |
| `make -C runtime test asan check-compilers` | pass (135 s) | 12 C test programs, platform manifest comparison and 10 qualification unit tests, in each of the normal, ASan/UBSan, gcc and clang builds; the production host profile was qualified in all four. One case skipped by design: `rpc: SKIP foreign-uid connection test: switching to a second uid needs root`. |
| `cargo test --workspace --locked --no-fail-fast` (runtime built) | pass | 31 test binaries, 214 tests, 0 failed, 0 ignored. |
| `make test` | pass (385 s) | Runtime suite, cargo workspace (214 passed), `tests/e2e/run.sh`: 7 suites passed, 0 failed, 0 skipped — `apply`, `conformance` (89 `run/` and 46 `patch/` cases against the live host), `counter`, `live_sim`, `proofs` (proofs 1–10), `repl`, `store`; `tests/model/patch_queue.py` (A: 11 and 16 states; AB: 258; ABR: 4,202 states, 458 terminal histories, 35 result combinations, serial oracle agreed); `bench/run.sh --quick` correct results for all workloads. |
| `make asan` | pass (122 s) | ASan/UBSan runtime suite, then the same 7 e2e suites against `runtime/build/asan/agentlang-host`: 7 passed, 0 skipped. |
| `./bench/run.sh` | pass (141 s; timings never fail a run) | All five workloads reached their C reference result on both compilers. Results below. |

The e2e runner propagates a failing sub-suite: `al-cli/tests/cli.rs::e2e_runner_with_zero_trivial_and_failing_suites`
runs `tests/e2e/run.sh` over an empty directory (exit 0), the self-test counter suite and a
directory with a failing suite (`FAIL b-broken (exit 1)`, runner exit 1) and checks that the
suites' temporary directories are removed. Each suite stops only the hosts in its private
runtime directory (`tests/e2e/lib/common.sh`, `e2e_cleanup`).

**Benchmarks** (debug `agentlang`, so compile times are higher than the release build of
`bench/RESULTS.md`). Steady state, checked vs C `-O2` (budget 1.5×): arith 1.50 (gcc) / 2.03
(clang); particles 2.90 / 5.62; calls 4.02 / 3.02; arrays 1.23 / 1.16; matrix 2.57 / 1.96.
Guard cost 68.1 ns (gcc) / 65.1 ns (clang) per guarded call, budget 50 ns. Code-only patch
submit-to-commit median 0.36 ms at 1 KiB, 0.81 ms at 1 MiB, 80.75 ms at 100 MiB (budget 5 ms).
Longest tick gap across a patch at 16 ms ticks: at most 16.54 ms up to 1 MiB, 66–75 ms at
100 MiB with a snapshot or migration. Snapshot clone 0.57 ms at 1 MiB, 66 ms at 100 MiB.
Checkpoint at 100 MiB: write 710 ms, restore 833 ms. `eval` round trip 85 ms through the CLI,
0.05 ms in the host.

Exceeded budgets and their tickets: `matrix` → `tk-6d7506`; `particles` → `tk-06326c`;
`calls` and `arith` with clang → `tk-c3bac3`; code-only submit-to-commit at 100 MiB →
`tk-85eba6`; guard cost, which `bench/RESULTS.md` reports as met after `tk-a6740c` → `tk-8c305e`.
A budget is a measurement, not a correctness result. `tk-06326c` and `tk-85eba6` were closed
after this run (`f27a630`); their new measurements are in `bench/RESULTS.md`, and the next run
record replaces the numbers above.
