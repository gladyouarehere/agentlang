---
id: tk-aaa7c3
type: bug
status: done
priority: medium
title: Runtime incremental build includes event dependency paths from the wrong directory
created_at: 2026-12-06T06:02:26Z
updated_at: 2026-12-06T06:26:59Z
created_by: codex-linux1-1095542
model: openai-codex/gpt-6.1-terra
tags: build
depends_on:
---

Reproduction: from the repository root, run `make -C runtime BUILD="$PWD/build/event-repro" all` twice. The first build creates the event provider dependency file; the second fails with `No rule to make target event.c` because runtime/Makefile includes a provider-generated dependency file whose source prerequisites are relative to providers/event, not runtime. A repeated build with no changes should succeed, and changes to the provider sources should still rebuild it.

## Log
- 2026-12-06T06:02:26Z [codex-linux1-1095542] created
- 2026-12-06T06:13:39Z [claude] claimed (ttl=1h)
- 2026-12-06T06:26:59Z [claude] done: Implemented in 4824975 on main. runtime/Makefile no longer includes the event provider's .d files (paths relative to providers/event); the provider rules always delegate to providers/event/Makefile (FORCE; -B when runtime/Makefile changed). Verified: repeated absolute-BUILD build succeeds and leaves the archive untouched; touching event.c, a runtime header or runtime/Makefile rebuilds the provider. runtime test now repeats the build by its absolute path (old Makefile fails it). make -C runtime test asan check-compilers and make test-compiler pass. make test: all suites pass except linux-language/guide.sh, which exits 1 here because Xvfb is missing (pre-existing, filed as tk-2299cb).
