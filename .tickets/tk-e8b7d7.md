---
id: tk-e8b7d7
type: task
status: open
priority: high
title: [v0.2 S3] Run the single-cell supervisor and commit ordinary source patches
created_at: 2026-12-04T19:55:34Z
updated_at: 2026-12-04T19:58:09Z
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
