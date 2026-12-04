---
id: tk-cce88b
type: task
status: done
priority: medium
title: [v0.2 S5] Ship a runnable two-principal demo and agent/operator runbook
created_at: 2026-12-04T19:55:34Z
updated_at: 2026-12-04T22:51:47Z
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
- 2026-12-04T22:34:07Z [claude] claimed (ttl=2h)
- 2026-12-04T22:51:16Z [claude] note: Reading 1 (distinct UIDs without root/setuid): the documented supported environment is an unprivileged user+mount namespace created by run.sh via unshare --map-users with the distro's newuidmap/newgidmap. Exactly two host IDs are mapped: the operator's own UID and the operator's FIRST subordinate UID from /etc/subuid for the agent (a real, distinct kernel UID). launcher.py keeps ns caps only for setup and starts every principal via setpriv (agent: no_new_privs, no groups, no caps, only fd 3 + stdio). Preflight fails with hints (exit 2) when subuid range, newuidmap, userns, bwrap, util-linux>=2.38, python3, cc, binaries are missing or HOME is world-accessible. tk-76f647 can reuse this topology.
- 2026-12-04T22:51:16Z [claude] note: Reading 2 (quota): the operator-provisioned store quota is a tmpfs of MANAGED_COUNTER_QUOTA (default 64m) mounted in the launcher's mount namespace; the whole managed store (control ledger + cell store) lives on it, so it survives daemon restarts within a run but not the run. Exhaustion verified fail-closed: with 120k the approval answers E_STORE_WRITE rolled_back:true. Persistent deployments need a durable quota fs; documented in examples/managed-counter/README.md, not shipped. Reading 3 (parked recovery): measured on main, a committed source repair runs its probation step and leaves the parked cell running; operator resume afterwards answers E_NOT_PARKED. Docs therefore say: source repair, then invariant-checked operator resume if the cell is still parked; the demo shows both calls.
- 2026-12-04T22:51:47Z [claude] done: Implemented in 8c3b6a9 (origin/main). Verified: examples/managed-counter/run.sh passes in the documented distinct-UID userns (operator uid 1000, agent subordinate uid 100000) 5/5 runs, ~6 s; Ctrl-C and failure paths clean up; preflight exits 2 with hints for missing binaries/host and world-accessible HOME; MANAGED_COUNTER_QUOTA=120k fails closed with E_STORE_WRITE. tests/e2e/proofs/guide.sh via tests/e2e/run.sh PASS; full tests/e2e/run.sh 7/7 PASS. No Rust/C code changed.
