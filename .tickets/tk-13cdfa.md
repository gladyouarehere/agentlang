---
id: tk-13cdfa
type: task
status: open
priority: medium
title: Settle derived composite conversions for Handle retargeting
created_at: 2026-12-04T07:05:12Z
updated_at: 2026-12-04T07:11:56Z
created_by: codex
tags: v0.1-audit, design-decision, pre-v0.2
depends_on:
---

## Requirement
DESIGN §4.9 rule 3 permits retargeting when M(element-old,element-new) is defined in this patch; the implementation interprets defined as an explicitly written element conversion.

## Evidence at f4a3ccd
compiler/crates/al-check/src/migrate.rs:148–161 derives conversions recursively for option/array/arena, while the handle branch consults only the table of explicit user pairs. al-check/tests/patch_checks.rs:568,602 covers directly named elements.

## Impact and priority
MEDIUM (pre-v0.2): A composite element may migrate structurally while handles to that same element cannot be retargeted. Resolve whether defined includes derivation; do not silently change root conversion semantics.

## Acceptance Criteria
- Specify the interpretation in §4.9/§11, preferably admitting the already-derivable element map. Check an arena and handles to optional renamed elements together; handles copy bits and must never execute the element conversion.

## Owned Files
DESIGN.md §§4.9,11; compiler/crates/al-check/src/migrate.rs, al-check patch tests and migration conformance

## Dependencies
None pending.

## Related history
Closed tk-2192cf, tk-c935fa.

## Log
- 2026-12-04T07:05:12Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
