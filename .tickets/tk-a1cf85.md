---
id: tk-a1cf85
type: bug
status: open
priority: high
title: Xvfb-based tests and the application benchmark can select the desktop's display :0 and lose their game window
created_at: 2026-12-06T07:54:41Z
updated_at: 2026-12-06T07:54:41Z
created_by: claude
model: claude-opus-5-5
tags: display, tests, flaky
depends_on:
---

Observed during the Linux 1.0 release qualification (tk-64cf92) on a Hyprland desktop with lazy XWayland. Hyprland serves :0 on /tmp/.X11-unix/X0_ and holds /tmp/.X0-lock (pid of Hyprland), but the filesystem socket /tmp/.X11-unix/X0 was missing and nothing listens on the abstract @/tmp/.X11-unix/X0. Xvfb here creates no lock files, so 'Xvfb -displayfd 3 ...' (bench/linux_application.py:292, tests/e2e/linux-language/game.sh, guide.sh, window.sh, render.sh, perf.sh) now always selects display 0; on exit it unlinks /tmp/.X11-unix/X0. In the second release run, bench/linux_application.py measure_game failed with 'game window not found; display_error=0, closed=False' on display :0 although the provider had opened the window; game.sh passed in the same run. Risks: a test Xvfb on :0 can delete or shadow the desktop's X socket, and concurrent agents' Xvfb instances can collide. Expected: tests select a private display that cannot be the desktop's (e.g. explicit high display numbers with retry, or verify SO_PEERCRED of the provider's connection too) and never unlink a socket they did not create. Check: with /tmp/.X11-unix/X0 absent, sh tests/e2e/linux-language/perf.sh passes 5 times in a row and does not use :0.

## Log
- 2026-12-06T07:54:41Z [claude] created
