---
id: tk-b416bf
type: task
status: open
priority: medium
title: [v0.2 S0] Model approval, same-hash repairs and lost replies against durable outcomes
created_at: 2026-12-04T19:54:04Z
updated_at: 2026-12-04T19:54:04Z
created_by: release-planning
model: openai-codex/gpt-6.2-astra
tags: v0.2, verification
depends_on:
---

## Goal
Provide an independent executable oracle for the state transitions that two journals and two roles must agree on.

## Contract
`DESIGN.md` §8.5.1 and amendments A45–A47 are normative. Standalone v0.1 remains a trusted-client interface, not a fallback.

## Dependencies
No open prerequisite. Start from the integrated v0.1 handoff (`73966012b8` or a descendant containing the v0.2 plan).

## Owned Files
`tests/model/managed_control.py` and its scenario data under `tests/model/managed/`; do not change production code or the existing v0.1 queue model.

## Work
Model two distinct proposals on one base, one pending grant, a deny/approve, a verify-only read, one same-IR repair with a visible counter, a reply loss, write-before-sync uncertainty and host/daemon reopens. Distinguish durable, in-flight and observed state. Export a small set of deterministic traces consumable by the implementation proofs. Count reachable states and rejected/committed/recovered branches; do not claim unbounded proof.

## Acceptance
Enumerate both surviving prefixes of an uncertain append. No undispatched or denied proposal grants authority; at most one committed repair per ID; stale competing proposals cannot both commit; a lost acknowledgement is not proof of failure. Include a witness for pending→stale, synced commit→lost reply and no surviving commit. No wall-clock sleeps or privileged setup.

## Verification
`python3 tests/model/managed_control.py` exits nonzero with the shortest violating trace, zero with coverage counts. Re-run the existing `python3 tests/model/patch_queue.py` only if its shared inputs change.

## Log
- 2026-12-04T19:54:04Z [release-planning] created
