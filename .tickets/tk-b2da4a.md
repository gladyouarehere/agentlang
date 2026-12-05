---
id: tk-b2da4a
type: task
status: open
priority: high
title: Qualify one integrated v0.5.0 handoff candidate or record no-go
created_at: 2026-12-05T05:56:27Z
updated_at: 2026-12-05T06:01:09Z
created_by: codex
model: openai-codex/gpt-6.2-astra
tags: v0.5
depends_on: tk-ac2246, tk-849a13
---

Release decision for DESIGN.md §10.4 only. A complete queue, green unit tests or a pushed topic branch are not a release.

## Owned Files
`compiler/Cargo.toml`, `compiler/Cargo.lock`, `bench/latency/Cargo.lock` (product version only); `tests/verification/{README.md,coverage.md}`, status/queue text in `README.md`, `DESIGN.md`, `AGENTS.md`. Do not rewrite earlier qualification evidence or fixtures; no ABI, managed wire or checkpoint version bump.

## Acceptance
- All integrated predecessor commits are ancestors of one recorded clean candidate. Record exact SHA, compiler/host versions and executable hashes, normal and sanitized profile, two UIDs, pass/fail/skip counts, actual fixture program hashes, receipt lineage and known limits. Include the post-v0.4 migration/move, large repeat and durable HEAD regressions. No fabricated or skipped real-UID signoff.
- If a prerequisite or gate fails: record no-go and a reproducible blocker; leave v0.4.0 as last qualified. On success qualify only this candidate/profile, publish the handoff contract and close the queue. No alternate backend, authenticated receipt, remote `prepare`, speed guarantee or more than one cell.

## Verify
Reference and candidate handoff oracle; `make test`, `make asan`, `make -C runtime check-compilers`; `make test-projects`, `make test-array-extents`, `make test-managed` with both normal and ASan/UBSan hosts; existing foreign-UID and two-principal demo controls; `python3 -B tests/verification/check_evidence.py`. Record the candidate before running these gates; do not carry earlier results forward.

## Log
- 2026-12-05T05:56:27Z [codex] created
- 2026-12-05T06:01:09Z [codex] updated
