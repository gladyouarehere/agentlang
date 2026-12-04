---
id: tk-60de4e
type: idea
status: cancelled
priority: low
title: MCP server exposing the control plane to agent harnesses
created_at: 2026-12-03T01:37:23Z
updated_at: 2026-12-04T19:52:22Z
created_by: design-review
tags: agents, mcp, idea-archive, unscheduled
depends_on:
---

## Goal
Expose the control plane as an **MCP server** (`agentlang mcp`), so any MCP-capable agent can discover and operate living processes without shelling out: tools with JSON schemas instead of command lines, resources for source and state, and notifications for faults.

## Dependencies
- ``tk-be4cdb``, ``tk-3398c4``, ``tk-f05768``; ideally ``tk-92844c`` (the supervisor is the natural place to host it and to enforce grants).

## Sketch
1. **Tools** mirroring the CLI one to one, with the same JSON envelope as results: `list`, `inspect`, `source`, `state`, `eval`, `exec`, `call`, `verify`, `patch`, `apply`, `rollback`, `resume`, `interrupt`, `history`, `explain`. Tool descriptions are generated from the same tables as `--help` and `explain`, so they cannot drift.
2. **Resources:** `agentlang://<cell>/source`, `agentlang://<cell>/state/<path>`, `agentlang://<cell>/history` — readable and subscribable; a subscription to source changes when another agent patches the cell (which is exactly when a held `base` hash becomes stale).
3. **Notifications:** cell parked (with the fault record), patch committed, patch rolled back, grant pending approval.
4. **Prompts:** the operating loop of `skill/agentlang/SKILL.md` as an MCP prompt.
5. **Transport:** stdio first; no network listener by default. Destructive tools (`rollback --mode snapshot`, `exec`, `patch` with `--grant`) are annotated as such so clients can ask the user.
6. Implemented in Rust inside `al-cli` (no new runtime dependency); hand-written JSON-RPC over the existing `serde_json` is sufficient.

## Acceptance Sketch
- After the design amendment, include these tests: For each exposed tool compare response/error and state effects with its CLI counterpart. Reconnect after an interrupted request, verify stale-base rejection and exercise subscriptions with two distinct cell targets.

An MCP client lists running cells, reads the source resource, calls `apply`, receives a "parked" notification after injecting a fault, and repairs it — without any shell access.

## Log
- 2026-12-03T01:37:23Z [design-review] created
- 2026-12-03T01:47:05Z [design-review] updated
- 2026-12-03T05:07:02Z [design-review] updated
- 2026-12-03T16:37:04Z [codex] updated
- 2026-12-04T19:52:22Z [release-planning] updated
- 2026-12-04T19:52:22Z [release-planning] cancel: Moved to the unversioned idea pool in DESIGN.md §10. Cancelled as an implementation assignment, not rejected as an idea. Preserve this sketch and its acceptance notes; schedule only after a design amendment and real task dependencies.
