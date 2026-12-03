---
id: tk-acc2b3
type: task
status: done
priority: high
title: al-check: enforce call capabilities, entry ceilings and invariant purity
created_at: 2026-12-03T21:40:15Z
updated_at: 2026-12-03T21:46:38Z
created_by: codex
tags: verifier, capabilities
---

Subtask of tk-ef54da, requirement 4 (DESIGN §5.5).

## Dependencies
- tk-032412, tk-6e139b, tk-1f0411 (done).

## Owned Files
compiler/crates/al-check/src/caps.rs and tests/caps.rs; share lib.rs, syntax locations and IR traversal for integration.

## Acceptance Criteria
Check all call expressions against declared caps including nested calls and forward helpers. Validate declared cap names against the selected platform, enforce cell ceiling for hooks and entries and purity of invariants; warn on unused function caps. Report source-ordered registered diagnostics at corpus positions and offer applicable missing-cap fixes. Run relevant conformance fixtures and positive neighbors.

## Log
- 2026-12-03T21:40:15Z [codex] created
- 2026-12-03T21:40:15Z [codex] claimed (ttl=45m, pid=975827)
- 2026-12-03T21:46:38Z [codex] done: Implemented in 9124ba2. cargo test --workspace: 58 passed, including forward/nested calls, hook/entry ceilings, invariant purity, exact spans and rechecked edits on commented clauses.
