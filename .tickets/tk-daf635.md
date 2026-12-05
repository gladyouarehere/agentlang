---
id: tk-daf635
type: task
status: cancelled
priority: medium
title: Support extensible generic dispatch in live programs
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T17:40:25Z
created_by: release-planning
tags: dispatch
depends_on: tk-4efdc1, tk-238334, tk-ae7737
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
compiler/crates/{al-syntax,al-ir,al-check,al-codegen-c}/ and tests/conformance/, runtime/{src,include,platform,tests}/. Own the dispatch cases and tests/e2e/linux-language/dispatch.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Port a reference program that adds a new shape and specializes an operation while the process runs. Demonstrate deterministic method resolution, diagnostics for ambiguity and behavior of old instances after the edit.

## Verification
Provide and run sh tests/e2e/linux-language/dispatch.sh from the repository root. Run make test-compiler. Run make -C runtime test asan check-compilers.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
- 2026-12-05T17:40:25Z [release-planning] cancel: Withdrawn under A60. Linux 1.0 is qualified by writing and live-editing applications. This comparison-derived assignment is retired.
- 2026-12-05T17:40:25Z [agent] updated
