---
id: tk-46b6af
type: task
status: open
priority: medium
title: Locate and correct a source error from the terminal
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T17:32:58Z
created_by: release-planning
tags: linux-1.0, errors
depends_on: tk-d2b234
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
compiler/crates/al-cli/. Own the errors cases and tests/e2e/linux-language/errors.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Break a call in the one-line program and a member in a multi-file project. Show path, line, excerpt and cause in human output, preserve the registered diagnostic and span in JSON, and run the corrected file.

## Verification
Provide and run sh tests/e2e/linux-language/errors.sh from the repository root. Run make test-compiler.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
