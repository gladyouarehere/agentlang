---
id: tk-fbc78e
type: task
status: done
priority: high
title: Qualify v0.4.0 fixed-array extents on one integrated revision or record no-go
created_at: 2026-12-05T03:50:53Z
updated_at: 2026-12-05T05:04:18Z
created_by: codex
tags: v0.4, release
depends_on: tk-9e0f82, tk-272fbd
---

## Owned Files
`tests/verification/README.md`, `README.md`, `AGENTS.md`, `DESIGN.md` (release status only), `compiler/{Cargo.toml,Cargo.lock}` and `bench/latency/Cargo.lock` (product version only). Preserve past evidence, frozen fixtures and all ticket history.

## Contract
DESIGN.md §10.3 / A53. Verify that every integration SHA named by all predecessors is reachable on the same release branch. If preparing 0.4.0, bump the workspace and both affected lockfiles on the candidate before testing. Only call that exact candidate qualified with passing evidence. Runtime ABI 1, managed wire 2, same x86-64 Linux/glibc profile: no release claim just for closing tickets.

## Acceptance Criteria
Record SHAs, toolchain/host identities, actual operator/agent UIDs, counts and skips, baseline artifact digests, one-literal change, canonical new expression, unchanged old schema/source vs changed resize hashes, ordinary and sanitized outcomes, rollback and old-writer→candidate-reader restore. Run the existing authoring microbenchmark separately on this candidate; no absolute latency criterion. Record limitations, including newer source needing a newer compiler. Missing prerequisite, mismatched oracle, skipped isolation/upgrade or failing gate means a specific no-go, not a weakened test.

## Verification
Run both profiles of `make test-projects`, `make test-array-extents`, `make test-managed`; run `make test`, `make asan`, `make -C runtime check-compilers`, `python3 -B tests/verification/check_evidence.py` and the documented `bench/project_authoring.py` release invocation. Keep results and timing intervals separated from historical v0.2/v0.3 evidence. Do not assign v0.5 without a demonstrated use case.

## Log
- 2026-12-05T03:50:53Z [codex] created
- 2026-12-05T04:50:12Z [claude] claimed (ttl=2h)
- 2026-12-05T04:51:18Z [claude] heartbeat (ttl=3h)
- 2026-12-05T05:04:18Z [claude] done: v0.4.0 qualified. Candidate 7617a71 (0.4.0 bump), record in 014b860 on main. All predecessor SHAs are ancestors. Normal + ASan/UBSan: test-array-extents 14/14 each, test-projects 9/9 each, test-managed 257/257 each (operator UID 1000, agent UID 100000, array_extents 43 checks). make test: 451 cargo, e2e 8/8. make asan e2e 8/8. check-compilers ok. foreign_uid ok on 4 builds. check_evidence 0 unresolved. Separate project_authoring bench recorded (load 4.5). ABI 1, wire 2.
