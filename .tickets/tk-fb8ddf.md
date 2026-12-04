---
id: tk-fb8ddf
type: bug
status: open
priority: medium
title: Preserve declaration order for typed struct JSON through CLI output
created_at: 2026-12-04T07:06:17Z
updated_at: 2026-12-04T07:18:44Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §§8.3,8.7: struct fields in state and unit values are written in declaration order, distinct from canonical hashed IR object-key sorting.

## Evidence at f4a3ccd
runtime/src/reflect.c:74–80 emits declaration order; compiler/crates/al-cli/src/client.rs:57 parses into serde_json::Value without the preserve_order feature (al-cli/Cargo.toml:16); output.rs:123–137 serializes the sorted map. al-cli/tests/cli_modules/units.rs:79–82 compares parsed objects.

## Impact and priority
MEDIUM (pre-v0.2): The CLI changes observable typed bytes from the host, even though tests comparing maps see them as equal.

## Acceptance Criteria
- Compare ordered key pairs of real CLI stdout with the corresponding wire state/unit result, including a nested struct declared out of lexical order. Ensure canonical IR hash key sorting remains unchanged.

## Owned Files
compiler/crates/al-cli/src/{client,output}.rs and command result handlers, al-cli integration tests

## Dependencies
None pending.

## Related history
Closed tk-22f831, tk-3398c4, tk-be4cdb.

## Log
- 2026-12-04T07:06:17Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
- 2026-12-04T07:18:44Z [codex] note: Additional f4a3ccd audit evidence: Direct production-host CLI probe: state type declared z, a; ordered pairs in agentlang --json state were a, z.
