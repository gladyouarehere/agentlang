---
id: tk-e8b7d7
type: task
status: done
priority: high
title: [v0.2 S3] Run the single-cell supervisor and commit ordinary source patches
created_at: 2026-12-04T19:55:34Z
updated_at: 2026-12-04T21:49:41Z
created_by: release-planning
model: openai-codex/gpt-6.2-astra
tags: v0.2, supervisor
depends_on: tk-3b0a05, tk-ccd1a2, tk-311f07
---

## Goal
Join inherited agent ingress, isolated builder, control ledger and private native host in a working `agentlangd` for grant-free proposals.

## Contract
`DESIGN.md` §8.5.1 and amendments A45–A47 are normative. Standalone v0.1 remains a trusted-client interface, not a fallback.

## Dependencies
`tk-3b0a05`, `tk-ccd1a2`, `tk-311f07`

## Owned Files
`compiler/crates/al-cli/src/bin/agentlangd.rs`, `src/managed_service.rs`, corresponding one-line library/bin wiring and `tests/managed_service.rs`. Consume the four predecessor APIs; do not reimplement their validators or ledger.

## Work
Implement trusted launch flags, verified seed/bootstrap and managed-store reopen end to end. Bind operator.sock privately and authenticate each peer. Dispatch only explicit method projections. Return source and its durable commit as one sample, keep pending/receipt service distinct from host state. For no-delta submit, validate exact bases before build and again under the single mutation gate, record dispatch before private RPC, correlate the host-authored note and receipt before acknowledging. Never grant a missing cap on this path. Prevent two active daemons for one cell and never fall back to standalone mode.

## Acceptance
Real counter seed → inspect/source → pure verify (no journal/build) → ordinary and layout-changing submits. Check migrated value, generation, grants, private note and returned receipt. Two submissions using one base cannot both commit; a same-hash changed commit is stale. Wrong base, invalid migration, failed native build and probation rollback leave the durable head/grants untouched; repeated ID never reruns a successful repair.
Project last fault, restored tick and skipped exec info in inspect when available, without private paths; support invariant-checked operator resume after a repair. Bound even large state responses, with a repeatable narrower projection after `result_limit`. Read-only queries must not advance either journal.

## Verification
`make -C runtime all`; in `compiler/`: `cargo test --locked -p al-cli --test managed_service`. Drive the actual production host, isolated worker and a private temporary store.

## Log
- 2026-12-04T19:55:34Z [release-planning] created
- 2026-12-04T19:58:09Z [release-planning] updated
- 2026-12-04T21:33:25Z [claude-opus] claimed (ttl=2h)
- 2026-12-04T21:41:08Z [claude-opus] heartbeat (ttl=2h)
- 2026-12-04T21:49:41Z [claude-opus] note: Shared touch outside Owned Files: src/managed_host.rs + src/managed_host/rpc.rs gained ManagedHost::state/resume/patch (Rpc::call_checked keeps host errors structured). The private Rpc had no patch/state/resume; reimplementing it in managed_service would have duplicated the host client. state skips an oversized (>16 MiB) host reply line and answers result_limit, so a big projection never drops the private stream. Host resume returns {status,tick}; it is projected to the wire ResumeResult {status}.
- 2026-12-04T21:49:41Z [claude-opus] note: Interpretations (DESIGN §8.5.1): (1) Submit needing added caps returns E_CAP_NOT_GRANTED {missing, reason:approval_required} and records nothing; pending/approve belong to tk-718612. Operator approve/deny only report terminal receipts for now; a pending one would give E_CELL_BUSY approval_unavailable. (2) Build/verify rejections and stale bases are not journaled (no retained malformed input). (3) A dispatch with an unproven outcome (host lost, indeterminate store write, failed correlation, ledger finish failure) answers 'dispatching' and is never resent; reconciliation is tk-160b7e. (4) --grant only together with --initial; reopen uses the recorded grants. Second daemon: store lock -> E_STORE_LOCKED; a live operator.sock in the same runtime dir is refused as well.
- 2026-12-04T21:49:41Z [claude-opus] note: Important for successors: PR_SET_PDEATHSIG fires when the *thread* that spawned the host exits. Hosts may only be launched from agentlangd's main thread (Daemon::supervise); operator restart is passed to it via a condvar. Never call ManagedHost::poll/operator_restart from request threads. Not covered by tests: 'failed native build' cannot be forced deterministically without a fault hook in the daemon; Rejected from managed_build::run is mapped generically (covered there by tk-ccd1a2 tests).
- 2026-12-04T21:49:41Z [claude-opus] done: Implemented in e38dbc5, integrated into main as 434ab3a. make -C runtime all; make test-compiler (all 46 test binaries green, incl. cargo test --locked -p al-cli --test managed_service: 5/5 with real bwrap, host and store).
