---
id: tk-d2c6db
type: task
status: open
priority: high
title: Compose complete source fragments without losing comments or diagnostic locations
created_at: 2026-12-05T02:18:04Z
updated_at: 2026-12-05T02:18:04Z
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
