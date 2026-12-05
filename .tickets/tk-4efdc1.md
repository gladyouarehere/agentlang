---
id: tk-4efdc1
type: task
status: open
priority: medium
title: Pass callable values with owned captured data
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T17:32:58Z
created_by: release-planning
tags: linux-1.0, functions
depends_on: tk-d9d7e5, tk-68832a
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
compiler/crates/{al-syntax,al-ir,al-check,al-codegen-c}/ and tests/conformance/, runtime/{src,include,platform,tests}/. Own the functions cases and tests/e2e/linux-language/functions.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Map a captured offset over inputs. Reject escaped borrows, resolve calls symbolically across redefinition and specify migration or rejection for changed capture layout and signatures. Round-trip a stored callable without serializing native addresses.

## Verification
Provide and run sh tests/e2e/linux-language/functions.sh from the repository root. Run make test-compiler. Run make -C runtime test asan check-compilers.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
