---
id: tk-0ddeef
type: task
status: done
priority: medium
title: [v0.2 S1] Add explicit agent and operator clients with truthful JSON outcomes
created_at: 2026-12-04T19:54:04Z
updated_at: 2026-12-04T21:17:41Z
created_by: release-planning
model: openai-codex/gpt-6.2-astra
tags: v0.2, cli
depends_on: tk-f12c03
---

## Goal
Let a fresh agent operate from its delegated stream and an operator from a private socket, without discovering or falling back to an unmanaged host.

## Contract
`DESIGN.md` §8.5.1 and amendments A45–A47 are normative. Standalone v0.1 remains a trusted-client interface, not a fallback.

## Dependencies
`tk-f12c03`

## Owned Files
`compiler/crates/al-cli/src/commands/managed.rs`, `commands/mod.rs` dispatch entries and matching `args.rs`/help lines, `tests/managed_cli.rs`; reuse `output.rs` and `client.rs` without changing legacy resolution.

## Work
Implement `agentlang managed --fd FD METHOD --json` and `agentlang operator --socket PATH METHOD --json`; read one params object from stdin. Enforce roles and bounded frames. Keep the parent’s delegated FD usable for the next command; no implicit close of the shared stream via shutdown. Distinguish pending from committed and transport uncertainty from refusal; never retry a mutation or fabricate a new nonce.

## Acceptance
Drive actual Unix streams with fragmented/malformed and wrong-ID replies and two sequential commands. Assert one CLI envelope and 0/1/2/3/4 at the specified boundaries, known receipt queries vs failed submissions, and no contact with a listening legacy host. A dropped reply cannot report that the patch failed or committed.
Compute proposal ID before submit using the cell from managed inspect. A lost or malformed reply after send returns exit 3 with that recomputable ID; on a fresh authorized channel a proposal query recovers the actual disposition without a second execution.

## Verification
In `compiler/`: `cargo test --locked -p al-cli --test managed_cli`; exercise `--json` success/error and legacy `run`/`inspect` resolution.

## Log
- 2026-12-04T19:54:04Z [release-planning] created
- 2026-12-04T19:58:09Z [release-planning] updated
- 2026-12-04T21:13:00Z [codex-managed-cli] claimed (ttl=45m)
- 2026-12-04T21:14:19Z [codex-managed-cli] note: §8.5.1 requires compiler diagnostics in the §8.3 CLI envelope; v2 RpcError has only code/message/details. Use details.diagnostics for the compiler list (as in the shared wire fixture), project it to top-level diagnostics on exit 1. Minimal shared touch in output.rs: preserve these diagnostics without reconstructing static Rust diagnostic codes. Terminal proposal queries remain successful data.
- 2026-12-04T21:17:41Z [codex-managed-cli] done: Integrated b25ebcc4fc on main. Passed managed_cli (5), CLI target_resolution (2), and live_run_uses_runtime_env_and_explicit_socket_dir (1).
