---
id: tk-f2c1f7
type: task
status: done
priority: high
title: [v0.2 S7] Qualify and document the integrated v0.2 release candidate
created_at: 2026-12-04T19:55:34Z
updated_at: 2026-12-04T23:55:57Z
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
- 2026-12-04T23:32:07Z [codex-s7] claimed (ttl=45m)
- 2026-12-04T23:34:00Z [codex-s7] note: For phase endpoints without changing the protocol, use opt-in compile-time timers around the existing supervisor build and host.patch calls (al-cli/Cargo.toml, managed_service.rs); reuse the operator launcher via one fixed benchmark selector. Default production builds have no timing code. Update the existing standalone benchmark lockfile for the workspace version.
- 2026-12-04T23:36:26Z [codex-s7] note: Candidate 75442a2d7ce569b330b258cbf5ca4236855b40e2 is based on 458ebba; all 13 S0–S6 integration commits are ancestors. make test-managed stopped at namespace preflight: newuidmap: Could not set caps; external Python reports NoNewPrivs:1. No single-UID fallback, no managed timing or release claim. Collecting independent qualification results.
- 2026-12-04T23:43:01Z [codex-s7] release: Not release-qualified; no main integration. Resume from pushed agent/s7-qualify: candidate 75442a2d7c, report and exact benchmark commands in 38f1c57090 (tests/verification/README.md). Passed make test (362 Cargo, 7/7 standalone E2E), make asan (7/7 E2E), GCC/Clang, isolated default-host foreign_uid, managed model (11 traces, 9 mutants), evidence (576 references), instrumented release build and standalone workload checks. Both make test-managed profiles and the latency driver failed before any scenario: newuidmap could not set caps; external child NoNewPrivs:1. Zero managed samples; no median/p95. Run both gates and all 21 fresh-store samples on a documented real two-principal worker before integrating, closing or handing off.
- 2026-12-04T23:44:08Z [claude-s7] claimed (ttl=2h)
- 2026-12-04T23:55:57Z [claude-s7] note: Qualified on 38f1c57 (code = candidate 75442a2), worker NoNewPrivs:0, operator UID 1000 / agent UID 100000. make test-managed: 169/169 ok with default and ASan hosts, 0 skipped. make test: 362 Cargo pass/0 fail/0 ignored, E2E 7/7. make asan pass (E2E 7/7), check-compilers pass. foreign_uid passed for all 4 host builds via unshare --map-users with real subordinate UID. managed_control.py pass (9/9 mutants, 11 traces). check_evidence 576 refs/0 unresolved. Demo run.sh exit 0.
- 2026-12-04T23:55:57Z [claude-s7] note: Latency, 21 cold fresh-store 1 MiB samples (bench/v0.2-managed-latency.json): build median 103.09 / p95 112.09 ms; host submit->commit 6.33 / 12.44 ms; agent round trip 117.13 / 127.94 ms. No new speed claim; host median is above the v0.1 5 ms goal (different endpoints). Report and operator handoff in tests/verification/README.md.
- 2026-12-04T23:55:57Z [claude-s7] done: Integrated in 87eda3d on main; managed gates (both hosts), make test, make asan, check-compilers, model, evidence and 21-sample latency run pass.
