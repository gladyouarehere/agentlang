---
id: tk-4ad2a8
type: bug
status: done
priority: high
title: Resolve historical type annotations on migration locals before C lowering
created_at: 2026-12-04T07:05:12Z
updated_at: 2026-12-04T14:14:20Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §§3,4.9,6: a matching abbreviated old type hash is valid wherever the old type is used inside migrate, including a let annotation.

## Evidence at f4a3ccd
compiler/crates/al-codegen-c/src/lower.rs:371–379 uses the written local annotation as a C type key; migrate.rs:111–126,146–152 maps checked expression types, not annotations. types.rs:39–44,59–62 expects actual layout keys. al-ir/tests/pipeline.rs:94–109 exercises the exact input only at IR level.

## Impact and priority
HIGH (pre-v0.2): Valid, verified migration source can hit a missing-layout failure during bundle generation.

## Acceptance Criteria
- Generate and execute a migration with an old enum local annotated with a valid abbreviated old hash. Cover different old/new layouts and a shared layout; wrong hashes remain verifier errors.

## Owned Files
compiler/crates/al-codegen-c/src/{lower,migrate,types}.rs, al-codegen-c/tests/migrate_codegen.rs

## Dependencies
None pending.

## Related history
Closed tk-032412, tk-c935fa.

## Log
- 2026-12-04T07:05:12Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
- 2026-12-04T14:06:36Z [claude] claimed (ttl=2h, pid=1297031)
- 2026-12-04T14:12:12Z [claude] heartbeat (ttl=1h)
- 2026-12-04T14:14:20Z [claude] done: Implemented in de5ded2: migration let annotations Name#<abbrev> are respelled via the checker's resolved old identities (CheckedBody.old_types) to the migration type key (shared new type on equal full hash, else Name#<full>); unresolved keys are E_INTERNAL instead of a panic. Test migration_locals_annotated_with_an_abbreviated_old_hash_build_and_run covers scalar/array/option old enum locals, changed and shared layouts, ASan/UBSan, and E_PATCH_HASH_MISMATCH for a wrong prefix. make test-compiler passes.
