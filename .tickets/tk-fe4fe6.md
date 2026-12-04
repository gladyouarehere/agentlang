---
id: tk-fe4fe6
type: task
status: done
priority: high
title: [v0.2 S0] Run a managed host on an inherited stream without publishing a socket
created_at: 2026-12-04T19:54:04Z
updated_at: 2026-12-04T20:40:56Z
created_by: release-planning
model: openai-codex/gpt-6.2-astra
tags: v0.2, runtime
depends_on:
---

## Goal
Make the native v1 loader unreachable from the managed agent while preserving ordinary standalone discovery.

## Contract
`DESIGN.md` §8.5.1 and amendments A45–A47 are normative. Standalone v0.1 remains a trusted-client interface, not a fallback.

## Dependencies
No open prerequisite. Start from the integrated v0.1 handoff (`73966012b8` or a descendant containing the v0.2 plan).

## Owned Files
`runtime/src/main.c`, `runtime/src/rpc.c`, `runtime/include/agentlang_rpc.h`, focused `runtime/tests/test_rpc*.c` and `runtime/qualification/` cases. No store format, language or ABI changes.

## Work
Add `--control-fd FD` using the existing request queue, update points, private generation directory, line caps and descriptor gates. Validate a connected Unix stream before startup; never bind/publish a socket or sidecar in this mode. One inherited peer, no fresh clients. On EOF during a request, finish or stop safely, release store lock and exit. Do not lose an indeterminate store outcome or run destructors against invalid state.

## Acceptance
Drive real ping/inspect and a verified transition over a socket pair; assert no discovery entry or address usable by a separate client. Regular file, listener or closed FD causes a structured startup failure with no listener. Disconnect idle and in-flight: old writer exits and store reopens with a valid prefix. Standalone still discovers/responds and enforces its peer check.

## Verification
`make -C runtime test asan check-compilers`; include real inherited-channel cases in host qualification so the production and sanitizer hosts run them.

## Log
- 2026-12-04T19:54:04Z [release-planning] created
- 2026-12-04T20:32:29Z [codex-control-fd] claimed (ttl=45m)
- 2026-12-04T20:33:41Z [codex-control-fd] note: Interpretation of §8.5.1: input EOF (including a write half-close) is permanent supervisor loss on the private stream, unlike standalone v1. Stop admitting work; a claimed request finishes on the cell thread before finalization. A checkpoint veto cannot leave an unreachable writer alive. Keep the existing ready report on stdout, omitting the socket member.
- 2026-12-04T20:40:56Z [codex-control-fd] done: Integrated and pushed as ee072b6738. make -j8 -C runtime test asan check-compilers passed; the inherited-channel cases ran on all four admitted host builds. Cross-UID connection case skipped (needs root); credential unit tests and standalone discovery passed.
