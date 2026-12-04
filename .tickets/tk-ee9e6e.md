---
id: tk-ee9e6e
type: bug
status: done
priority: medium
title: Accept combined legal block and expression depth throughout canonical IR
created_at: 2026-12-04T07:05:12Z
updated_at: 2026-12-04T17:42:57Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §§3,4.5: the independent source nesting bounds apply to valid .al and its bijective IR.

## Evidence at f4a3ccd
compiler/crates/al-ir/src/canonical.rs:50–53 rejects at 1024 JSON containers; wire.rs:99–106 counts expression, type and block depth separately. al-codegen-c/src/generate.rs:67–69 reparses emitted IR. al-syntax/tests/robustness.rs:24–33 and al-ir/tests/pipeline.rs:119–125 isolate a single dimension.

## Impact and priority
MEDIUM (pre-v0.2): Within-language combined depths may fail only at IR decoding/generation. The independent language limits do not establish this lower aggregate JSON bound.

## Acceptance Criteria
- Construct a checked cell combining nested blocks and nested calls within both source bounds. Require emit→parse→generate and unchanged hashes; also verify the first illegal level in each language dimension still rejects. Where a finite JSON guard is used, derive it from actual legal wire shapes.

## Owned Files
compiler/crates/al-ir/src/{canonical,wire}.rs and al-ir tests, al-codegen-c integration

## Dependencies
None pending.

## Related history
Closed tk-8db467, tk-032412.

## Log
- 2026-12-04T07:05:12Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
- 2026-12-04T07:18:44Z [codex] note: Additional f4a3ccd audit evidence: Static container accounting: an if block has statement node, externally tagged kind, if payload, child block node and statement array; a call has expression node, kind, value tuple, argument list and argument object (al-syntax/src/ast.rs:19,287,360,385). Combined levels can exceed 1024 while both individual depths remain below 128.
- 2026-12-04T17:36:37Z [codex-ir-depth] claimed (ttl=45m, pid=2439673)
- 2026-12-04T17:42:57Z [codex-ir-depth] done: Implemented in 3745173364. Combined limit round-trip/codegen, independent syntax depth rejections, IR and CLI tests, and CLI build/hash smoke test passed.
