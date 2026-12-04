---
id: tk-8dd4c2
type: task
status: done
priority: high
title: Tests: independent IR hash vectors, manifest target checks and structured checker details (v0.1 audit, round 2)
created_at: 2026-12-04T05:35:24Z
updated_at: 2026-12-04T05:58:32Z
created_by: claude
tags: testing, v0.1, compiler
depends_on:
---

## Goal
Close the IR, manifest and checker gaps left after the second v0.1 audit pass (tk-b23522, `tests/verification/coverage.md` "Audit evidence").

## Dependencies
None (al-ir and al-check are implemented).

## Owned Files
compiler/crates/al-ir/tests/, compiler/crates/al-ir/src/wire/tests.rs, compiler/crates/al-check/tests/.

## Gaps (case key → missing variant)
- ir.roundtrip, ir.hash-sensitivity (§3; A14, A19): a whole-file golden vector. For a fixed program assert the exact emitted `ir.json` bytes (byte-sorted keys, no insignificant whitespace) and that `ir_hash` equals the SHA-256 of exactly those bytes, computed independently of al-ir (e.g. `sha256sum`, `python3 -I -c 'import hashlib…'`, or a small test-local SHA-256). Recompute one signature hash from its canonical preimage including its domain tag (today `al-ir/tests/pipeline.rs:51` compares a bare literal).
- artifact.manifest (§§3, 6, 7.1): the serialized manifest states the LP64 little-endian target explicitly (assert the fields); the manifest validator (`al-ir/src/manifest.rs`) rejects another data model or endianness; a manifest whose projection diverges from `ir.json` is rejected and cannot substitute for the canonical IR. Commit 16e2305 changed only the lineage equality in `al-ir/tests/manifest.rs`.
- diag.fixes (§§5.3, 8.4): structured details name the actual conflict: `E_ALIAS_CONFLICT` details carry both conflicting paths and `E_TYPE_MISMATCH` details the expected and found types, asserted by exact value (today `al-check/tests/static_checks.rs` asserts only `details.is_object()`).

## Acceptance
- Each item has a named test.
- `make test-compiler` passes.
- Comment the new test names on tk-b23522 so the audit table (`tests/verification/coverage.md`, "Audit evidence") can point to them.

## Log
- 2026-12-04T05:35:24Z [claude] created
- 2026-12-04T05:53:41Z [codex-ir-vectors] claimed (ttl=45m, pid=4030188)
- 2026-12-04T05:55:29Z [codex-ir-vectors] note: The manifest parser validates the §6 IDL in isolation; its API does not receive ir.json. For the substitution case I will keep the forged projection IDL-valid and its ir_hash unchanged, test rejection at the IR decoder (both as the whole file and as extra projected data), and verify that decoding the real bytes reconstructs the original projection. This tests the artifact.manifest audit reading without adding a new bundle validation API.
- 2026-12-04T05:58:32Z [codex-ir-vectors] done: Implemented in c685e2b536, merged into main; make test-compiler passed. Test names recorded on tk-b23522.
