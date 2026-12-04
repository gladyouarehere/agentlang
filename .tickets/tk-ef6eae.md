---
id: tk-ef6eae
type: idea
status: cancelled
priority: low
title: Language: payload-carrying enums & full pattern matching
created_at: 2026-12-03T01:37:23Z
updated_at: 2026-12-04T19:52:22Z
created_by: design-review
tags: language, design, idea-archive, unscheduled
depends_on:
---

## Goal
Algebraic data types: enums whose variants carry payloads, and full pattern matching with exhaustiveness checking. v0.1 has C-like enums and `Option<T>` as a special case; real programs (messages, protocol states, parse results, error values) need sum types, and they are the natural replacement for sentinel values and tag-plus-union idioms.

## Dependencies
- All v0.1 compiler tickets. Requires a design amendment (grammar, layout, hashing, JSON encoding, migration rules).

## Sketch
1. **Declaration:** `enum Shape { Circle { r: f32 }, Rect { w: f32, h: f32 }, Empty }`. Layout: `u32` tag plus a union of the payload structs, with every offset in the manifest and `_Static_assert`ed. `Option<T>` becomes an ordinary generic enum (see ``tk-19b2b0``) with its current layout kept as a special case, so v0.1 state stays readable.
2. **Patterns:** variant patterns with field bindings, literals, `_`, nested patterns; bindings are by copy for `Copy` payloads and second-class borrows otherwise (a `match` arm may bind `inout` to a payload field of a mutable place — exclusivity rules apply to the scrutinee path).
3. **Exhaustiveness and usefulness checking** with diagnostics that list the missing patterns; this is where an agent is told every place that needs updating after adding a variant.
4. **`Result<T, E>`** as a library enum and a `?`-like early-return form, replacing traps for *expected* failures (I/O, parsing).
5. **Migration:** derivation by variant name, fieldwise within each variant; a removed variant requires an explicit `migrate`; the reflective walker, JSON encoding (`{"Circle": {"r": 1.0}}`), and checkpoint format gain the union case.
6. **Hashing:** variant names, payload field names, and types, in declaration order.

## Acceptance Sketch
- After the design amendment, include these tests: Cover each payload layout and match arm, missing cases after adding a variant, owned payload lifetime, and migration of live values of every old variant. Compare reflection and checkpoint round trips.

A message-processing cell uses a payload enum; a live patch adds a variant and a payload field to another variant, with a derived migration for stored values, and the checker points to every non-exhaustive `match` in inherited code.

## Log
- 2026-12-03T01:37:23Z [design-review] created
- 2026-12-03T01:47:05Z [design-review] updated
- 2026-12-03T05:07:02Z [design-review] updated
- 2026-12-03T16:37:04Z [codex] updated
- 2026-12-04T19:52:22Z [release-planning] updated
- 2026-12-04T19:52:22Z [release-planning] cancel: Moved to the unversioned idea pool in DESIGN.md §10. Cancelled as an implementation assignment, not rejected as an idea. Preserve this sketch and its acceptance notes; schedule only after a design amendment and real task dependencies.
