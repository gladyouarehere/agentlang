---
id: tk-cae30d
type: bug
status: done
priority: medium
title: Enforce integer-literal suffix ranges on array counts
created_at: 2026-12-04T07:05:12Z
updated_at: 2026-12-04T11:40:23Z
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
- 2026-12-04T11:26:40Z [claude-1003066] claimed (ttl=1h, pid=1003066)
- 2026-12-04T11:33:30Z [claude-1003066] heartbeat (ttl=1h)
- 2026-12-04T11:40:23Z [claude-1003066] note: New al_ir::array_count (compiler/crates/al-ir/src/layout.rs) decides every array length: a suffixed count must first fit its suffix type (E_LITERAL_RANGE at the count, details type/digits), then 0 -> E_ARRAY_LEN_ZERO, > u32 -> E_TARGET_UNSUPPORTED. Layout pass and al-check (types.rs array_len) share it. Declared minimal touch outside Owned Files: al-check/src/body.rs unit paths (2 call sites) now report the helper's code instead of always E_ARRAY_LEN_ZERO, so exec/eval units match complete programs (an over-u32 length in a unit is now E_TARGET_UNSUPPORTED, as in layout); al-ir/src/lib.rs re-export. Reading chosen (§4.7, no ambiguity found): any integer suffix is admitted as a length if its value fits, e.g. 127i8, 0xffu8; the type name stays [T; N] without suffix.
- 2026-12-04T11:40:23Z [claude-1003066] note: Tests: al-ir tests/layout.rs (256u8, 0x100u8, 128i8, 4294967296u32, 2^64usize, repeat forms -> E_LITERAL_RANGE; 0u8 and 4294967296u64 keep their codes; 255u8/256/0xffu8/127i8/4294967295u32 accepted; position 2:13 and details checked). al-check unit_checks: result type and repeat in exec. Conformance: check/fail/array-length-literal-range.al, check/fail/repeat-count-literal-range.al, pass/literal-range-edges.al extended; README code table updated. The conformance failures were reproduced without the fix (got []).
- 2026-12-04T11:40:23Z [claude-1003066] done: Implemented in 0f955fb (fast-forwarded to main, pushed). make test-compiler and make test pass in the linked worktree; runtime untouched. Author and committer verified.
