---
id: tk-cb5d0f
type: bug
status: done
priority: medium
title: Preserve source symlinks when formatting in place
created_at: 2026-12-04T02:54:44Z
updated_at: 2026-12-04T02:56:47Z
created_by: codex
tags: cli, formatter
depends_on: tk-be9c4f
---

## Goal
fmt --write reads through a symlink, but passes the link path to write_atomic, whose rename replaces the link and leaves its target unformatted. Update the source file without replacing the link; retain atomic publication and source permissions. Do not change bundle publication semantics.

## Dependencies
- tk-be9c4f (formatter permission preservation).

## Owned Files
compiler/crates/al-cli/src/commands/fmt.rs, compiler/crates/al-cli/src/pipeline.rs if needed, compiler/crates/al-cli/tests/cli.rs.

## Acceptance Criteria
Format noncanonical input through a chain of relative symlinks to a private regular file. Both link destinations and the target permissions survive, the target receives canonical bytes, and another write reports no change. A broken symlink must produce a structured failure without replacing the link.

## Log
- 2026-12-04T02:54:44Z [codex] created
- 2026-12-04T02:54:44Z [codex] claimed (ttl=30m)
- 2026-12-04T02:55:38Z [codex] note: §8.3 specifies in-place formatting but not symlink semantics. fmt already reads through symlinks, so --write resolves the same target before reading and replaces it atomically; reports keep the user-supplied path. Bundle output publication is unchanged.
- 2026-12-04T02:56:47Z [codex] done: Implemented in bd14a59d8f. Formatter CLI tests passed on integrated main: chained and broken symlinks, permissions, canonical output, idempotent write, check and print.
