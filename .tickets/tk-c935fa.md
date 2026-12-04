---
id: tk-c935fa
type: task
status: done
priority: high
title: [P5] al-codegen-c: migration lowering & patch bundles
created_at: 2026-12-03T01:37:23Z
updated_at: 2026-12-04T00:18:25Z
created_by: design-review
tags: phase-5, compiler, codegen, migration
---

## Goal
Extend `al-codegen-c` to patch bundles: lower a `MigrationPlan` (`DESIGN.md` §4.9) to C, emit the old types it reads, and build bundles that carry their lineage, so the host can run a verified, slot-preserving migration at the swap.

## Dependencies
- ``tk-b077e4`` (`[P4]` code generator core)
- ``tk-2192cf`` (`[P4]` patch verifier; provides the merged program, `MigrationPlan`, and the checked `migrate` bodies)
- ``tk-9d3982`` (`[P3]` host core; the patch tests drive the real swap state machine in-process)

## Owned Files
- `compiler/crates/al-codegen-c/src/{migrate.rs,patch_bundle.rs}`
- `compiler/crates/al-codegen-c/tests/migrate_codegen.rs`
- Shared touches (both in files of ``tk-b077e4``, which is complete before this ticket starts): a patch mode in `tests/harness/mini_host.c`, and the descriptor / manifest emitter for the lineage fields; the `mod` lines in `src/lib.rs`.

## Detailed Requirements
1. **Old types.** For every old type the plan reads, emit a C struct named `al_o_<Name>_<hash8>` with the layout recorded in the base program's IR, and `_Static_assert` its size, alignment, and field offsets — the same proof as for new types, so a mismatch with the running process's layout is a compile error, not a corrupted state.
2. **Conversions.** One C function per plan entry, `void al_m_<n>(al_ctx_t *ctx, const Old *old, New *out)`:
   - `user`: the lowered `migrate` body, with `old` as a `const` pointer; `..old` expands to one assignment per filled field through that field's conversion; `migrate(in old.f)` calls the conversion.
   - `derived-struct`: fieldwise by name; `derived-enum`: a `switch` over the old discriminant mapping by variant name (`default` raises `AL_TRAP_INVALID_STATE`); `array` and `option`: elementwise.
   - `arena`: `api->arena_clone_shape` with the new element size and alignment, then a loop over `[0, high)` that converts each occupied slot in place of its index, with `al_safepoint` on the back-edge. Slot indices, generations, and the free list are untouched.
   - `handle` and `identity`: plain copies (identity of an arena is an exact clone).
3. **Root.** `al_migrate_state(ctx, old_state, new_state)` calls the root conversion. It never writes through `old_state`. Trap sites inside migration code are registered in the trap-site table with the `migrate` block (or "derived migration of `T`") as their function.
4. **Descriptor and manifest.** `base_ir_hash`, `migrate_from_hash`, and `migrate` are set (`migrate` stays `NULL` for code-only patches); the manifest's `migration` object contains the plan.
5. **Bundle.** Built through the same builder as ``tk-b077e4``; `bundle_hash` (hash of `generated.c`) names the binary, so two patches that produce the same program through different migrations never collide.

## Acceptance Criteria
- Trap on a later occupied element after earlier elements were converted. Assert original values, holes, generations, free-list allocation order and current code. Retry with a valid migration and compare the entire logical result with a fresh successful run.
- The mini harness gains a patch mode built on the in-process host API (`al_host_create`, `al_host_request` with a `patch` request, then a `state` request), so gates, migration, invariant check, probation, and rollback are the real ones, not a re-implementation. With it: the `DESIGN.md` §4.6 example migrates `{count: 420, step_size: 1}` to `{count: 420, step_size: 1, multiplier: 2}`.
- Particle simulation: after freeing some particles and allocating others, a patch that adds two fields to `Particle` migrates the arena; every handle stored in the state (including one inside an `Option`) still refers to the same particle, the free list yields the same next handles as before the migration, and the old state is bit-for-bit unchanged afterwards.
- Enum migration by name (variant added in the middle), an explicit migration for a removed variant, a renamed field, a retargeted `Arena<A>` → `Arena<B>`, and a same-hash repair migration each produce the expected state.
- A `migrate` body that traps (division by zero on a particular element) is reported with its trap site, and the old state is unchanged.
- A layout mismatch injected into the base IR in a test makes the C build fail at a `_Static_assert`.
- The apply part of every case under `tests/conformance/patch/` matches its `expect.json` through the mini harness.
- Zero compiler diagnostics with gcc and clang; ASan + UBSan clean; `cargo test -p al-codegen-c` passes.

## Why this is a new ticket (design revision 2)
Split from the code generator ticket so the core can be built in parallel with the patch verifier. The content is new: revision 1 deferred arena element migration to v0.2 although its own demo ticket required it, and let `migrate` consume the old state (`DESIGN.md` §11 A10). The slot-preserving arena migration was prototyped before being specified.

## Log
- 2026-12-03T01:37:23Z [design-review] created
- 2026-12-03T01:47:05Z [design-review] updated
- 2026-12-03T05:07:02Z [design-review] updated
- 2026-12-03T05:30:23Z [design-review] updated
- 2026-12-03T05:30:23Z [design-review] note: Updated after the ticket-vs-design audit: dependencies, file ownership and cross-ticket interfaces made explicit (see DESIGN.md section 11, A23).
- 2026-12-03T16:35:49Z [codex] updated
- 2026-12-03T19:52:34Z [codex-plan] note: Acceptance: qualify generated migrate wrappers for A28 in the shipped profile. Check canonical worked example at zero and one probation tick (420 -> 422 only with a tick; no reply before commit). Exercise differing full old/new type hashes sharing a displayed prefix in the naming component; old layout references must be unambiguous. For two same-element arenas with identical live handle bits, conversion must preserve each migrated arena’s own values, not impose cross-arena provenance.
- 2026-12-03T23:57:14Z [claude] claimed (ttl=2h)
- 2026-12-04T00:06:06Z [claude] heartbeat (ttl=2h)
- 2026-12-04T00:18:19Z [claude] note: Design readings (DESIGN.md is silent or ambiguous here): (1) Trap sites of user migrate blocks: DESIGN §4.8 says sites map to the canonical source.al, but a migrate block is not part of the merged program or its source.al. Chosen reading: fn = 'migrate Name#hash8 -> Target', line/col/expr refer to the patch text that was verified (PatchBuild::patch_source). Derived conversions use fn = 'derived migration of T', line/col 0, expr 'Old#hash8 -> New'. (2) Requirement 1 (al_o_<Name>_<hash8> for every old type read): an old type whose FULL hash equals the new same-named type is the same language type (al-check same_type), so it shares the new C type; otherwise old/new values that the checker allows to mix would be distinct C structs. The base layout of every old type the plan reads is still _Static_assert-ed against the C type that represents it. Handles are nominal (their hash depends only on the element name), so Handle<T> is never respelled. Old/new identity is always compared by full hash, so a shared 8
- 2026-12-04T00:18:25Z [claude] done: Implemented in 2c301f8 (merged to main as b63067e); cargo test --workspace, make test, make asan and make -C runtime check-compilers pass; the apply part of every tests/conformance/patch case passes with gcc, clang and ASan/UBSan
