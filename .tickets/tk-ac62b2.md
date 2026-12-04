---
id: tk-ac62b2
type: bug
status: done
priority: medium
title: Emit the canonical IR bytes without adding whitespace in plain ir and source --ir
created_at: 2026-12-04T07:06:17Z
updated_at: 2026-12-04T12:58:54Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §3 defines canonical bytes without insignificant whitespace and sha256(ir.json)==ir_hash; ir emits canonical IR and source --ir the live ir.json (§8.2–8.3).

## Evidence at f4a3ccd
compiler/crates/al-cli/src/output.rs:152–153 adds a newline to plain ir output; al-cli/tests/cli.rs:348–351 explicitly expects it, and :801–802 checks only the live format name. Bundle ir.json is written from unmodified canonical bytes (al-codegen-c/src/bundle.rs:281).

## Impact and priority
MEDIUM (pre-v0.2): Hashing the CLI output directly fails to reproduce ir_hash; parsing JSON hides the altered byte sequence.

## Acceptance Criteria
- Redirect plain ir and live source --ir. Both must byte-compare equal to the corresponding ir.json and SHA-256 equal ir_hash. Keep the line-terminated CLI --json envelope.

## Owned Files
compiler/crates/al-cli/src/output.rs and commands/{ir,source}.rs, al-cli/tests/cli.rs

## Dependencies
None pending.

## Related history
Closed tk-be4cdb, tk-91f305.

## Log
- 2026-12-04T07:06:17Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
- 2026-12-04T07:18:44Z [codex] note: Additional f4a3ccd audit evidence: Direct CLI probe: offline ir and live source --ir each hashed to 0fcaed49c66c2660c1c0f6cf77612d6a7930a67e1f991a61ee04cb285b780112. Removing exactly the final LF yielded the reported 9b084294772b763dd022c86c2d402c5f3ec18b0a303af171d23e759ef106469d for both.
- 2026-12-04T12:46:37Z [claude] claimed (ttl=1h, pid=1114158)
- 2026-12-04T12:58:54Z [claude] note: Scope note: source text mode is now byte-exact for both formats (al and --ir); the host's canonical .al already ends in LF, so fmt and source still give the same bytes (DESIGN §3). Shared touch outside the owned files: al-cli/Cargo.toml gets sha2 as a dev-dependency (already a workspace dependency) for the SHA-256 test check; Cargo.lock adds only that edge.
- 2026-12-04T12:58:54Z [claude] done: Implemented in 50d473b (merged to main). Plain ir and source --ir now print the canonical bytes with no LF added; tests check that plain ir equals the bundle's ir.json, that sha256(plain ir) and sha256(live source --ir) equal ir_hash, and that the --json envelope is still one terminated line. make test-compiler and make test pass; the live suite ran (not skipped).
