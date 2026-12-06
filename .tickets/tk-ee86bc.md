---
id: tk-ee86bc
type: task
status: done
priority: medium
title: Open a Linux window and receive keyboard input
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-06T03:39:37Z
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
- 2026-12-06T03:07:51Z [codex-window] claimed (ttl=45m)
- 2026-12-06T03:09:55Z [codex-window] note: §10.6 names window/input outcomes but does not fix a provider ABI. I am choosing an optional SDL2 display process with bounded, nonblocking per-window sockets and typed host resource handles; runtime/src/platform.c needs the same minimal registry/include touches as the existing sound provider. Events and resource lifetime will be specified in DESIGN.md.
- 2026-12-06T03:14:08Z [codex-window] note: The existing runtime/tests/test_platform.c enumerates every capability and dispatches every non-resource import; adding the window registry also requires updating those existing assertions. This is the minimal shared test touch.
- 2026-12-06T03:15:02Z [codex-window] heartbeat (ttl=45m)
- 2026-12-06T03:30:43Z [codex-window] note: Integrated the already-landed TCP registry and renumbered the window specification to §10.6.16/A77. A real native Wayland smoke showed a mapped window, resize notification and removal after host shutdown; the original host profile was unqualified on the installed glibc, so that smoke used the qualified ASan/UBSan host.
- 2026-12-06T03:39:37Z [codex-window] done: Implemented and integrated in 390ca07ae5: window.sh on Xvfb, poll/sound/tcp regressions, platform tests, ASan/UBSan and native Wayland smoke passed.
