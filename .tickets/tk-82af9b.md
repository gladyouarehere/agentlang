---
id: tk-82af9b
type: task
status: done
priority: medium
title: Tests: code generator and bundle gaps from the v0.1 audit
created_at: 2026-12-04T03:49:28Z
updated_at: 2026-12-04T04:51:00Z
created_by: claude
tags: testing, v0.1, codegen
depends_on:
---

## Goal
Close the code-generator and bundle coverage gaps from the v0.1 audit (tk-b23522, `tests/verification/coverage.md` "Audit evidence").

## Dependencies
None. Coordinate with tk-6d7506 / tk-06326c / tk-c3bac3 (codegen performance work) only if they touch the same test files.

## Owned Files
compiler/crates/al-codegen-c/tests/** (including harness/ and numeric_differential/).

## Gaps
- lang.ownership-exits (§4.7, §7.7): a trap on an owned-local path (break/continue/early return) with the domain tally checked after the trap.
- lang.determinism (§5.7): two contexts with independently allocated, differently padded but logically equal state and identical inputs give identical state/output/first trap; interleaving a context with distinct inputs/import slots leaks nothing. Today only build determinism is tested.
- num.integer-differential: a negative control (an intentionally wrong expectation must fail the harness); put the toolchain in the mismatch message.
- num.float-precision (§4.8): compare IEEE bit patterns and signed zero (the JSON subset comparison cannot see `0x4b800000` vs a neighbour or `-0.0`); include the literal `(1+2^-23)*(1-2^-23)-1` f32 no-contraction case.
- abi.descriptor (§6, §7.1): `check_invariants` returns -1 when all pass; `in str` passed by value with an embedded NUL; the same descriptor driven with two independently supplied contexts.
- artifact.identity-publish (§6): a failing `$CC` leaves the previous binary in place; `ir.json`/`source.al` equal the bytes embedded in the descriptor.
- artifact.native-contract (§6): the symbol-table check fails loudly (or is reported as skipped by name) when `nm` is missing, and checks for writable per-cell globals/TLS.
- stack.object (§7.4, A28): F = 256 KiB inclusive accept/reject on a real final object (only synthetic assembly in runtime/qualification/test_check.py); spills/aggregate return/wrappers; the unit-wrapper and migration bounds, not only their presence.
- migration.partial-retry (§4.9): trap at a later element index than 2; cloned arenas own independent buffers.
- migration.counter: assert equal IR bytes, not only equal ir_hash.

## Acceptance
- Named tests for each item; `cargo test -p al-codegen-c --locked` passes with gcc and clang available.
- Comment the test names on tk-b23522.

## Log
- 2026-12-04T03:49:28Z [claude] created
- 2026-12-04T03:59:46Z [claude] note: Also from the audit: UNIT-check — show that a compiled eval/exec unit does not depend on symbols of the active cell .so (al-codegen-c/tests/unit_codegen.rs).
- 2026-12-04T04:39:07Z [codex-codegen] claimed (ttl=1h)
- 2026-12-04T04:51:00Z [codex-codegen] done: Implemented in a6d6891; cargo test -p al-codegen-c --locked: 63 passed. Named cases recorded on tk-b23522.
