---
id: tk-ee86bc
type: task
status: open
priority: medium
title: Open a Linux window and receive keyboard input
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T17:32:58Z
created_by: release-planning
tags: linux-1.0, window
depends_on: tk-9638dc, tk-0da902
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
providers/ (optional Linux adapters) and runtime/platform/ for the import declarations. Own the window cases and tests/e2e/linux-language/window.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Publish a separately linked optional Linux display provider. Open a visible window, deliver press/release, resize and close events, and release resources. Exercise events on a virtual display and record a real-window smoke run.

## Verification
Provide and run sh tests/e2e/linux-language/window.sh from the repository root.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
