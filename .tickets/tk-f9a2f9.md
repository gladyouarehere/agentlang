---
id: tk-f9a2f9
type: bug
status: done
priority: medium
title: Use the supported IR decoding depth in the ir command
created_at: 2026-12-04T07:06:17Z
updated_at: 2026-12-04T13:11:12Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §§3,4.5,8.3: ir must emit every checked program within language limits, including in --json mode.

## Evidence at f4a3ccd
compiler/crates/al-cli/src/commands/ir.rs:18–21 reparses the finalized canonical bytes using serde default recursion depth even for plain output. al-ir/src/canonical.rs:17–20 explains why that depth is insufficient. al-ir/tests/pipeline.rs:119–125 stops in al-ir.

## Impact and priority
MEDIUM (pre-v0.2): A legal program that checks can return E_INTERNAL instead of its IR. Separate from the higher combined-language boundary in the IR library.

## Acceptance Criteria
- Use the existing 100-level expression inside a checked cell; plain and --json ir both succeed and reproduce the check hash. Keep source-depth and malformed input limits.

## Owned Files
compiler/crates/al-cli/src/commands/ir.rs, al-cli/tests/cli.rs; shared al-ir JSON path if appropriate

## Dependencies
None pending.

## Related history
Closed tk-032412, tk-be4cdb. Related tk-ee9e6e (different limit; no dependency).

## Log
- 2026-12-04T07:06:17Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
- 2026-12-04T07:18:43Z [codex] note: Additional f4a3ccd audit evidence: Direct CLI probe: complete cell plus a function returning 100 nested bitwise nots passed check (0). ir --json returned E_INTERNAL/3: recursion limit exceeded.
- 2026-12-04T13:07:01Z [codex-ir] claimed (ttl=45m, pid=1222215)
- 2026-12-04T13:08:55Z [codex-ir] note: The CLI now uses the existing bounded al-ir JSON decoder for structured output and emits finalized bytes directly in text mode. The shared touch in al-ir/src/{canonical,lib}.rs only exposes that decoder; its validation rules and the source nesting bound are unchanged. The CLI regression compares a checked 100-level expression in both output modes.
- 2026-12-04T13:11:12Z [codex-ir] done: Implemented in 4df3518293 (agent/ir-1222215). make test-compiler passed, including the 100-level CLI regression: plain IR hashes to the check hash, and --json returns the same IR and hash. Parser and malformed-input validation unchanged.
