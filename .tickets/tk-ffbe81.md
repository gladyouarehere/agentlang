---
id: tk-ffbe81
type: task
status: open
priority: medium
title: Package a native library for use from agentlang
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T17:32:58Z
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
