---
id: tk-e8ba97
type: task
status: open
priority: medium
title: Grow and iterate typed sequences
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T17:32:58Z
created_by: release-planning
tags: linux-1.0, seq
depends_on: tk-6c8180, tk-d9d7e5
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
compiler/crates/{al-syntax,al-ir,al-check,al-codegen-c}/ and tests/conformance/, runtime/{src,include,platform,tests}/. Own the seq cases and tests/e2e/linux-language/seq.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Build a sequence larger than its initial allocation, remove elements and traverse it. Cover checked bounds, deterministic iteration, owned elements, invalidated borrows, allocation failure and checkpoint migration.

## Verification
Provide and run sh tests/e2e/linux-language/seq.sh from the repository root. Run make test-compiler. Run make -C runtime test asan check-compilers.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
