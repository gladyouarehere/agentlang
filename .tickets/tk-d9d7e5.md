---
id: tk-d9d7e5
type: task
status: open
priority: high
title: Carry data in enum variants and match exhaustively
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T17:32:58Z
created_by: release-planning
tags: linux-1.0, variants
depends_on: tk-d2b234
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
compiler/crates/{al-syntax,al-ir,al-check,al-codegen-c}/ and tests/conformance/, runtime/{src,include,platform,tests}/. Own the variants cases and tests/e2e/linux-language/variants.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Model a parse result with a numeric success and error position. Reject missing arms and wrong payloads, round-trip active variants through IR, state inspection and a schema migration. Cover owned payload move rules.

## Verification
Provide and run sh tests/e2e/linux-language/variants.sh from the repository root. Run make test-compiler. Run make -C runtime test asan check-compilers.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
