---
id: tk-e643da
type: task
status: open
priority: medium
title: Use files and directories from a Linux program
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T17:32:58Z
created_by: release-planning
tags: linux-1.0, files
depends_on: tk-9638dc, tk-18cbf9, tk-5a6d09
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
runtime/{src,include,platform,tests}/, stdlib/ (new library sources). Own the files cases and tests/e2e/linux-language/files.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Write, reopen, enumerate, rename and delete a temporary file using granted paths. Exercise denied access, missing files, EOF and short writes. Run operations through the published platform imports.

## Verification
Provide and run sh tests/e2e/linux-language/files.sh from the repository root. Run make -C runtime test asan check-compilers.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
