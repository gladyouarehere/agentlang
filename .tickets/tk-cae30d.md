---
id: tk-cae30d
type: bug
status: open
priority: medium
title: Enforce integer-literal suffix ranges on array counts
created_at: 2026-12-04T07:05:12Z
updated_at: 2026-12-04T07:18:43Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §§4.5,4.7: typed integer literals must fit their declared width, including integer literals used as array lengths and repeat counts.

## Evidence at f4a3ccd
compiler/crates/al-syntax/src/parser.rs:198–199 preserves suffix; al-ir/src/layout.rs:173–185 and al-check/src/types.rs:198–200 use only digits and radix. Existing length negatives cover zero and ABI overflow instead.

## Impact and priority
MEDIUM (pre-v0.2): Lengths silently reinterpret an out-of-range typed literal as an unsuffixed count, unlike the same literal in other positions.

## Acceptance Criteria
- In array type and repeat expressions, 255u8 and unsuffixed 256 are allowed, 256u8 reports E_LITERAL_RANGE at the count. Retain the existing zero and ABI limit diagnostics.

## Owned Files
compiler/crates/al-ir/src/layout.rs, compiler/crates/al-check/src/types.rs, tests/conformance/check

## Dependencies
None pending.

## Related history
Closed tk-032412, tk-ef54da.

## Log
- 2026-12-04T07:05:12Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
- 2026-12-04T07:18:43Z [codex] note: Additional f4a3ccd audit evidence: Direct CLI probe: a struct field of [u8; 256u8] in a complete program passed check (exit 0); no E_LITERAL_RANGE.
