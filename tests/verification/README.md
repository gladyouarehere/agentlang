# Release verification

## v0.2.0 candidate — not qualified

Tested `75442a2d7ce569b330b258cbf5ca4236855b40e2` from a clean linked checkout. All 13 S0–S6 integration commits are ancestors. Product version 0.2.0; runtime ABI remains 1. Platform: x86-64 Linux 7.2.15, Core Ultra 7 255H, glibc 2.44, GCC 16.2.1, Clang 23.1.3, Rust/Cargo 1.100.1, Python 3.14.8.

| Candidate check | Observed result |
|---|---|
| `make test` | 362 Cargo tests passed, 0 failed or ignored; standalone E2E 7/7 without skips. Queue model, 11 benchmark report tests and quick benchmark passed. |
| `make asan`; `make -C runtime check-compilers` | Passed. Default, sanitizer, GCC and Clang hosts had qualified production profiles. Sanitizer standalone E2E 7/7. Non-root runtime suites skipped the standalone foreign-UID test; that case passed separately with the default production binary in a network-isolated root container without a skip. |
| `python3 tests/model/managed_control.py` | 240,078 / 7,208 / 21,735 states (all / repair / grant); nine injected bugs caught, 11 replay traces matched. |
| `python3 tests/verification/check_evidence.py` | 576 references, none unresolved; 99 planned keys, none mismatched. |
| `make test-managed`, default and sanitizer hosts | **Blocked, 0 scenario checks on each.** The launcher's `newuidmap` failed with `Could not set caps`; child processes had `NoNewPrivs: 1`. The configured operator UID 1000 and subordinate UID 100000 did not run the scenarios. |
| [Cold managed latency driver](../../bench/managed_latency.py) | Instrumented release build passed; same namespace preflight blocked the driver. **0/21 samples; no median or p95.** |

