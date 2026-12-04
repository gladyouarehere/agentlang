# v0.1 verification

This directory holds the v0.1 release audit. It records which test exercises each requirement of
[`DESIGN.md`](../../DESIGN.md); it adds no tests of its own.

| File | Content |
|---|---|
| [`coverage.md`](coverage.md) | The planned inventory (one row per testable behavior, with its oracle), followed by [Audit evidence](coverage.md#audit-evidence): the named tests per row, their status and the gap tickets. |
| [`check_evidence.py`](check_evidence.py) | Checks that every test cited in the evidence section exists (Rust `fn`, C function, Python `def`, e2e script or case, corpus fixture), that every planned case key has exactly one evidence row, that the status line at the top of `coverage.md` matches the rows, and that every `E_`, `W_` and `TRAP_` name of DESIGN.md appears in a test source. It prints the rows per status. |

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
   Build the runtime first: on a checkout where it has not been built, the live tests in
   `al-cli/tests/cli.rs` fail with `E_HOST_NOT_FOUND`, and without `--no-fail-fast` cargo stops
   at the first failing test binary (AGENTS.md gives the order).
3. Check that the logs show real executions, not skips:
   - each runtime build prints `production host profile: qualified` (otherwise the production
     host refuses cells, and the live CLI tests and e2e suites skip);
   - `tests/e2e/run.sh` ends with `e2e: 7 passed, 0 failed, 0 skipped` (an empty suite
     directory also exits 0, so check the count);
   - the live cargo tests print their `skipped:` note into captured output, which cargo hides
     for a passing test, so rerun with `--show-output` and expect no match:
     ```sh
     (cd compiler && cargo test --workspace --locked --no-fail-fast -- --show-output) 2>&1 | grep -c 'skipped:'
     ```
   - the only expected runtime skip is `rpc: SKIP foreign-uid connection test` for a runner
     without root (`tk-1c42fc` owns the root branch).
4. `python3 tests/verification/check_evidence.py` must exit 0: no unresolved reference, no key
   mismatch, no name without a test mention.
5. For each row whose cited tests changed, update the evidence table and the status line; when
   a gap ticket is done, move the variant out of "Missing" and cite the new test.

## Run record

**2026-12-04, commit `70bd8f8`** (second pass, by `tk-b23522`), in a clean linked worktree: no
untracked, modified or ignored file before the run. The first-pass record, at `79ec382`, is in
the history of this file.

Platform: Linux 7.2.15 x86_64, Intel Core Ultra 7 255H (16 cores); gcc 16.2.1, clang 23.1.3,
rustc/cargo 1.100.1, Python 3.14.8, GNU Make 4.4.1.

| Command | Result | What ran |
|---|---|---|
| `make -C runtime test asan check-compilers` | pass (145 s) | 13 C test programs plus `test_abi_portable`, the standalone header TU, the platform manifest comparison and 16 qualification unit tests, in each of the normal, ASan/UBSan, gcc and clang builds. The production host profile was qualified in all four. One case skipped by design in each build: `rpc: SKIP foreign-uid connection test: switching to a second uid needs root`. |
| `cargo test --workspace --locked --no-fail-fast` | pass (77 s) | 29 test binaries and 4 doc-test runs: 258 passed, 0 failed, 0 ignored. The rerun with `-- --show-output` gave the same 258 and no `skipped:` line; `al-check/tests/conformance.rs::annotated_corpus` printed `0 cases listed as UNSPECIFIED`. |
| `make test` | pass (179 s) | Runtime suite and cargo workspace, then `tests/e2e/run.sh`: `e2e: 7 passed, 0 failed, 0 skipped` — `apply`, `conformance` (all 95 `run/` and 46 `patch/` fixtures against the live host; a skip would have marked the whole suite skipped), `counter`, `live_sim` (proof 2), `proofs` (proofs 1 and 3–10), `repl`, `store`. `tests/model/patch_queue.py`: A 11 and 16 states; AB 258 states, 35 terminal histories; ABR 4,202 states, 458 terminal histories, 35 result combinations. `bench/run.sh --quick`: every workload reached its reference result. |
| `make asan` | pass (104 s) | ASan/UBSan runtime suite, then the same 7 e2e suites against `runtime/build/asan/agentlang-host` (profile qualified): 7 passed, 0 failed, 0 skipped. |
| `./bench/run.sh` | pass (106 s; timings never fail a run) | All five workloads reached their C reference result on both compilers. Results below. |

The e2e runner propagates a failing sub-suite: `al-cli/tests/cli.rs::e2e_runner_with_zero_trivial_and_failing_suites`
runs `tests/e2e/run.sh` over an empty directory (exit 0), the self-test counter suite and a
directory with a failing suite (`FAIL b-broken (exit 1)`, runner exit 1) and checks that the
suites' temporary directories are removed. Each suite stops only the hosts in its private
runtime directory (`tests/e2e/lib/common.sh`, `e2e_cleanup`). This pass repeated the check by
hand with `E2E_SUITES_DIR` set to a directory holding a passing suite, one that exits 3 and one
that exits 77: the runner printed `PASS a-ok`, `FAIL b-broken (exit 3)` with the suite's stderr,
`SKIP c-skip (...)` and `e2e: 1 passed, 1 failed, 1 skipped`, and exited 1.

**Benchmarks** (debug `agentlang`, so compile times are higher than in the release build of
`bench/RESULTS.md`). Steady state, checked vs C `-O2` (budget 1.5×): arith 1.09 (gcc) / 1.73
(clang); particles 0.76 / 1.57; calls 4.03 / 1.81; arrays 1.25 / 1.19; matrix 1.40 / 1.00.
Guard cost 203 (gcc) / 201 (clang) cycles per guarded call, 39.8 / 39.4 ns at the 5,100 MHz
maximum clock (budget 50 ns; measured 65.5 / 62.8 ns at 3.1 / 3.2 GHz). Code-only patch
submit-to-commit median 0.45 ms at 1 KiB, 0.63 ms at 1 MiB, 46.77 ms at 100 MiB (budget 5 ms).
Longest tick gap across a patch at 16 ms ticks: at most 16.32 ms up to 1 MiB; at 100 MiB
33–49 ms with a snapshot or migration, 16.14 ms without. Snapshot clone 0.55 ms at 1 MiB,
32.65 ms at 100 MiB. Checkpoint at 100 MiB: write 619 ms, restore 666 ms. `eval` round trip
80.6 ms through the CLI, 0.14 ms in the host.

Budgets missed in this run: `arith` and `particles` with clang, `calls` with both compilers,
and code-only submit-to-commit at 100 MiB. The performance tickets for them (`tk-c3bac3`,
`tk-06326c`, `tk-85eba6`, `tk-6d7506`, `tk-8c305e`) are closed, and `bench/RESULTS.md` records
the misses that remain. A budget is a measurement, not a correctness result, so the audit files
no new ticket for them.
