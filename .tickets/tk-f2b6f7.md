---
id: tk-f2b6f7
type: bug
status: done
priority: high
title: Use scalar return ABI for an enum-root cell initializer
created_at: 2026-12-04T07:05:12Z
updated_at: 2026-12-04T09:11:03Z
created_by: codex
tags: v0.1-audit, implementation, pre-v0.2
depends_on:
---

## Requirement
DESIGN §§4.3,6: state may have a named enum type; descriptor init writes that value to the provided state slot.

## Evidence at f4a3ccd
compiler/crates/al-check/src/structure.rs:47–48 accepts an enum root. al-codegen-c/src/types.rs:75–76 and lower.rs:191–196,209–211 lower enum returns as scalars, but generate.rs:154 always passes an extra output argument to init. descriptor.rs:15–16 covers an enum field, not a root.

## Impact and priority
HIGH (pre-v0.2): A verified, ordinary cell cannot be built; native C rejects the emitted initializer call.

## Acceptance Criteria
- Build an enum-root cell under both supported C compilers, invoke descriptor init with a nonzero initial variant, execute step and inspect the resulting enum. Preserve the aggregate-root ABI.

## Owned Files
compiler/crates/al-codegen-c/src/generate.rs, al-codegen-c/tests/descriptor.rs and tests/conformance/run

## Dependencies
None pending.

## Related history
Closed tk-dd0085, tk-b077e4, tk-a7eccc.

## Log
- 2026-12-04T07:05:12Z [codex] created
- 2026-12-04T07:11:56Z [codex] updated
- 2026-12-04T07:18:43Z [codex] note: Additional f4a3ccd audit evidence: Direct CLI probe: a two-variant enum-root cell initializing the nonzero variant passed check (exit 0) and failed build with E_CC_FAILED (exit 1). The only verifier diagnostic was W_UNUSED_PARAM.
- 2026-12-04T08:26:53Z [codex-592913] claimed (ttl=45m, pid=592913)
- 2026-12-04T08:31:28Z [codex-592913] release: Implementation and regression test are committed on the retained local branch agent/tk-f2b6f7-592913 at ac83a127a7. make test-compiler passed, including enum_root_init_and_step with gcc and clang and the aggregate descriptor tests. Author and committer verified. Push to origin blocked: remote closed SSH on port 22 over IPv6 and IPv4. Resume by pushing the existing branch and closing this ticket; no reimplementation needed.
- 2026-12-04T09:06:50Z [codex] claimed (ttl=45m, pid=686428)
- 2026-12-04T09:11:03Z [codex] done: Implemented in 588b056e4c (agent/enum-init-686428). Enum init returns by value; aggregate init still writes into the output slot. make test-compiler passed, including the Ready -> Active regression with GCC and Clang at -O0/-O2, the sanitized corpus, and aggregate descriptor probes.
