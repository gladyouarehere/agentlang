---
id: tk-a6dc79
type: task
status: open
priority: medium
title: Specify how apply handles valid full-source edits its patch grammar cannot express
created_at: 2026-12-04T06:57:56Z
updated_at: 2026-12-04T07:11:55Z
created_by: codex
tags: v0.1-audit, design-decision, pre-v0.2
depends_on:
---

## Requirement
DESIGN.md §§3 and 8.3 promise a canonical full-source edit workflow; §4.5 only permits selected patch items. tk-f05768 requires exactness up to item order and comment-only edits; it reserves E_INTERNAL for a bug in the diff.

## Evidence at f4a3ccd
compiler/crates/al-check/src/diff.rs:33–35 and :88–94 return E_INTERNAL for edits to a file footer/cell declaration comment or removal of a caps member. compiler/crates/al-check/tests/diff.rs:180–188 checks these edits type-check but explicitly expects E_INTERNAL. Function comments instead have an exactness test in the same file.

## Impact and priority
MEDIUM (pre-v0.2): An ordinary edit to documentation on the cell itself is classified as a compiler defect. Silently dropping trivia or changing a cap ceiling is not an exact application.

## Acceptance Criteria
- Decide the representable subset explicitly (§§3, 4.5, 8.3, §11 if amended). Either support these edits through the defined patch representation or provide a documented, actionable user diagnostic; reserve E_INTERNAL for a broken invariant. No silent loss of intent or grants.
- Exercise cell doc comment, file footer and removing an empty explicit caps clause through source → apply --dry-run/--emit-patch. On success check canonical source and hash; on intentional refusal check diagnostic, actionable location and unchanged live history. Keep representable function comments working.

## Owned Files
DESIGN.md §§3, 4.5, 8.3–8.4, 11; compiler/crates/al-check/src/diff.rs and tests/diff.rs; compiler/crates/al-cli/src/commands/apply/; tests/e2e/apply/.

## Dependencies
None pending.

## Related history
tk-f05768, tk-2dc702 (closed).

## Log
- 2026-12-04T06:57:56Z [codex] created
- 2026-12-04T07:11:55Z [codex] updated
