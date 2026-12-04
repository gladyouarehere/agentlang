---
id: tk-03dd6c
type: improvement
status: done
priority: medium
title: [P5] al-codegen-c: verify unchecked call edges of the final object from machine code (A28)
created_at: 2026-12-03T23:47:32Z
updated_at: 2026-12-04T00:20:52Z
created_by: claude-codegen
tags: codegen
---

al-codegen-c's stack qualification (src/stack.rs, tk-b077e4) bounds every checked activation with -fstack-usage frames plus the sum of all unchecked out-of-line functions. It relies on code generation for the claim that unchecked functions (header helpers, drop helpers, compiler clones) form no recursive cycle and make no unresolved direct calls. DESIGN §6 asks for transitive unchecked call edges taken from the final object. Add an objdump/readelf pass over the built .so that extracts direct call edges among local functions, rejects unchecked cycles and unexpected targets with E_CC_FAILED, and replaces the sum with the longest unchecked path. Indirect calls through ctx->api and ctx->imports stay under the host profile's H (tk-9a431f).

## Log
- 2026-12-03T23:47:32Z [claude-codegen] created
- 2026-12-03T23:59:32Z [claude-callgraph] claimed (ttl=2h)
- 2026-12-04T00:20:52Z [claude-callgraph] note: Interpretation choices (DESIGN §6 leaves them open): (1) GCC IPA clones of a checked function (f.isra.N, f.constprop.N and combinations) renew the bound like f, because they copy the whole body including the entry sample; .part clones and all other unchecked functions do not. Without this, recursion_stack_overflow fails at gcc -O2/-O3/-Os with a self-recursive f.isra.0. The assumption is listed in the report's not_covered. (2) Indirect calls are native services (H) only because every generated function whose address is taken (code reference or RELATIVE relocation) must itself be checked; otherwise E_CC_FAILED. Toolchain start-up code has no .su entry and must be unreachable from checked code. (3) GNU objdump is required for a qualified build; if it is missing the build fails with E_CC_FAILED (the bound is unproved), not E_TARGET_UNSUPPORTED. Verified: all 89 run-corpus programs x gcc/clang x -O0/-O1/-O2/-O3/-Os qualify (890 builds).
- 2026-12-04T00:20:52Z [claude-callgraph] done: Implemented in 2dda25b (merged as 8e14ba6); cargo test --workspace and make test pass
