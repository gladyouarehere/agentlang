---
id: tk-dab552
type: task
status: done
priority: medium
title: Tests: ABI header descriptor layouts, include allow-list and _Noreturn placement (v0.1 audit, round 2)
created_at: 2026-12-04T05:35:24Z
updated_at: 2026-12-04T05:56:16Z
created_by: claude
tags: testing, v0.1, abi
depends_on:
---

## Goal
Close the `abi.header` gaps left after the second v0.1 audit pass (tk-b23522, `tests/verification/coverage.md` "Audit evidence").

## Dependencies
None.

## Owned Files
runtime/tests/test_abi.c; runtime/Makefile only for one declared line if a header-include check needs it.

## Gaps (case key → missing variant)
- abi.header (§§6, 7.1; A16, A18, A28): pin `sizeof`, `_Alignof` and `offsetof` of the descriptor structs of `runtime/include/agentlang_rt.h` (`al_cell_descriptor_t`, `al_type_desc_t`, `al_field_desc` and the other descriptor tables) to their fixed-width LP64 layout; check that `agentlang_rt.h` includes only `<float.h> <stdatomic.h> <stdbool.h> <stddef.h> <stdint.h>` (DESIGN.md §6, *Headers*); check that `_Noreturn` is on the `al_trap` wrapper and that the `trap` member of `al_host_api_t` is a plain function pointer.

## Acceptance
- Each item has a named check.
- `make -C runtime test asan check-compilers` passes.
- Comment the new test names on tk-b23522 so the audit table (`tests/verification/coverage.md`, "Audit evidence") can point to them.

## Log
- 2026-12-04T05:35:24Z [claude] created
- 2026-12-04T05:53:25Z [codex-abi] claimed (ttl=45m, pid=4029441)
- 2026-12-04T05:56:16Z [codex-abi] done: Implemented in db0a237a05. make -C runtime test asan check-compilers passed. GCC and Clang rejected mutations removing wrapper _Noreturn, applying it to the callback, or reordering field offsets; the header check rejected an extra and a missing include. Check names recorded on tk-b23522.
