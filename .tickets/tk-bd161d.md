---
id: tk-bd161d
type: bug
status: done
priority: high
title: make test fails: bench/latency/Cargo.lock is stale after serde_stacker/stacker were added to the compiler crates
created_at: 2026-12-04T18:05:11Z
updated_at: 2026-12-04T18:07:53Z
created_by: claude
model: claude-opus-5-5
tags: build, bench
depends_on:
---

## Symptom
`make test` ends with `./bench/run.sh --quick` -> `error: cannot update the lock file bench/latency/Cargo.lock because --locked was passed` (Makefile:43 bench, exit 101). All compiler, runtime, conformance and E2E stages before it pass.

## Cause
bench/latency depends on the compiler crates by path. The deep-IR stack change (tk-665e4d) added serde_stacker -> stacker -> psm/cc/... to a compiler crate and updated compiler/Cargo.lock but not bench/latency/Cargo.lock. `cargo metadata --offline` in bench/latency adds serde_stacker, stacker, psm, cc, shlex, find-msvc-tools, ar_archive_writer, object, windows-sys, windows-link.

## Fix
In bench/latency run `cargo generate-lockfile --offline` (or `cargo update -w --offline`), pinning the same versions as compiler/Cargo.lock; commit the lock file. Consider a check that both lock files agree on shared packages.

## Acceptance
`make test` passes through the bench stage; `cd bench/latency && cargo metadata --locked` succeeds.

## Log
- 2026-12-04T18:05:11Z [claude] created
- 2026-12-04T18:05:39Z [codex] claimed (ttl=20m, pid=3183542)
- 2026-12-04T18:07:53Z [codex] done: Fixed in 69aee56f51. cargo metadata --locked and make bench BENCH_ARGS=--quick passed; all 31 registry packages match compiler/Cargo.lock.
