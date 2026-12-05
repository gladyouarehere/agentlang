---
id: tk-dced2b
type: task
status: open
priority: medium
title: Prove a checkpointed live edit survives an orderly guest shutdown and cold boot
created_at: 2026-12-05T07:25:27Z
updated_at: 2026-12-05T07:25:27Z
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
