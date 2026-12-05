---
id: tk-fbc78e
type: task
status: open
priority: high
title: Qualify v0.4.0 fixed-array extents on one integrated revision or record no-go
created_at: 2026-12-05T03:50:53Z
updated_at: 2026-12-05T03:50:53Z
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
