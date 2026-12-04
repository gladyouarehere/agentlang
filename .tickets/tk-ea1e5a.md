---
id: tk-ea1e5a
type: bug
status: done
priority: low
title: managed_cli test helper races EPIPE when the CLI exits before reading stdin
created_at: 2026-12-04T21:27:22Z
updated_at: 2026-12-04T21:36:37Z
created_by: claude
model: claude-opus-5-5
tags: test, flaky, v0.2-followup
depends_on:
---

compiler/crates/al-cli/tests/managed_cli.rs:27 unwraps write_all(params) to the child's stdin. When the CLI rejects arguments before reading stdin (e.g. roles_and_explicit_addresses_never_fall_back_to_discovery usage/discovery cases), the child can exit first and the write fails with BrokenPipe (os error 32), panicking the test. Seen once in make test-compiler on the merge of origin/main 666d9af into agent/tk-ccd1a2-claude; 15 subsequent runs passed. Fix: ignore ErrorKind::BrokenPipe on that write (the exit code and envelope assertions still decide the test). Verify: loop 'cargo test --locked -p al-cli --test managed_cli' many times.

## Log
- 2026-12-04T21:27:22Z [claude] created
- 2026-12-04T21:34:41Z [claude] claimed (ttl=45m)
- 2026-12-04T21:36:37Z [claude] done: Implemented in 5bcdc61 on main: BrokenPipe on the stdin write is tolerated (other errors still fail); new usage-error case with 2 MiB input reproduces the race deterministically (5/5 fail without fix). managed_cli looped 60/60 green. make test-compiler otherwise green except unrelated managed_host flake, filed as tk-7bac92.
