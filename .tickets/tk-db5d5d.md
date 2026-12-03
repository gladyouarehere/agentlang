---
id: tk-db5d5d
type: task
status: open
priority: critical
title: Bound native stack consumption before freezing the entry-check ABI
created_at: 2026-12-03T16:17:54Z
updated_at: 2026-12-03T16:20:26Z
created_by: codex
tags: design, abi
---

## Goal
DESIGN.md §§5.1 and 7.4 check the frame address inside the callee. The C prologue, arguments and spills can consume stack before that check. The 64 KiB source-frame cap is not a bound on native frames, especially with instrumentation. tk-5deedf also estimates available stack relative to a creating frame. Establish actual cell-thread bounds and a defensible reserve or pre-call accounting contract.

## Dependencies
- None for the design decision.

## Owned Files
DESIGN.md §§5.1, 6, 7.1, 7.4 and §11. Coordinate the agreed contract with tk-c9575b, tk-b077e4 and tk-5deedf.

## Acceptance Criteria
- Demonstrate the chosen bound for supported compiler/target/build configurations, including spills, aggregate returns, host calls and initial entry. State how unsupported configurations fail.
- Run a throwaway guarded-thread test with recursive near-limit frames under gcc, clang and sanitizers. Require the synchronous stack trap and usable host. Report measured native frames alongside the argument for the bound.

## Log
- 2026-12-03T16:17:54Z [codex] created
- 2026-12-03T16:20:26Z [codex] note: Local compile-only sizing probe: recursive function begins with the ABI frame-address check and relaxed atomic poll, then passes a 65,472-byte local byte array to an external fill and uses bytes after recursion. With -fstack-usage -fno-omit-frame-pointer, gcc 16 reported 65,520 bytes at -O2 and 65,856 at -O1 -fsanitize=address,undefined. Clang 23 reported 65,512 and 65,816 respectively. This measures native frame cost, not a crash or a bound on all generated functions.
