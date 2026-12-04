---
id: tk-a7eccc
type: task
status: done
priority: high
title: Tests: generated descriptor, typed-output determinism, native contract and stack bounds (v0.1 audit, round 2)
created_at: 2026-12-04T05:35:24Z
updated_at: 2026-12-04T06:08:44Z
created_by: claude
tags: testing, v0.1, codegen
depends_on:
---

## Goal
Close the code-generator gaps left after the second v0.1 audit pass (tk-b23522, `tests/verification/coverage.md` "Audit evidence").

## Dependencies
None (the code generator is implemented).

## Owned Files
compiler/crates/al-codegen-c/tests/ (including harness/), new fixtures there.

## Gaps (case key → missing variant)
- lang.determinism (§§2.1, 5.4, 5.7, 7.1): the typed output (reflective JSON of the state, e.g. through the mini host's state query) of two contexts whose padding bytes differ is byte-identical and contains no padding bytes or addresses; `descriptor.rs` compares struct fields only.
- abi.descriptor (§§6, 7.1): on the generated `check_invariants`, both invariants false → 0 and only the second false → 1 (today only all-pass −1 and a single failing invariant); state type tables including an `Option` payload offset and enum variant order compared with the IR/manifest layouts; a cell with and without `destroy` (descriptor hook non-null and null); a fresh bundle has null lineage and migration fields; counts, indices and layouts equal the manifest.
- artifact.native-contract (§6): `generated.c` contains exactly the fixed pragma block of DESIGN.md §6 and no other `#pragma`; an offset or size mismatch injected into a new (non-base) aggregate layout fails the C build at its `_Static_assert` (today only a base-IR size is tampered, `migrate_codegen.rs`).
- stack.object (§§5.1, 6, 7.1, 7.4; A28): assert the two §6 distances separately (frame to lowest access, frame to next checked frame), derived independently of the qualifier's own overhead constants; F accepted inclusive and F+16 rejected for a migration object (`al_g_migrate`/`al_m_*`) and for a unit object (`al_g_unit`), not only charge ranges; an unknown ABI/provider tuple (e.g. a non-x86-64 target) → `E_TARGET_UNSUPPORTED`.

## Acceptance
- Each item has a named test.
- `make test-compiler` passes with gcc and clang installed.
- Comment the new test names on tk-b23522 so the audit table (`tests/verification/coverage.md`, "Audit evidence") can point to them.

## Log
- 2026-12-04T05:35:24Z [claude] created
- 2026-12-04T05:57:35Z [codex-codegen] claimed (ttl=45m, pid=4062896)
- 2026-12-04T05:59:08Z [codex-codegen] note: §6 identifies warning classes, not literal pragma spellings. The test independently pins the existing shared gcc/clang spellings (including the two controls for unknown warnings), their prologue order, and rejects later pragma directives.
- 2026-12-04T06:08:44Z [codex-codegen] done: Implemented in 547d410; make test-compiler passed with GCC and Clang. Named evidence on tk-b23522.
