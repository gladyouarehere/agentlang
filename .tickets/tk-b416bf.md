---
id: tk-b416bf
type: task
status: done
priority: medium
title: [v0.2 S0] Model approval, same-hash repairs and lost replies against durable outcomes
created_at: 2026-12-04T19:54:04Z
updated_at: 2026-12-04T20:58:28Z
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
- 2026-12-04T20:32:05Z [claude] claimed (ttl=2h)
- 2026-12-04T20:58:28Z [claude] note: Spec readings chosen (DESIGN §8.5.1 leaves these open; all keep durable evidence ahead of replies): (1) grant-free submit replies after the terminal ledger record syncs, not with 'dispatching'. (2) A stale submit for an unknown ID is answered E_PATCH_STALE_BASE and not recorded; a later proposal query says unknown_proposal. (3) An approve+dispatching record that survived a crash but never reached the host is reconciled as not_committed and never sent again (A47: never re-dispatch an interrupted intent). (4) proposal/review read only synced ledger records. (5) Host gate checks base_ir_hash only (v0.1); base_commit is the supervisor's check.
- 2026-12-04T20:58:28Z [claude] note: Not wired into make test: the Makefile is outside Owned Files (one-line touch next to patch_queue.py if wanted). tk-160b7e and tk-f2c1f7 run it directly. Runtime about 10 s. Out of model: generation reservations, checkpoints, crash-loop budget, bootstrap, build isolation.
- 2026-12-04T20:58:28Z [claude] done: Integrated in b060672 on main (tests/model/managed_control.py, tests/model/managed/{README.md,traces.json}). python3 tests/model/managed_control.py exits 0: all 240078 / repair 7208 / grant 21735 states; all 18 branch kinds reached incl. both tail prefixes of both journals; 9 injected supervisor bugs caught with shortest traces; 11 replay traces match. Exit 1 path checked with an injected bug. patch_queue.py unchanged and still passes. Note: b060672 committer is repo default, author correct; user chose not to rewrite main.