Resume on the [documented two-principal operator setup](../../examples/managed-counter/README.md#prerequisites). Run [both managed gates](../e2e/managed/README.md) on the candidate. Then run the benchmark with no competing tests or builds:

```sh
cargo build --manifest-path compiler/Cargo.toml --release --locked --workspace --features al-cli/bench-managed
AGENTLANG_BIN_DIR="$PWD/compiler/target/release" examples/managed-counter/run.sh --bench-managed
```

Each sample starts a fresh store, daemon and host with the same seed, patch, base and nonce. The arena holds 32,768 × 32 bytes (1 MiB occupied payload, excluding arena metadata). No candidate bundle or receipt is reused; OS page caches are not flushed. The supervisor's monotonic clock brackets the confined compiler job through bundle publication and, separately, the private host patch request through its commit reply. The launcher's monotonic clock brackets the agent CLI invocation through the decoded receipt, including process startup and ledger work. Seed creation and post-commit source, state, receipt and restart checks are outside the timed interval. The last JSON line of a successful run contains all 21 triplets in nanoseconds, medians and nearest-rank p95s.

Do not substitute standalone measurements or earlier managed runs for this candidate's missing proofs. Journal fault injection and process restarts test §7.8 recovery, not physical power loss; the managed fixture store is tmpfs. No operator release handoff until the gates and timing run pass.

## Historical v0.1 audit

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

### Integrated v0.1 handoff to v0.2

**Functional baseline: `b0ce866416457ebf64189d9eb254c33cc9fbfde3`, on the qualified x86-64 Linux/glibc host.** The previous candidate and the completed unsigned-add, snapshot-rollback and parallel compiler-test changes were not all on `main`. This run tested them together with the [new regression cases](coverage.md#integrated-handoff-regressions). No v0.2 features or design exceptions were added.

| Check on that tree | Observed result |
|---|---|
| `make -C runtime test`, `asan`, `check-compilers` | All four production host builds qualified: default `cc`, ASan/UBSan, GCC and Clang. Each ran 14 C binaries and 22 qualification checks. The non-root runs skipped the foreign-UID case; a separate network-isolated root container ran that case on the same production host without a skip. |
| `RUST_TEST_THREADS=3 cargo test --workspace --locked --no-fail-fast -- --show-output` in `compiler/` | 304 passed, 0 failed, 0 ignored; 30 test binaries and four doc-test groups. The annotated corpus listed zero `UNSPECIFIED` cases. |
| `tests/e2e/run.sh`, then with `AGENTLANG_HOST` set to the sanitizer host | Both: 7 passed, 0 failed, 0 skipped. Includes live edits, migration, rollback, the debugger loop and store-backed restart. |
| `python3 tests/model/patch_queue.py`; `python3 -B -m unittest discover -s bench -p test_report.py` | Bounded two-writer/one-reader model: 4,202 states, 458 terminal histories, 35 result combinations. All 11 benchmark report tests passed. |

#### Benchmark without competing audit work

[Raw full run](../../bench/v0.1-release-audit.json), release CLI, 90 s, after all builds and tests. Steady-state and guard samples were pinned to CPU 5 of the Core Ultra 7 255H, on AC with `intel_pstate`, `powersave` and `performance` EPP. No other audit agents, tests or separate builds ran during measurement; this was not an OS-isolated CPU. One-minute system load was 3.71 just after the build and 1.87 at the end.

| Workload, checked time / C `-O2` (21 samples) | GCC 16.2.1 | Clang 23.1.3 |
|---|---:|---:|
| `arith` | 1.06× | 1.47× |
| `particles` | 0.86× | 1.38× |
| `calls` | **3.83×** | **1.80×** |
| `arrays` | 1.09× | 1.12× |
| `matrix` | 1.42× | 1.03× |

All ten workload/compiler results matched C. Only recursive `calls` missed 1.5×. The unchecked Clang `particles` control still took 1.23× C time, so removing checks does not generally make generated code as fast as hand-written C.

Unlike the previous battery run, the guard reference conditions were met. Nine batches of one million empty guarded calls per compiler gave median thread CPU costs of **59.92 ns (GCC) and 55.82 ns (Clang)**. Both missed 50 ns; maximum-clock projections do not change that result.

| State | Code-only host submit → commit, median | Total including compilation, median |
|---|---:|---:|
| 1 KiB | 0.458 ms | 87.62 ms |
| 1 MiB | 0.979 ms | 90.17 ms |
| 100 MiB | 50.929 ms | 141.72 ms |

Both scored host submissions met 5 ms. The worst additional pause among all scored cases was 1.187 ms against a 16 ms period. At 100 MiB the full-snapshot, zero-probation code patch added 70.69 ms in the worst sample; this size is outside both budgets. Timings are goals, not functional gates.

This qualifies neither untrusted native clients nor other architectures, arbitrary concurrency or real power-loss recovery. Store failure injection and restart are executable tests, not a physical power-cut experiment.

### Release candidate (`tk-f32a0c`)

**Decision: ready as the v0.1 functional baseline on the qualified host profile, at `5fbf9f393f4c8860aecc597be226c442853dc276` only.** Clean linked worktree, no prebuilt runtime or compiler. All 50 prerequisites are included; the replacement-state quota fix (`tk-254058`, original `e68cc15262`) was still on a topic branch and was integrated before the run. The two preliminary checkouts without all prerequisites were excluded.

Linux 7.2.15 x86-64, Intel Core Ultra 7 255H (16 logical CPUs), glibc 2.44, GCC 16.2.1, Clang 23.1.3, Rust/Cargo 1.100.1, Python 3.14.8, GNU Make 4.4.1.

| Command | Observed result and comparison with `aa37689` |
|---|---|
| `make -C runtime test asan check-compilers` | Passed. Four build directories qualified the production host: `cc` and GCC `6761441e9f2e`, ASan/UBSan `f42987976df5`, Clang `81f3ea768bab`. Each ran 14 C binaries (including portable ABI), 49 host cases, 39 store cases, 32 RPC cases with five queue replays, and 22 qualification checks (previously 16). Each skipped only foreign UID, independently covered below. |
| `AL_TEST_RPC_ONLY=foreign_uid AGENTLANG_HOST_QUALIFIED=1 …/test_rpc` | Passed without skip in a network-isolated root container with the **same** qualified `cc` binary, loader, libc and libm mounted read-only and an executable private `/tmp`. Two other-UID connections were refused before sending a request; the same-UID ping still worked. |
| `cd compiler && cargo test --workspace --locked --no-fail-fast -- --show-output --test-threads=1` | 302 passed (previously 279), 0 failed, 0 ignored or filtered, no early live-test skip, 30 binaries and four doc-test runs. Zero `UNSPECIFIED` fixtures; native corpus ran with both compilers at `-O0` and `-O2` plus sanitizers. |
| `./tests/e2e/run.sh` and `AGENTLANG_HOST="$PWD/runtime/build/asan/agentlang-host" ./tests/e2e/run.sh` | Each: 7 passed, 0 failed, 0 skipped. The conformance suite covered all 97 run + 47 patch cases (previously 95 + 46) with each host. |
| `python3 tests/model/patch_queue.py` | Passed, unchanged counts: single writer 11/16 states without/with failures, two writers 258 states / 35 terminal histories, two writers and a reader 4,202 states / 458 terminal histories / 35 result combinations. |
| `python3 -B -m unittest discover -s bench -p test_report.py`; `BENCH_CPU=5 ./bench/run.sh --json` | Nine report tests passed. Full benchmark ran serially after the functional suites; all ten workload/compiler results matched the C references. Timing results below are not release gates. |

[Executable postconditions](coverage.md#release-candidate-postconditions) trace ownership through native execution and distinguish a refused publication, a failed probation rollback, a synced commit and an unknown outcome at the CLI. The reference checker verifies that cited tests and inventory rows exist; it does not exercise those postconditions.

**Limits.** This does not qualify other architectures, libc builds or instrumentation, prove arbitrary client counts, or reproduce an electrical power loss. Fault injection exercises the store in-process; the CLI observes scripted uncertain replies, not the same injected I/O failure passing through an external production host. Cargo was serial; it does not qualify parallel test-runner timing (see `tk-1872a1`).

#### Full benchmark

Checked / C `-O2` ratios (target ≤1.5×):

| Workload | GCC | Clang |
|---|---:|---:|
| arith | 1.08× | **1.76×** |
| particles | 0.86× | 1.35× |
| calls | **3.72×** | **1.81×** |
| arrays | 1.25× | 1.20× |
| matrix | 1.42× | 1.02× |

| State | Code-only submit median | Code-only total median / p95 | Migrating total median / p95 | Longest tick gap, full / none (zero probation) | Clone median | Checkpoint / restore medians |
|---|---:|---:|---:|---:|---:|---:|
| 1 KiB | 0.74 ms | 84.47 / 90.81 ms | 93.21 / 101.10 ms | 16.28 / 16.15 ms | 0.002 ms | 2.37 / 5.69 ms |
| 1 MiB | 0.77 ms | 88.43 / 95.43 ms | 101.11 / 104.39 ms | 16.47 / 16.11 ms | 0.474 ms | 9.62 / 10.39 ms |
| 100 MiB | 50.11 ms | 139.78 / 144.55 ms | 144.03 / 156.45 ms | 46.66 / 16.25 ms | 44.32 ms | 547.33 / 661.42 ms |

Both scored code-only submissions met 5 ms, and all scored pause cases stayed within budget. The 100 MiB numbers are observations outside those budgets. Median eval took 84.66 ms through the CLI and 0.059 ms in the host. Guard median thread CPU cost was 56.62 ns (GCC) and 53.19 ns (Clang). The selected reference core (CPU 5) was on battery (`ac_online=0`), so the guard's AC-reference 50 ns budget was **not scored**, rather than passed or failed.

### Previous audit (`tk-b23522`)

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
