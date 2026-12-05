---
id: tk-0d4ad9
type: task
status: done
priority: high
title: Edit a running program in a local interactive session
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T20:22:53Z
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
- 2026-12-05T19:59:06Z [claude] claimed (ttl=2h)
- 2026-12-05T20:22:53Z [claude] note: Design choice (recorded per AGENTS.md): DESIGN.md had no interactive-session contract, so I specified one as §8.6.1 / A64 (A63 was taken by payload enums on origin/main). agentlang repl <target> [program] reuses the standalone eval/exec/call/state/source/apply/inspect/history/tick/pause/resume commands per line against the socket resolved at attach; no new host method or diagnostic code. Exact base: a program given at attach must have the live ir_hash (else E_PATCH_STALE_BASE), :source FILE writes live source + adopts its hash, :apply passes --base and advances it only on commit. Failed lines do not end the session; :quit/EOF exits 0. JSON mode: one envelope with per-line entries. Shared touch: compiler/crates/al-cli/src/output.rs (envelope_text factored out of emit), examples/counter/README.md section.
- 2026-12-05T20:22:53Z [claude] done: Implemented in 219a351 (fast-forwarded onto origin/main). Passing: sh tests/e2e/linux-language/repl.sh (4 cases: session_text, stale_base, session_json, attach_refused; 6 repeated runs), make test-compiler, make test (9/9 e2e incl. linux-language).
