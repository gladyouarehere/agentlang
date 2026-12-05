---
id: tk-b2da4a
type: task
status: done
priority: high
title: Qualify one integrated v0.5.0 handoff candidate or record no-go
created_at: 2026-12-05T05:56:27Z
updated_at: 2026-12-05T07:06:43Z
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
- 2026-12-05T06:48:33Z [claude] claimed (ttl=2h)
- 2026-12-05T06:49:33Z [claude] note: Candidate recorded before any gate: 58e5d834e3713fc6b516dbf37ea2d2225e1cc254 (branch agent/tk-b2da4a-claude, parent 5f7e6d7 = origin/main). Only change: product version 0.4.0 -> 0.5.0 in compiler/Cargo.toml, compiler/Cargo.lock, bench/latency/Cargo.lock. Predecessor integrations are ancestors: e179e81/2a439f5 (tk-aeb065), d5cee19 (tk-131d25), e4b28f9 (tk-9d3d84), 604bebd (tk-ac2246), 777d2a4/87e9ae5 (tk-849a13). Gates run next in a clean linked worktree.
- 2026-12-05T06:50:15Z [claude] heartbeat (ttl=3h)
- 2026-12-05T07:06:43Z [claude] note: Gates on candidate 58e5d83 (clean worktree, porcelain empty before/after; NoNewPrivs:0; operator uid 1000, agent uid 100000): oracle --reference and --candidate ok (50 cases, 10/10 mutants); make test-managed 301/301, 0 skipped, six scenarios incl. prepared (41) and array_extents (44), on production host ecbf384d6253 and ASan/UBSan host fd662a650e81, no sanitizer marker; test-array-extents 14/14 and test-projects 9/9 in both profiles; make test 472 Cargo tests, 0 failed/ignored, E2E 8/8; make asan ok; check-compilers ok; managed-counter demo ok; foreign_uid ok for build, build/asan, build/gcc, build/clang; check_evidence 576 refs, 0 unresolved. Post-v0.4 regressions passed by name (migration/move extent borrow, large repeat place, 4096 repeat poll, HEAD-published receipt). Print-only observation run (throwaway worktree, 301/301): receipts commits 2->4->6->8->10, HEAD 10, FIFO [33,404].
- 2026-12-05T07:06:43Z [claude] note: Shared touch outside Owned Files, release-status markers only: examples/work-queue/README.md (runbook heading drops '(unreleased)', so its anchor becomes #prepared-handoff-agentlang-prepare; the 'Not released yet' note now links the v0.5.0 record), skill/agentlang/SKILL.md and tests/e2e/managed/README.md (wording plus the renamed anchor). Guide blocks unchanged. Because the runbook is executed, make test-managed (301/301) and tests/e2e/run.sh (8/8) were rerun on the record commit 80a140e. coverage.md (v0.1 inventory) unchanged. No authoring benchmark run: not in acceptance, no latency claim.
- 2026-12-05T07:06:43Z [claude] done: Qualified v0.5.0: candidate 58e5d83 (version 0.5.0 only), record 80a140e, both pushed to main. All gates pass on normal and ASan/UBSan profiles with two real UIDs; see tests/verification/README.md#v050-release--qualified. DESIGN/README/AGENTS mark v0.5 qualified, no later release assigned.
