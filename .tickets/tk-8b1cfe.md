---
id: tk-8b1cfe
type: task
status: done
priority: high
title: Spec: settle the round-2 readings of the v0.1 audit (trap text length, checkpoint-fallback tick, §4.6 order, readings kept only in ticket logs)
created_at: 2026-12-04T05:35:24Z
updated_at: 2026-12-04T06:05:57Z
created_by: claude
tags: spec, v0.1
depends_on:
---

## Goal
The second v0.1 audit pass (tk-b23522) found readings that DESIGN.md does not state, or states inconsistently. Decide each one as AGENTS.md requires (choose the reading consistent with the principles and record it), write it into DESIGN.md with a new §11 amendment row (as A34 did), and make a test pin each decision.

## Dependencies
None.

## Owned Files
DESIGN.md; tests/conformance/README.md if a corpus pointer changes; a new test file for item 1 (e.g. compiler/crates/al-codegen-c/tests/trap_text.rs or a new tests/conformance/run/ case).

## Items
1. Trap expression text (§4.8; §8.2 fault record). DESIGN.md requires "the offending expression text". The code generator stores the canonical text with newlines collapsed and cuts it to 120 bytes at a UTF-8 boundary (`al-codegen-c/src/lower.rs` `WHAT_LIMIT`; only `lower.rs::tests::what_is_cut_at_a_char_boundary` tests the cut function). Decide whether the cut is part of the contract, and add an end-to-end regression: a trapping expression longer than 120 UTF-8 bytes, on one line and across lines, reports the exact canonical function, line and column, and its `what` follows the decision.
2. Probation order (§4.6 step 3 against §§7.3, 7.8). §4.6 still says "checks both invariants, commits, runs the probation tick"; §§7.3 and 7.8 and all tests commit only after a successful probation. Fix the §4.6 wording.
3. On-fault restore through a checkpoint (§§7.5, 7.8). After a successful fallback the cell is running and keeps the live tick while the state comes from the checkpoint (`al_host_replace_state`; `runtime/tests/test_store.c:test_fault_restore` expects tick 13 with the state of the tick-5 checkpoint). Restoring an in-memory snapshot restores code, state *and* tick (§7.5). Decide the tick and the status. If the decision changes behaviour, file the implementation ticket and keep this one to the text. Also state that a failed recovery parks and keeps the original fault.
4. Readings that live only in ticket logs and tests; write them into DESIGN.md. Arena pages (§8.7): what `offset` counts, the depth cut (`null` plus `truncated`), the window for containers after the first, and when `truncated` is set (an empty page at a nonzero offset); see the tk-22f831 and tk-ad9ea6 logs and `runtime/tests/test_reflect.c` (`window_checks`, `page_checks`). Request limit (§8.2): whether the newline counts (tk-8274c3 log; `test_rpc.c:test_wire`). `--dt measured` for the first step (§7.2; tk-9d3982 decision 2/3 (a); `test_host.c:test_dt`). `discarded_ticks` when the rollback itself runs trial ticks (§7.6; tk-9d3982 decision 2/3 (b); `test_host.c:test_rollback`). The reply of a forced deadline (§7.4; tk-9d3982 decision 3/3 (a); `test_host.c:test_tier2`). The default rollback target in both modes (§7.6; `host.c` `default_target`). The startup error for unknown or undersized cell stack bounds (§7.4). A non-C extern ABI string (§4.3; `tests/conformance/check/fail/extern-non-c-abi.al`). The tk-ef54da checker readings (§§4.2, 5.1–5.3): fields below index projections, `inout` of a temporary, `move` of a Copy place, `move` parameters, reinitializing a moved-out binding, and in-place construction in the 64 KiB frame limit.

## Acceptance
- DESIGN.md states each item, and §11 has the amendment row.
- The item-1 regression and any changed expectation pass in `make test`.
- Comment the decisions on tk-b23522.

## Log
- 2026-12-04T05:35:24Z [claude] created
- 2026-12-04T05:53:55Z [codex-spec] claimed (ttl=45m)
- 2026-12-04T05:55:39Z [codex-spec] note: Readings for A36: keep the existing UTF-8 prefix (120 bytes after folding canonical lines), so bounded fault text and an exact source position serve different purposes. Commit only after probation. A live checkpoint fallback replaces state on the active generation at its live tick; a snapshot restores code/state/tick; resume on success, otherwise park with the original fault. Adopt the tested offset/depth/window, request delimiter, measured-dt, rollback target/count, forced deadline, startup, extern and checker readings identified in the ticket. No new runtime behavior or diagnostic codes.
- 2026-12-04T06:05:57Z [codex-spec] done: Implemented in 4657a48523, integrated on main. make test passed; the trap_text regression also passed after merging main.
