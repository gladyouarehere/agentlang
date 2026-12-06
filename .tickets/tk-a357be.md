---
id: tk-a357be
type: task
status: done
priority: medium
title: Play short PCM effects on Linux
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-06T03:00:08Z
created_by: release-planning
tags: linux-1.0, sound
depends_on: tk-9638dc, tk-6c8180
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
providers/ (optional Linux adapters) and runtime/platform/ for the import declarations. Own the sound cases and tests/e2e/linux-language/sound.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Feed generated PCM to a separately linked provider, assert exact frames against a test sink and record audible playback on Linux. Bound queued data, handle device loss and release resources on close.

## Verification
Provide and run sh tests/e2e/linux-language/sound.sh from the repository root.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
- 2026-12-06T03:00:08Z [codex-sound] claimed (ttl=10m)
- 2026-12-06T03:00:08Z [codex-sound] note: The fixed platform table required minimal sound registration in runtime/src/platform.c and the corresponding capability-list test update. The runtime keeps only the nonblocking client; the separately linked provider owns the audio library and bounded playback queue.
- 2026-12-06T03:00:08Z [codex-sound] done: Integrated as 66d5d4a558; sound, resources and FFI E2E pass on the qualified ASan/UBSan host; platform/capability tests and PCM loopback pass. The regular host is unqualified on this libc build.
