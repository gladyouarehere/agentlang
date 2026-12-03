---
id: tk-db5d5d
type: task
status: done
priority: critical
title: Bound native stack consumption before freezing the entry-check ABI
created_at: 2026-12-03T16:17:54Z
updated_at: 2026-12-03T18:37:46Z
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
- 2026-12-03T18:34:13Z [codex] claimed (ttl=45m, pid=886741)
- 2026-12-03T18:34:53Z [codex] note: The downstream creating-frame estimate and unqualified entry check cannot both satisfy §7.4. Keep ABI 1 stack_limit as an address, but derive it from a known usable cell-thread stack interval and reserve for two certified native frame extents plus bounded host/trap calls. Qualify final build configurations, not the 64 KiB source layout.
- 2026-12-03T18:37:08Z [codex] note: Probe: x86-64 Linux, 2 MiB writable pthread_attr_setstack interval between two PROT_NONE pages; checked dispatcher and recursion, 56 KiB volatile pad, 2 KiB aggregate by-value argument and return, 8 KiB provider local. No signal handlers. With frame pointers and sibling calls disabled, measured adjacent native frame distances (bytes; -O0 / -O2 / -O1 ASan+UBSan): GCC 16.2.1: 61552 / 61504 / 64048; Clang 23.1.3: 61552 / 4384 / 61632. Clang -O2 optimized the pad; that smaller frame is not a bound for another build. All six trapped synchronously (code 10, recursive site 21), refused an artificially exhausted initial dispatch at site 20, and returned 9 from the same guard afterward. Smallest observed trap-frame margin: 670480 bytes. Clang sanitized .su listed 59544 dynamic for cell, not a sufficient bound; outgoing argument setup includes a further 2048-byte SP decrement. See A28 for the two-frame proof and fail-closed qualification rule. Updated scaffold, guard and codegen ticket requirements.
- 2026-12-03T18:37:46Z [codex] done: Implemented in 80c53dd; all six guarded-thread configurations passed.
