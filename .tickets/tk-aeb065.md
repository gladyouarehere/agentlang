---
id: tk-aeb065
type: task
status: done
priority: high
title: Validate one saved managed source against a pristine authoring base
created_at: 2026-12-05T05:56:27Z
updated_at: 2026-12-05T06:26:57Z
created_by: codex
model: openai-codex/gpt-6.2-astra
tags: v0.5
depends_on:
---

Implement the local base check of DESIGN.md §10.4/A54. It is not a new managed endpoint or an authentication mechanism.

## Owned Files
`compiler/crates/al-cli/src/commands/prepare_base.rs` (new, including its focused tests); one private module declaration in `commands/mod.rs`; expose `diff::base` to its siblings if needed. No runtime, service or protocol changes.

## Acceptance
- Read one explicit regular file without blocking on special inputs. Bound actual bytes read (16 MiB including whitespace). Strict successful §8.3 managed source envelope: `command:"managed"`, `ok:true`, `diagnostics:[]`, and the existing `SourceResult` fields, reject missing/extra/duplicate keys, trailing JSON, invalid encodings, oversized text (>1 MiB), wrong hash spelling or non-u64 commit ids.
- Check the untouched program or ordered `.alproj` once with existing compiler rules. Its full canonical IR hash must equal the recorded hash; its canonical packed source must byte-match the recorded text. Preserve the exact u64 commit id and checked base for derivation; never hash source text, round an ID or use the edited project as the base.
- Bad reply/limit -> E_USAGE (2), I/O -> E_IO (3), different pristine hash -> E_PATCH_STALE_BASE (1, expected=saved and actual=pristine), normal source diagnostics remain exit 1. No output request on failure. Different commit numbers with identical source are both legitimate offline.

## Verify
`cargo test --locked --manifest-path compiler/Cargo.toml -p al-cli --bin agentlang prepare_base`. Exercise exact/over byte limits, malformed/duplicate and escaped keys, a nonregular input, a stale pristine file, altered text at matching hash, trailing whitespace, reordered project declarations, and `u64::MAX`.

## Log
- 2026-12-05T05:56:27Z [codex] created
- 2026-12-05T06:19:29Z [claude] claimed (ttl=2h)
- 2026-12-05T06:26:57Z [claude] note: Readings where §10.4 is silent (implemented in prepare_base.rs): (1) Keys compare after JSON unescaping, as for .alproj: an escaped spelling of a known key is that key; an escaped repeat is a duplicate (E_USAGE schema). (2) The reply path may be a symlink to a regular file; the opened inode must be regular (O_PATH + fstat, no blocking on FIFOs/devices). (3) commit_id must be spelled as plain decimal digits that fit u64: -0, 1.0, 1e3, strings are rejected. (4) E_USAGE details: {path, reason}: schema | limit (+limit: reply_bytes|source_bytes) | source (+before: pristine path) for text mismatch at equal hash. E_PATCH_STALE_BASE details: {expected: saved, actual: pristine, path}. (5) The reply is fully validated before <before> is read. (6) Reordering .alproj declarations of the work-queue example changes ir_hash, so it is E_PATCH_STALE_BASE.
- 2026-12-05T06:26:57Z [claude] note: API for tk-9d3d84: commands::prepare_base::check(ctx, reply_path, before_path) -> Result<CheckedBase{commit_id: u64, base: Live}, Failure>; base is built by the new diff::checked_base(FinalIr) that diff::base now delegates to, so prepare derives from the identical decoded ir.json. The module carries #![cfg_attr(not(test), expect(dead_code))] until prepare uses it; remove that line then.
- 2026-12-05T06:26:57Z [claude] done: Implemented in e179e81, integrated into main at 2a439f5. cargo test --locked --manifest-path compiler/Cargo.toml -p al-cli --bin agentlang prepare_base: 9 passed; make test-compiler passes; clippy clean for the new code.
