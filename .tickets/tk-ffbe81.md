---
id: tk-ffbe81
type: task
status: done
priority: medium
title: Package a native library for use from agentlang
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-06T02:55:58Z
created_by: release-planning
tags: linux-1.0, ffi
depends_on: tk-9638dc, tk-68832a
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
providers/ (optional Linux adapters) and runtime/platform/ for the import declarations, stdlib/ (new library sources). Own the ffi cases and tests/e2e/linux-language/ffi.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Ship a minimal external provider example built outside runtime/. Register typed imports, call from two projects and reject a mismatched signature or missing grant before invocation. Document ownership at the native boundary.

## Verification
Provide and run sh tests/e2e/linux-language/ffi.sh from the repository root.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
- 2026-12-06T02:35:06Z [codex-linux] claimed (ttl=45m)
- 2026-12-06T02:38:48Z [codex-linux] note: Question: A67 forbids extern declarations inside named libraries, and the CLI/host use a fixed platform rather than a runtime plugin loader. Interpretation consistent with §8.5 and A71: package the existing, explicitly registered event provider as a separately built native library, reuse its typed root-level declarations in two projects, and keep imports/grants and resource ownership unchanged; no arbitrary native-symbol binding or new module exception. The unavoidable shared touches are runtime/src/platform.c and runtime/Makefile to link that provider. Existing ticket tk-f7efe2 reports that the current glibc prevents production-host qualification; the end-to-end proof must not use a fixture host.
- 2026-12-06T02:50:58Z [codex-linux] done: Integrated as 1943dc21210d678833c6496b134259136c7771c8 on both main remotes. Passed ffi.sh, resources.sh, the focused platform test, and the clang ASan/UBSan platform test. The end-to-end host used the signed, previously qualified glibc build d320029a; the current system glibc qualification issue remains tracked in tk-f7efe2.
- 2026-12-06T02:55:58Z [omp-ticket] note: A downstream compiler test fails to link after the provider move: see tk-73f187 for the focused reproducer and the similarly structured benchmark host.
