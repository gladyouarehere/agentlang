---
id: tk-ccd1a2
type: task
status: done
priority: high
title: [v0.2 S2] Confine the entire managed verification and native-build job
created_at: 2026-12-04T19:54:04Z
updated_at: 2026-12-04T21:33:08Z
created_by: release-planning
model: openai-codex/gpt-6.2-astra
tags: v0.2, build-isolation
depends_on: tk-34b36b
---

## Goal
A submitted program cannot choose tools, consume unbounded scratch, inherit control endpoints or reach the operator store through the build path.

## Contract
`DESIGN.md` §8.5.1 and amendments A45–A47 are normative. Standalone v0.1 remains a trusted-client interface, not a fallback.

## Dependencies
`tk-34b36b`

## Owned Files
`compiler/crates/al-cli/src/managed_build.rs`, its `src/lib.rs` export, `tests/managed_build.rs` and managed sandbox fixtures. Keep bubblewrap a managed deployment prerequisite, not a runtime C dependency.

## Work
Use a fixed operator-selected bubblewrap/toolchain profile for worker, compiler, linker and qualification tools. Read-only trusted inputs; private size-limited scratch, no network/host-control/agent/admin FDs, no store/runtime/home mount, clean environment, byte/AS and whole-job wall bounds in §8.5.1. Return completed verified artifact and facts through a private bounded channel into operator storage. Kill/reap the whole job on failure. A missing namespace/tool/profile must refuse to build, never select an unconfined path.

## Acceptance
Build a real migration on the supported profile. A benign probe under that same launcher must not see the private store, delegated FDs or network access. Deterministically hit output/scratch/time ceilings (test-specific lower limits); afterward no child, partial published artifact or grant survives. Missing bwrap, failed isolation setup and failed symbol qualification all prevent submission.

## Verification
`make -C runtime all`; in `compiler/`: `cargo test --locked -p al-cli --test managed_build`. On release profile exercise real namespaces and production cc; explicitly distinguish unavailable deployment prerequisites from a passing isolation test.

## Log
- 2026-12-04T19:54:04Z [release-planning] created
- 2026-12-04T21:13:44Z [claude] claimed (ttl=2h)
- 2026-12-04T21:32:38Z [claude] note: API for tk-e8b7d7: al_cli::managed_build::{Profile, Limits, Job, run}. Profile::system(bwrap, runner, worker) = /usr toolchain, cc=/usr/bin/cc, PATH=/usr/bin; Limits::default() = 1 GiB AS, 64 MiB scratch tmpfs, 8 MiB reply, 10 s wall (validate refuses anything looser). run(profile, job, Some(dest), excluded) builds and publishes the bundle at dest (must not exist; temp sibling + fsync + renameat2 NOREPLACE); None = verify-only. excluded = store/runtime/home paths no toolchain root may overlap. Returns Built{facts, diagnostics, bundle} or Rejected{failure, diagnostics} (worker diagnostics retained).
- 2026-12-04T21:32:38Z [claude] note: Shared touch (declared): new 3-line bin compiler/crates/al-cli/src/bin/agentlang-build-job.rs (Cargo autodiscovery). It is the sandbox command: runs the worker, returns the bounded reply + bundle files over stdout (the only channel out, since /job is a private tmpfs). Error mapping (DESIGN 8.5.1 reasons only): bwrap missing/setup failed/runner never started/malformed stream = E_CC_FAILED isolation_unavailable; reply/stream/scratch(ENOSPC,EFBIG)/wall/worker-killed-by-signal = E_CC_FAILED build_limit with details.limit. Inherited FDs are marked CLOEXEC (close_range) before exec of bwrap: verified that without it an inherited agent fd is visible in the sandbox.
- 2026-12-04T21:32:38Z [claude] note: Prerequisite policy: tests/managed_build.rs FAILS on a host without working bwrap/user namespaces (deployment prerequisite, not a pass). AGENTLANG_MANAGED_SANDBOX_UNAVAILABLE=acknowledged turns that into an explicit 'UNAVAILABLE (not an isolation pass)' stderr line. Checked here with real namespaces + /usr/bin/cc (gcc 16.2.1), bubblewrap 0.13.1, debug and --release.
- 2026-12-04T21:33:08Z [claude] done: Implemented in a404664, integrated into main at ceb590d. Passing: make -C runtime all; make -C runtime test asan check-compilers; make test-compiler; cargo test --locked -p al-cli --test managed_build (8/8, debug and --release, real bwrap 0.13.1 namespaces + /usr/bin/cc). Follow-up flake filed: tk-ea1e5a.
