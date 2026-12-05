---
id: tk-fe7c79
type: task
status: cancelled
priority: medium
title: Supply exact arithmetic for Lisp workloads
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T17:40:25Z
created_by: release-planning
tags: numbers
depends_on: tk-ae7737
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
stdlib/ (new library sources), compiler/crates/{al-syntax,al-ir,al-check,al-codegen-c}/ and tests/conformance/, runtime/{src,include,platform,tests}/. Own the numbers cases and tests/e2e/linux-language/numbers.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Port arbitrary-precision integer and rational computations exceeding machine width; compare normalized exact results with SBCL including negative operands, zero denominator and memory limits. Specify layouts and checkpoint behavior before exposing types.

## Verification
Provide and run sh tests/e2e/linux-language/numbers.sh from the repository root. Run make test-compiler. Run make -C runtime test asan check-compilers.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
- 2026-12-05T17:40:25Z [release-planning] cancel: Withdrawn under A60. Linux 1.0 is qualified by writing and live-editing applications. This comparison-derived assignment is retired.
- 2026-12-05T17:40:25Z [agent] updated
