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
   (cd compiler && cargo test --workspace --locked --no-fail-fast -- --show-output)
   make test
   make asan
   ./bench/run.sh --json     # full workloads; keep stdout for measurements, stderr for progress
   ```
   Build the runtime first: on a checkout where it has not been built, the live tests in
   `al-cli/tests/cli.rs` fail with `E_HOST_NOT_FOUND`, and without `--no-fail-fast` cargo stops
   at the first failing test binary (AGENTS.md gives the order).
3. Check that the logs show real executions, not skips:
   - each runtime build prints `production host profile: qualified` (otherwise the production
     host refuses cells, and the live CLI tests and e2e suites skip);
   - `tests/e2e/run.sh` ends with `e2e: 7 passed, 0 failed, 0 skipped` (an empty suite
     directory also exits 0, so check the count);
   - the Cargo log must contain `0 cases listed as UNSPECIFIED`, no ignored tests and no
     `skipped:` note. `--show-output` exposes early returns from otherwise passing live tests;
   - an unprivileged runtime run skips `foreign_uid`. To exercise that branch separately, run
     `AL_TEST_RPC_ONLY=foreign_uid AGENTLANG_HOST_QUALIFIED=1 AGENTLANG_BUILD_DIR="$PWD/build" build/tests/test_rpc`
     from `runtime/` as root **inside an isolated container**. Use the same qualified build,
     loader, libc and libm; a different build ID must be refused, not bypassed. Require
     `rpc: foreign_uid ok` **without** a `SKIP` line.
4. `python3 tests/verification/check_evidence.py` must exit 0: no unresolved reference, no key
   mismatch, no name without a test mention.
5. For each row whose cited tests changed, update the evidence table and the status line; when
   a missing variant is fixed, cite the assertion and run it before changing the status.

## Run record

**2026-12-04, `aa37689` (tk-b23522).** Clean linked checkout, no prior build artifacts. The initial run at `3a55a4f` also passed; source inspection exposed gaps that passing suites could not detect. This record is the repeat after integrating the checker fix and the ABI, host and RPC regressions.

Linux 7.2.15 x86-64, Intel Core Ultra 7 255H (16 logical CPUs); GCC 16.2.1, Clang 23.1.3, rustc/Cargo 1.100.1, Python 3.14.8, GNU Make 4.4.1.

| Command | Result | Observed evidence |
|---|---|---|
| `make -C runtime test asan check-compilers` | pass (235 s) | All four production host profiles qualified. Each build ran 13 C test programs, the portable ABI variant, standalone header and include checks, manifest comparison and 16 qualification tests. Each ran all five model replays. Only the foreign-UID case skipped as non-root. |
| `AL_TEST_RPC_ONLY=foreign_uid … build/tests/test_rpc` | pass | Isolated root container, same qualified production host, loader, libc and libm: `rpc: foreign_uid ok`, no skip. Two foreign clients were refused; the same-UID ping still worked. |
| `cargo test --workspace --locked --no-fail-fast -- --show-output` in `compiler/` | pass (116 s) | 30 binaries and 4 doc-test runs; 279 passed, 0 failed, 0 ignored, no `skipped:` note. `annotated_corpus` reported `0 cases listed as UNSPECIFIED`. |
| `make test` | pass (221 s) | Runtime and compiler, E2E, bounded model and quick benchmark. E2E: **7 passed, 0 failed, 0 skipped**: `apply`, `conformance` (95 run + 46 patch cases), `counter`, `live_sim` (handle-preserving migration), `proofs` (including competing writers), `repl`, `store` (including restart and next handle). |
| `make asan` | pass (131 s) | ASan/UBSan runtime and all seven E2E suites against the qualified sanitizer host; 0 failed, 0 skipped in E2E. |
| `./bench/run.sh --json` | pass (137 s) | Full mode; all five workloads matched the C reference on both compilers. Timing budgets are measurements, not pass/fail gates. |

**Failure propagation.** The passing Cargo case `e2e_runner_with_zero_trivial_and_failing_suites` injects a failing child into the actual runner, checks `FAIL b-broken (exit 1)` and runner exit 1, and verifies cleanup. An empty suite directory returns 0; that result was not counted as discovery.

**Bounded model.** One writer: 11 reachable states without failures, 16 with failures. Two writers: 258 states / 35 terminal histories. Two writers and a reader: 4,202 states / 458 terminal histories / 35 result combinations. The separate serial oracle checks this finite model; all five named schedules also ran over real RPC. This is not a proof for arbitrary client counts.

### Normal benchmark

Ratios below compare checked code to C `-O2`; the steady-state budget is 1.5×. The latency driver used its release profile and the CLI its workspace debug build.

| Workload | GCC: checked / C | Clang: checked / C |
|---|---:|---:|
| arith | 1.07× | 1.72× |
| particles | 0.80× | 1.74× |
| calls | 3.79× | 1.81× |
| arrays | 1.22× | 1.20× |
| matrix | 1.30× | 1.00× |

Full patch latency, milliseconds (median / p95):

| Patch | State | Verify | Generate | C compile | Submit to commit | Total |
|---|---:|---:|---:|---:|---:|---:|
| code only | 1KiB | 0.85 / 1.05 | 1.85 / 2.14 | 103.25 / 110.51 | 0.32 / 0.71 | 106.24 / 113.79 |
| migrating | 1KiB | 0.95 / 1.14 | 1.93 / 2.07 | 122.91 / 126.10 | 0.61 / 0.93 | 126.61 / 130.65 |
| code only | 1MiB | 0.92 / 0.97 | 1.93 / 1.98 | 108.21 / 115.92 | 0.98 / 1.24 | 111.95 / 119.74 |
| migrating | 1MiB | 1.12 / 1.24 | 2.31 / 2.50 | 142.83 / 152.96 | 1.48 / 2.15 | 147.69 / 158.00 |
| code only | 100MiB | 0.95 / 1.10 | 2.07 / 2.31 | 127.89 / 135.88 | 20.21 / 22.39 | 151.82 / 161.39 |
| migrating | 100MiB | 1.35 / 1.48 | 2.72 / 3.17 | 166.49 / 181.81 | 27.59 / 30.53 | 198.75 / 216.85 |

| State | Longest tick gap, full / none (code only, no probation) | Median clone (bytes / ms) | Median checkpoint write / restore |
|---|---:|---:|---:|
| 1KiB | 16.11 / 16.14 ms | 1,216 / 0.003 | 1.70 / 4.42 ms |
| 1MiB | 16.16 / 16.21 ms | 1,179,712 / 0.628 | 10.77 / 13.56 ms |
| 100MiB | 26.57 / 16.34 ms | 150,995,008 / 14.627 | 863.22 / 764.76 ms |

The 1.5× steady-state budget was missed by `calls` on both compilers and by `arith` and `particles` on Clang. A code-only 100 MiB patch also exceeded the 5 ms submit-to-commit budget (20.21 ms median). These are measured misses, not missing coverage.

Guard cost (GCC / Clang): 203 / 201 cycles per call, equivalent to 39.9 / 39.4 ns at the 5.1 GHz maximum clock used for the 50 ns budget. At the observed clocks the measured costs were 78.7 / 71.8 ns. Median eval round trip: 105.58 ms through the CLI, 0.11 ms in the host.
