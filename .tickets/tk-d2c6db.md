---
id: tk-d2c6db
type: task
status: done
priority: high
title: Compose complete source fragments without losing comments or diagnostic locations
created_at: 2026-12-05T02:18:04Z
updated_at: 2026-12-05T02:34:29Z
created_by: codex
tags: v0.3, frontend
depends_on:
---

## Owned Files
`compiler/crates/al-syntax/src/project.rs` (new), `compiler/crates/al-syntax/src/lib.rs` (export), `compiler/crates/al-syntax/tests/project.rs` (new).

## Contract
Implement the in-memory composition primitive from DESIGN.md §10.1. Accept ordered, independently parsed program fragments with the original spans; assemble one ordinary `Program`, retaining item order, `focus`, `parts`, capability edit anchors and trivia. No filesystem, new AST/wire kind, synthetic filename comment or duplicate type checker. Reject a patch member with `E_FILE_KIND` at that member. The overall program's file-level anchor is the last member's real EOF, not a fictitious cross-file span.

## Acceptance Criteria
Demonstrate equal `.al` rendering and structural AST against a single-file oracle for headers, inline trailing comments, multiple intervening empty/comment-only members, final footer comments and no terminal newline. Unattached EOF comments carry forward before the next item's own leading comments; inline comments remain attached. Split declarations cannot become valid by concatenation. Assert member-local byte and Unicode positions and usable fix anchors; moving complete declarations between files without changing ordered items and trivia must not change the rendered program. Do not require a cell in every fragment.

## Verification
`cargo test --manifest-path compiler/Cargo.toml --locked -p al-syntax --test project --test roundtrip`.

## Log
- 2026-12-05T02:18:04Z [codex] created
- 2026-12-05T02:27:50Z [claude] claimed (ttl=2h)
- 2026-12-05T02:34:29Z [claude] note: Design choices (DESIGN.md 10.1 leaves these open): (1) The composed Program span is a zero-width span at the last member's EOF, also for one-member projects; a monolithic .al keeps the parser's 0..EOF file span. al-check's E_CELL_COUNT fallback for zero items (ir.ast.span) therefore lands at that EOF. (2) A pure patch member gets E_FILE_KIND at its 'patch' keyword with details {expected: program}, matching al-check's wording; a member mixing items and a patch keeps the parser's own E_FILE_KIND. (3) parse_project parses every member, reports diagnostics in member order, and yields (None, []) for an empty member list (the manifest guarantees >=1). compose_program(first, rest) takes non-empty input by type.
- 2026-12-05T02:34:29Z [claude] note: Note for tk-6e1188: al-check/al-ir sort diagnostics by span.start alone (e.g. al-check lib.rs:54, structure.rs:43, al-ir lower.rs:91), so errors from different members interleave by byte offset. Order by (member index, start) if member order matters in output. Verified: the shipped examples/work-queue project renders byte-identical to tests/projects/work_queue/expected.al (test in tests/project.rs).
- 2026-12-05T02:34:29Z [claude] done: Implemented in 98217b7 (on main): al_syntax::parse_project + compose_program. Passing: cargo test -p al-syntax --test project --test roundtrip (14+8), make test-compiler (389 passed).
