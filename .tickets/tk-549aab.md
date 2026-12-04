---
id: tk-549aab
type: idea
status: cancelled
priority: low
title: Multi-cell systems: interfaces, in-state mailboxes & atomic patch sets
created_at: 2026-12-03T01:37:23Z
updated_at: 2026-12-04T19:52:22Z
created_by: design-review
tags: multi-cell, design, idea-archive, unscheduled
depends_on:
---

## Goal
Lift the one-cell-per-process limit: several cells in one host, communicating through typed messages, each independently patchable, with **atomic multi-cell patch sets** when an interface changes. This is what makes "the whole desktop is live" a composition of small verified parts rather than one giant cell. Constraints already reserved in `DESIGN.md` §10 ("Constraints v0.1 Must Not Violate").

## Dependencies
- All v0.1 tickets. Benefits from ``tk-ef6eae`` (messages are naturally payload enums) and ``tk-8ac186`` (mailboxes).
- Requires a design amendment (new language constructs and manifest fields).

## Sketch
1. **Interfaces.** A cell declares the messages it accepts (`entry` functions and message types). Their signatures form an **interface hash** recorded in the manifest. A cell that sends to another names the interface hash it was checked against.
2. **Mailboxes are state.** Each cell's inbox is a bounded queue inside its root state, so in-flight messages are covered by snapshot, migration, rollback, and checkpoint without a new mechanism (the *No State Spill* property). Messages are `Copy` data; handles into another cell's arenas are not sendable.
3. **Delivery at update points.** The host moves messages between cells between steps; a cell never observes another cell mid-step. Scheduling is deterministic (fixed order per tick), which keeps record / replay possible.
4. **Capabilities per cell.** Sending to a cell is itself a capability (`send:<cell>`), so the communication graph is statically known and visible in `inspect`.
5. **Patch sets.** A patch that changes an interface hash is committable only together with patches for every dependent cell. The host parks all cells of the set at a common update point, runs all migrations (including migration of queued messages of changed types), checks all invariants, runs a joint probation, and commits or rolls back **all** of them. v0.1's swap is the one-element case.
6. **Fault isolation.** A trap parks one cell; the others keep running, and messages to the parked cell queue up (bounded; overflow policy is declared per mailbox: reject, drop-oldest, or park-sender).
7. **Threads** (later step): cells on different threads with the same message semantics; shared-nothing makes this a host change, not a language change.

## Open Questions
- Synchronous request / reply (a call that parks the caller until the reply arrives) versus messages only.
- Supervision trees in the Erlang sense: which cell is told when another parks?

## Acceptance Sketch
- After the design amendment, include these tests: With two mailboxes holding pending messages, fail the second migration or joint probation. Assert both active versions, message contents/order and delivery counts after rollback. Exercise the selected full-mailbox policy.

A two-cell demo (simulation + renderer stub) where the message type between them gains a field: the patch set migrates both cells and the queued messages atomically; a deliberately faulty half of the set rolls back both.

## Log
- 2026-12-03T01:37:23Z [design-review] created
- 2026-12-03T01:47:05Z [design-review] updated
- 2026-12-03T05:07:02Z [design-review] updated
- 2026-12-03T16:37:04Z [codex] updated
- 2026-12-04T19:52:22Z [release-planning] updated
- 2026-12-04T19:52:22Z [release-planning] cancel: Moved to the unversioned idea pool in DESIGN.md §10. Cancelled as an implementation assignment, not rejected as an idea. Preserve this sketch and its acceptance notes; schedule only after a design amendment and real task dependencies.
