---
id: tk-46b6af
type: task
status: done
priority: medium
title: Locate and correct a source error from the terminal
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T19:28:31Z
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
- 2026-12-05T19:14:47Z [claude] claimed (ttl=2h)
- 2026-12-05T19:20:51Z [claude] note: Reading of DESIGN §8.4 (recorded per AGENTS.md): 'all diagnostics are reported' covers independent errors, not follow-ons. A call that already failed (E_UNKNOWN_NAME, E_ARG_COUNT) has no known parameter types, so its string-literal arguments no longer add E_STR_NOT_STORABLE; non-literal arguments are still checked. E_UNKNOWN_NAME for an unqualified callee now spans the callee name instead of the whole call (start unchanged). E_ARG_COUNT message uses the singular for 1. Shared touch outside al-cli: compiler/crates/al-check/src/body.rs (call()), plus two conformance cases check/fail/println-{misspelled,argument-count}.al that pin the exact diagnostic list.
- 2026-12-05T19:28:31Z [claude] done: Implemented in b9ea549 (integrated into origin/main). sh tests/e2e/linux-language/errors.sh (7 cases), make test-compiler, make test pass; one pre-existing root-only rpc SKIP.
