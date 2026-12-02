---
id: tk-be4cdb
type: task
status: open
priority: high
title: [P4] Implement unified agentlang CLI with --json output and live Unix-socket control (al-cli)
created_at: 2026-12-02T23:24:27Z
updated_at: 2026-12-02T23:24:27Z
created_by: architect
tags: phase-4, cli, rpc, ux
---

## Goal
Implement the unified `agentlang` CLI binary (`al-cli`) tying together the Rust compiler pipeline (`al-syntax` -> `al-ir` -> `al-check` -> `al-codegen-c`) and the C17 live host supervisor (`agentlang-host` + NDJSON Unix-socket RPC) per `DESIGN.md` Section 8.3.

## Dependencies
- `tk-9d3982` (`[P2]` `runtime/host` + `runtime/rpc`)
- `tk-b077e4` (`[P3]` `al-codegen-c`)

## Owned Files
- `compiler/crates/al-cli/src/**`
- `compiler/crates/al-cli/tests/**`

## Detailed Requirements
1. **Offline Compiler Subcommands:**
   - `agentlang check <file.al> [--json]` — parse, lower, run full static verification, report structured diagnostics.
   - `agentlang fmt <file.al> [--check] [--write]` — canonical lossless formatter.
   - `agentlang ir <file.al> [--pseudocode] [--json]` — print canonical content-addressed IR + hashes (or annotated pseudocode view).
   - `agentlang build <file.al> [-o out.albundle] [--json]` — verify + generate C17 + compile `.albundle/`.
2. **Live Process Control Subcommands:**
   - `agentlang run <file.al | bundle> [--tick-ms 16] [--detach] [--socket-dir DIR] [--json]` — build if `.al`, launch `agentlang-host`, wait until Unix socket is ready.
   - `agentlang list [--socket-dir DIR] [--json]` — scan runtime registry sidecars, probe PID liveness, report live processes (ignoring/flagging stale sockets cleanly).
   - `agentlang inspect <target> [--json]` — resolve target (cell name, `<name>-<pid>`, or socket path), query live `manifest` (IDL), hashes, tick count, and generation.
   - `agentlang state <target> [--json]` — fetch typed JSON dump of the live `cell.state` in RAM.
   - `agentlang verify <target> <patch.al> [--json]` — fetch live `manifest` + `ir` from target process and run `al-check/patch` dry-run without touching the running process.
   - `agentlang patch <target> <patch.al> [--probation-ticks 1] [--deadline-ms 200] [--json]` — verify against live IDL, compile next-gen `.albundle/`, submit over Unix socket, report atomic swap or automatic rollback details.
   - `agentlang rollback <target> [--gen N] [--json]` — trigger live rollback to previous or specified retained generation.
   - `agentlang history <target> [--json]` — show generation history (`active`, `superseded`, `rolled_back`).
   - `agentlang stop <target> [--json]` — send graceful `shutdown` RPC.
3. **Strict CLI Contract:**
   - Every subcommand supports `--json` and outputs valid JSON on BOTH success and error paths (non-zero exit codes on compile/verify/patch failure, never raw panics).
   - Clean human-readable default output when `--json` is omitted.

## Acceptance Criteria
- Integration tests exercise every subcommand (`check`, `fmt`, `ir`, `build`, `run`, `list`, `inspect`, `state`, `verify`, `patch`, `rollback`, `history`, `stop`) with `--json` and validate JSON parseability + exit codes on both success and failure cases.
- `cargo test -p al-cli` passes cleanly.

## Log
- 2026-12-02T23:24:27Z [architect] created
