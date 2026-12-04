---
id: tk-ccd1a2
type: task
status: open
priority: high
title: [v0.2 S2] Confine the entire managed verification and native-build job
created_at: 2026-12-04T19:54:04Z
updated_at: 2026-12-04T19:54:04Z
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
