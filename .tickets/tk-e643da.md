---
id: tk-e643da
type: task
status: done
priority: medium
title: Use files and directories from a Linux program
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-06T05:28:48Z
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
- 2026-12-06T05:08:08Z [omp-files] claimed (ttl=45m)
- 2026-12-06T05:11:41Z [omp-files] note: Interpretation of the ticket: the acceptance workload is a run-once Linux command-line program. Filesystem syscalls can block even with O_NONBLOCK, so the initial imports are run-once-only like DESIGN 10.6.4; live cells must not execute them on the cell stack. File names are relative to an explicitly configured directory grant and cannot traverse symlinks or parent components. Is live-cell file I/O intended as an additional acceptance requirement?
- 2026-12-06T05:19:04Z [omp-files] note: The new published imports raise the qualified service count above the existing hard limit of 64. The host then refuses every cell with E_TARGET_UNSUPPORTED/profile_incomplete despite a valid generated profile. A minimal shared touch to runtime/qualification/profile.c will size its service list from the compiled registry; the end-to-end file test exercises production host admission.
- 2026-12-06T05:28:48Z [omp-files] done: Implemented in 4e875721aacebce1e11b09da0eecb5c8241300a4 and integrated into origin/main; filesystem end-to-end, make -C runtime test asan check-compilers, and al-check platform/caps tests pass.
