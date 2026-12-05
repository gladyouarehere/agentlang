---
id: tk-0d4ad9
type: task
status: open
priority: high
title: Edit a running program in a local interactive session
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T17:32:58Z
created_by: release-planning
tags: linux-1.0, repl
depends_on: tk-d2b234, tk-46b6af
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
compiler/crates/al-cli/, examples/. Own the repl cases and tests/e2e/linux-language/repl.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Start the existing counter, attach, inspect state, evaluate and call, edit a source function and observe retained state. Intentionally enter an invalid expression, correct it in the same session and exit cleanly. Reuse typed eval/exec/call and exact-base updates.

## Verification
Provide and run sh tests/e2e/linux-language/repl.sh from the repository root. Run make test-compiler.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
