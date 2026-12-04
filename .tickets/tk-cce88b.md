---
id: tk-cce88b
type: task
status: open
priority: medium
title: [v0.2 S5] Ship a runnable two-principal demo and agent/operator runbook
created_at: 2026-12-04T19:55:34Z
updated_at: 2026-12-04T19:58:09Z
created_by: release-planning
model: openai-codex/gpt-6.2-astra
tags: v0.2, demo
depends_on: tk-718612, tk-0ddeef
---

## Goal
Give operators a reproducible way to delegate the single agent stream and a complete copyable live-edit workflow, without exposing their account.

## Contract
`DESIGN.md` §8.5.1 and amendments A45–A47 are normative. Standalone v0.1 remains a trusted-client interface, not a fallback.

## Dependencies
`tk-718612`, `tk-0ddeef`

## Owned Files
`examples/managed-counter/` (launcher, source, migration), `skill/agentlang/SKILL.md` (managed mode and separate standalone guidance) and the managed Quickstart in `README.md`. Do not replace the standalone quickstart or its tested blocks.

## Work
A trusted, minimal launcher provisions two genuinely separate non-root Unix identities via a documented supported environment, private runtime and quota-bounded store, passes each party only its descriptors and keeps the operator socket unreachable to the agent. Document OS/toolchain/bubblewrap prerequisites, how to build both supervisor and worker, cleanup, status/receipt lookup, audit/storage quota limits and unsupported surfaces. No setuid helper, network service, admin credentials in templates or project-writable trusted tools. Use the same release client and production binaries as the gate.

## Acceptance
Run from a clean checkout: agent reads/validates/migrates counter; operator reviews, denies and independently approves scoped requests. Show committed generation, changed state and receipt; reconnect/restart shows last checkpoint, not a claim that every tick survived. Standalone instructions still work. Missing privileges/tooling yields an actionable failure, not a demo that silently runs both roles as one UID.
Show how to obtain the receipt ID from an uncertain CLI result, and how the operator provisions a fresh channel to the same managed store for a lookup. Document that parked recovery uses a source repair plus invariant-checked operator resume.

## Verification
Provide and run `examples/managed-counter/run.sh` in the documented distinct-UID environment, plus `tests/e2e/proofs/guide.sh` through its existing runner for any changed standalone blocks.

## Log
- 2026-12-04T19:55:34Z [release-planning] created
- 2026-12-04T19:58:09Z [release-planning] updated
