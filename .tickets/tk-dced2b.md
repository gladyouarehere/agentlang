---
id: tk-dced2b
type: task
status: done
priority: medium
title: Prove a checkpointed live edit survives an orderly guest shutdown and cold boot
created_at: 2026-12-05T07:25:27Z
updated_at: 2026-12-05T09:48:40Z
created_by: codex
model: openai-codex/gpt-6.2-astra
tags: v0.6
depends_on: tk-c208da, tk-928ed1
---

DESIGN.md §10.5; depend on the shared guest fixture and independent oracle, not the tmpfs demo. Use the existing managed operator/agent commands only for live actions.

## Owned Files
`tests/reboot/clean.py`, operator cold-reopen instructions in `examples/managed-counter/README.md`. Do not modify the VM adapter or the independent expected-state calculation without documenting the shared touch.

## Acceptance
- Boot a newly created ext4 store only once with the seed; submit a checked edit and a same-IR state repair; obtain the receipt and an explicit acknowledged operator checkpoint. Save exact pair, proposal ID, marker, grants, checkpoint tick and journal parent outside the guest.
- Shut the guest down cleanly, boot on the same store, no seed and a fresh channel. The independent oracle must tie recovered source/state/grants and the receipt to the original journal occurrence, not merely the same IR hash. Check the acknowledged checkpoint semantics, not an exact final tick after a clean shutdown. Reopening again and read-only receipt lookup must not publish the repair twice. Include an operator runbook for seed-once/reopen without overwriting user data.

## Verify
Implement and run `python3 -B tests/reboot/clean.py` in the qualified fixture. Report boot IDs, same filesystem UUID, two UIDs, selected host, before/after pairs, checkpoint and recovered marker; nonzero exit on missing evidence or prerequisites. No artifact or mounted device survives cleanup except an explicitly retained private test log.

## Log
- 2026-12-05T07:25:27Z [codex] created
- 2026-12-05T09:30:56Z [omp] claimed (ttl=15m)
- 2026-12-05T09:31:16Z [omp] heartbeat (ttl=3h)
- 2026-12-05T09:48:36Z [omp] note: Integrated in 91ff8a0 (main, fast-forward from ac96699) after the live qualification on that tree. Test: `python3 -B tests/reboot/clean.py` -> ok, 26/26 checks, oracle accepted (`case: clean`). Three orderly boots on one fresh 1 GiB ext4 store: 088c7f47-3181-4f61-ae3e-6cbd44c827e1 (seed), a0d7721e-29bb-4bd2-9cd8-b52753e774fd, 6778964c-de98-4ab7-9dc2-22b3981f008b; store UUID 0f0dc3f3-5dd3-4237-9122-5d1ea9dc44bc on all three; operator UID 1000 / agent UID 100000; host ecbf384d6253, profile ebdad6b7e4da; prepared image 69a53d0a0e8b. Root commit 2, same-IR repair commit 4 (proposal 82acaa03..., parent 2, marker 41 -> 42), approved capability commit 6 (proposal 7c47f338..., parent 4, grants ["log"]); request checkpoint 7.alstate, 214 bytes, tick 56; both reopens report restored_tick 56 and both receipts at their original commits. Read-only proposal lookups on the third boot published nothing. Regressions: `python3 -B tests/reboot/vm.py --smoke` 18/18 checks, exit 0; `python3 -B tests/reboot/oracle.py --self
- 2026-12-05T09:48:40Z [omp] done: Implemented and qualified in 91ff8a0 (integrated on main). python3 -B tests/reboot/clean.py: 26/26 checks, independent oracle accepted; vm.py --smoke 18/18; oracle.py --self-test 15 checks. Shared touches documented in the ticket comment.
