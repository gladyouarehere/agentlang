---
id: tk-f2c1f7
type: task
status: open
priority: high
title: [v0.2 S7] Qualify and document the integrated v0.2 release candidate
created_at: 2026-12-04T19:55:34Z
updated_at: 2026-12-04T19:55:34Z
created_by: release-planning
model: openai-codex/gpt-6.2-astra
tags: v0.2, release
depends_on: tk-76f647
---

## Goal
Gate a real v0.2 release on one integrated revision, retained v0.1 behavior and measured end-user latency, not on ticket status alone.

## Contract
`DESIGN.md` §8.5.1 and amendments A45–A47 are normative. Standalone v0.1 remains a trusted-client interface, not a fallback.

## Dependencies
`tk-76f647`

## Owned Files
`tests/verification/README.md` and managed evidence, `bench/` scoped managed latency driver/results, and version/package metadata in `compiler/Cargo.toml`/`Cargo.lock` plus documented release identifiers as needed. Do not advance the ABI or rewrite historical v0.1 measurements.

## Work
Confirm every v0.2 prerequisite commit is reachable from the candidate and the working tree is clean. On that same tree run managed positive/negative/durability gates plus qualified compiler/runtime/standalone regressions. Benchmark without competing builds: identical fresh base/input, capture at least 21 real cold managed patch samples on 1 MiB state, record compiler job, host submit→commit, total agent round trip and sample method/profile. Report median and p95, distinguish clock/phase endpoints and cache state; keep source/host/restart correctness as gates, no new speed claim. Bump product version to 0.2.0 in the candidate, not runtime ABI 1, and publish an operator handoff only after qualification.

## Acceptance
Report exact tested commit, platform/toolchain, distinct UIDs, zero skipped required proofs, counts, raw timings and separate §7.8 fault-injection vs actual hardware limits. A skipped or failing blocker prevents release, and must be fixed/requalified rather than marked done. Secure mode and legacy trusted mode must both pass; no claim of general native sandboxing, desktop support or sub-15 ms builds.

## Verification
On the integrated candidate: `make test-managed`, `make test`, `make asan`, `make -C runtime check-compilers`, `python3 tests/model/managed_control.py`, `python3 tests/verification/check_evidence.py` and the scoped managed latency driver. Publish only verified evidence; do not infer a release from predecessor status.

## Log
- 2026-12-04T19:55:34Z [release-planning] created
