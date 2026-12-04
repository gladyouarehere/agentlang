---
id: tk-be9c4f
type: bug
status: done
priority: high
title: Preserve private source-file permissions across fmt --write
created_at: 2026-12-04T02:49:37Z
updated_at: 2026-12-04T02:51:31Z
created_by: codex
depends_on: tk-be4cdb, tk-b077e4
---

## Goal
Formatting a private source file must not make it readable by additional users. fmt --write calls write_atomic, whose temporary file is created with the process default creation mode rather than the existing regular file mode. Fix atomic byte-file replacement at the shared helper, without changing CLI syntax or the mode policy for new public build outputs.

## Dependencies
- tk-be4cdb (CLI), tk-b077e4 (atomic bundle publisher), both implemented.

## Owned Files
compiler/crates/al-codegen-c/src/bundle.rs and compiler/crates/al-cli/tests/cli.rs.

## Acceptance Criteria
Under a conventional umask (022), formatting changed source with mode 0600 keeps it 0600 and formatting changed source with mode 0640 keeps it 0640. The formatted content must be canonical. Do not write private bytes to a broadly readable temporary file before publication. Keep the existing atomic rename and default creation policy when no destination exists.

## Log
- 2026-12-04T02:49:37Z [codex] created
- 2026-12-04T02:49:44Z [codex] claimed (ttl=30m)
- 2026-12-04T02:51:31Z [codex] done: Implemented in 082d08d. fmt preserved 0600 and 0640 under umask 022; fresh bundle source remained 0644. Formatter, bundle build and loaded-bundle rebuild tests passed.
