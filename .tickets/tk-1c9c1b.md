---
id: tk-1c9c1b
type: bug
status: done
priority: medium
title: Report overflow of an inferred array layout during ordinary checking
created_at: 2026-12-04T07:05:12Z
updated_at: 2026-12-04T17:16:05Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §§4.1,5.1,6: every verified expression has a representable target layout; unsupported sizes use E_TARGET_UNSUPPORTED before codegen.

## Evidence at f4a3ccd
compiler/crates/al-ir/src/layout.rs:372 validates repeat count only; al-check/src/body.rs:812–815,384–391 suppresses failed inference diagnostics outside units, leaving an empty typed slot; al-ir/src/lib.rs:105 cannot finalize it. al-ir/tests/layout.rs:184–188 covers annotated arrays.

## Impact and priority
MEDIUM (pre-v0.2): Ordinary programs can report a later internal/finalization failure rather than a source diagnostic, unlike checked units.

## Acceptance Criteria
- Check a repeat whose element count fits u32 but its byte size does not. Annotated, inferred and unit forms must report E_TARGET_UNSUPPORTED at the source without allocating the huge array; an adjacent representable layout still checks.

## Owned Files
compiler/crates/al-ir/src/layout.rs, compiler/crates/al-check/src/body.rs, al-check tests

## Dependencies
None pending.

## Related history
Closed tk-032412, tk-ef54da.

## Log
- 2026-12-04T07:05:12Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
- 2026-12-04T17:13:32Z [codex-layout] claimed (ttl=45m, pid=1843919)
- 2026-12-04T17:16:05Z [codex-layout] done: Implemented in f0d038f605, integrated into main. All 26 static_checks and unit_checks tests passed, including annotated, inferred, eval and adjacent representable layouts.
