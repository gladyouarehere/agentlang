---
id: tk-d9d7e5
type: task
status: done
priority: high
title: Carry data in enum variants and match exhaustively
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T20:02:30Z
created_by: release-planning
tags: linux-1.0, variants
depends_on: tk-d2b234
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
compiler/crates/{al-syntax,al-ir,al-check,al-codegen-c}/ and tests/conformance/, runtime/{src,include,platform,tests}/. Own the variants cases and tests/e2e/linux-language/variants.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Model a parse result with a numeric success and error position. Reject missing arms and wrong payloads, round-trip active variants through IR, state inspection and a schema migration. Cover owned payload move rules.

## Verification
Provide and run sh tests/e2e/linux-language/variants.sh from the repository root. Run make test-compiler. Run make -C runtime test asan check-compilers.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
- 2026-12-05T19:13:55Z [claude] claimed (ttl=2h)
- 2026-12-05T19:18:12Z [claude] heartbeat (ttl=4h)
- 2026-12-05T19:18:12Z [claude] note: Design choice recorded as DESIGN.md §10.6.2 / A62 (commit on agent/tk-d9d7e5-claude): one payload type per variant (Ok(i64)); C-like enums keep layout+hash; payload enum = u32 tag + union at payload_offset, new additive reflection kind AL_K_PAYLOAD_ENUM=19 (al_type_desc_t unchanged, fields[] per variant); JSON {"V": v}; Owned payloads only bindable in a consuming 'match move p' (E_PARTIAL_MOVE otherwise); new code E_VARIANT_PAYLOAD; migration rule 4 maps variants by name and converts the active payload. Shared touch: al-cli/src/commands/call.rs for typed call args.
- 2026-12-05T19:54:42Z [claude] heartbeat (ttl=3h)
- 2026-12-05T20:02:30Z [claude] done: Implemented in 1ec54a8 on main (spec DESIGN.md §10.6.3 / A63 after renumbering at merge; AL_K_PAYLOAD_ENUM = 20). Passing: sh tests/e2e/linux-language/variants.sh (7 cases), make test-compiler, make -C runtime test asan check-compilers, full tests/e2e/run.sh (9/9) on the merged tree. Follow-up: tk-747a5d (apply migration scaffolding for payload enums).
