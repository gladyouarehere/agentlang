# v0.1 conformance corpus

These cases are inputs and expected observations derived from [DESIGN.md](../../DESIGN.md), not snapshots of compiler output. `syntax/pass` means *parses*, not *type-checks*. A runnable program or patch is checked as a complete program, including inherited functions. A future consumer is not evidence that a runtime case has already passed.

## Reading a case

- **Syntax and static checks:** read the initial `//! expect:` comments. `ok` means no errors. `E_CODE @ line:col` names a diagnostic and its 1-based starting position **in this file, including annotations**; columns count Unicode scalar values. Repeat `expect` for multiple diagnostics. A named `W_` in `check/pass` requires that warning without an error; unrelated warnings are not errors. `UNSPECIFIED question` is a design question to list, not a golden outcome to enforce.
- **Run:** start paused, run exactly `//! ticks: N` steps (or until a trap). Apply `//! step-deadline-ms: N` when present. `//! expect-state: <JSON value>` uses the typed JSON encoding of §8.7. Compare enum roots by variant name, require the listed fields of each object, and compare arrays by length and element order. Numeric comparisons preserve integer precision. `//! expect-trap: TRAP_NAME in cell.function` and `//! expect-status: parked` assert the fault and host status, not a process crash.
- **Patch:** build `base.al`, substitute its hashes for `#{{ir_hash}}` and `#{{type_hash:Name}}` in `patch.al`, leaving deliberately wrong literal hashes alone. `expect.json` supplies `ticks_before` (default 0), `request` overrides for §8.2, `verify` (`"ok"` or an array of error codes), and `apply`. Verification failure requires `apply: null`. On success compare `apply.state_after` immediately after the reply, including probation but no later tick. On error compare `apply.error`, `rolled_back` (activated and reverted vs refused), and the unchanged pre-request state.

## First consumer

| Inputs | First execution | Later independent check |
|---|---|---|
| `syntax/` | al-syntax parse/format tests (`tk-8db467`) | al-check conformance (`tk-ef54da`) |
| `check/` | al-ir declaration/layout and al-check conformance (`tk-032412`, `tk-ef54da`) | CLI verification |
| `run/` | al-codegen-c mini host (`tk-b077e4`) | paused live host, exact tick count (`tk-a42307`) |
| `patch/` | verifier (`tk-2192cf`), then migration codegen/in-process host (`tk-c935fa`) | live verify/apply (`tk-a42307`) |

## Grammar and source preservation (§§3, 4.5)

| Productions or guarantee | Representative fixtures in `syntax/pass/` | What distinguishes success |
|---|---|---|
| `program`, `item`, struct/field, enum, payload variant | `empty_program`, `struct_enum`, `comment_attachment`, `payload_enum` | Empty program and declaration order; fields, unit and payload variants (`Ok(i64)`) round-trip |
| Cell/member, identifiers and lists | `cell_members`, `contextual_identifiers`, `identifier_shapes` | Contextual names remain ordinary bindings outside grammar positions |
| Function, extern, params/modes, caps, qualified name and return | `functions`, `externs`, `let_and_return` | Full signatures and call modes survive formatting |
| Type, primitive, generic, array, qualified old type | `primitive_types`, `composite_types`, `migrate_forms` | `>>` closes two type arguments but still shifts in expressions |
| Patch, patch items, removals and migration declarations | `patch_empty`, `patch_items`, `patch_clear_invariants`, `migrate_forms` | Distinct file kind, hash anchor, old paths, spread, clear vs inherit |
| Block/statement, binding, assignment, place, expression statement | `let_and_return`, `assignment_places`, `compound_assignments`, `move_place`, `call_forms` | Projection chain, mode and operator preserved; bare non-call statements rejected |
| Conditional, loop, range and handles iteration | `if_else`, `while_and_control`, `for_ranges`, `for_handles`, `condition_delimiters` | `0..10` is a range; block opener is not a struct literal |
| Match, arms and patterns | `match_enum`, `match_option`, `payload_enum`, `payload_enum_migrate` | Enum, old-variant, option payload, variant payload (`P::Ok(n)`, `P::Ok(_)`, `Old#h::Ok(n)`), consuming `match move` and wildcard patterns |
| Binary precedence, comparison, shifts, prefix, postfix | `precedence_logical`, `precedence_bitwise_comparison`, `precedence_arithmetic`, `comparison_operators`, `postfix_on_expressions` | Parser AST/formatter tests distinguish grouping (acceptance alone cannot); chained comparisons rejected |
| Primary, calls, argument markers, literals, struct body, casts and built-ins | `call_forms`, `array_values`, `struct_values`, `enum_values`, `payload_enum`, `conversions_options`, `strings`, `integer_suffixes`, `float_literals` | Values, suffix and radix survive; separators and redundant parentheses do not |
| Libraries and modules (§10.6.6, A67): qualified declarations, contextual `pub` and `import` | `module_names` | `text::Kind::Word(n)` is a variant of a qualified enum; `pub` and `import` stay ordinary identifiers elsewhere |
| Trivia, Unicode spans, depth | `comment_attachment`, `patch_comments`, `nesting_depth_boundary`; `syntax/fail/nesting_depth.al` | Preserve comments through round-trip; reject first excessive nesting at original scalar column |

## Accepted neighbors and runtime observations (§§4.7–5.5)

| Rule | Accepted or boundary input | Rejected neighbor / runtime observation |
|---|---|---|
| Value layout and literal inference | `check/pass/{self-reference-through-handle,copy-aggregates-can-be-arena-elements,expected-types-from-context,literal-range-edges}` | By-value cycle, owned arena element, ambiguous `None`, out-of-range literal → corresponding diagnostic below |
| Mutability and ownership | `check/pass/{owned-move-chain,owned-move-on-both-if-arms,move-of-binding-declared-inside-loop,swap-disjoint-owned-fields,mutating-owned-parameter}` | `check/fail/{second-move,conditional-move-if,outer-binding-moved-in-while,owned-field-partial-move,reinitialize-moved-out-local,move-of-copy-place,inout-of-temporary}` |
| Aliasing across projections | `check/pass/{borrow-disjoint-nested-fields,shared-array-borrows-may-overlap,borrow-elements-of-disjoint-arena-fields,alias-different-fields-below-array-indices,alias-different-fields-below-arena-handles}` | Prefix or two potentially overlapping exclusive array/arena projections → `E_ALIAS_CONFLICT` |
| Nested call vs pending borrow; move in either argument order | `check/pass/nested-*-let-rewrite`, `completed-scalar-read-before-move`, `move-disjoint-from-pending-borrow` | `check/fail/alias-nested-*`, `alias-pending-*`: mutation via helper, index, allocation/free or overlapping move is rejected |
| Payload enums (§10.6.3) | `check/pass/payload-enum-parse-result` | `check/fail/{payload-enum-missing-variant,payload-on-unit-variant,payload-variant-missing-payload,payload-pattern-without-binder,unit-pattern-with-binder,payload-wrong-type,owned-payload-bound-from-place,owned-payload-without-move,use-after-consuming-match,payload-enum-equality,payload-enum-cast,payload-enum-contains-itself}` |
| Program arguments and exit status (§10.6.5) | `check/pass/main-block-args-and-exit` | `check/fail/{exit-outside-main,exit-in-cell-hook,arg-needs-args-cap,arg-index-not-usize,exit-status-out-of-range,args-reserved-names}`; run-time behavior (whitespace, empty and non-UTF-8 arguments, statuses, `arg` past the last argument) is `tests/e2e/linux-language/args.sh` |
| Module visibility (§10.6.6) | `check/pass/module-visibility` | `check/fail/{module-private-function,module-uses-root,module-exposes-private-type,pub-root-declaration,import-in-single-file,module-name-is-root-name}`; `patch/module_private_after_patch` |
| Derived command registration (§10.6.7) | `agentlang run tests/conformance/meta/cli.alproj -- ping` prints `pong` and exits 7. [`meta.sh`](../e2e/linux-language/meta.sh) adds a handler to the running program, checks rejection and compares program hashes. |
| Stored callables (§10.6.11) | `run/callable_forward_owned` forwards a moved buffer and a mutable destination to the selected target | `check/fail/callable-target-needs-cap` rejects a missing capability even for a target not selected by the initial state; [live mapper](../e2e/linux-language/functions.sh) exercises patches and checkpoints |
| Capabilities, imports, returns and scopes | `check/pass/{logging-capability-chain,pure-extern-in-invariant,return-from-all-enum-arms,match-scopes-reuse-binding}` | Missing capability, impure invariant, missing arm and shadowed name are independent failures |
| Checked vs modular integer behavior | `run/{checked_boundary_arithmetic,overflow_*,shift_*,divide_*,remainder_*,wrapping_arithmetic,truncate_low_bits}` | Width-specific endpoints either yield the annotated value or park at the named operation |
| Casts and floating point | `run/{cast_*,float_special_values,float_no_contraction}` | Both sides of numeric boundaries, rounded conversion, nonfinite values as JSON strings |
| Evaluation order and number of evaluations | `run/{allocation_operand_and_argument_order,compound_assignment_once,place_all_indices_before_bounds,call_resolves_borrows_last,repeat_array_evaluates_once,short_circuit_skips_traps}` | State records order; first trap and any prior mutations are observable |
| Range, match and handles iteration | `run/{for_range_boundaries,for_range_strip_chunks,enum_option_match,payload_enum_match,payload_enum_state,handles_mutation_during_iteration,handles_skips_freed_slot,handles_strip_chunks}` | Empty/single/reversed ranges, chunk boundaries of strip-mined loops (§7.4), matched arm and bound payload, consuming match that destroys an unbound owned payload, payload enums in state as one-member JSON objects (§8.7), and mutation of visited/future slots |
| Arena and owned values | `run/{arena_get_copies_value,stale_handle_after_free,stale_handle_after_reuse,owned_swap_fields,owned_scope_exit}` | Handle reads are copies; stale generations trap. Host domain accounting, not an `.al` value, proves reclamation |
| Byte buffers (§10.6.2, A62) | `run/{bytes_growth_and_zero,bytes_owned_values}` | `run/bytes_index_out_of_bounds` parks at `TRAP_INDEX_OOB` (length, not capacity, bounds an index); `check/fail/bytes-{arena-element,option-payload,copied-from-field,use-after-move,push-value-range,index-not-usize,wrong-container}` |
| UTF-8 text (§10.6.18, A79) | `run/{string_join_and_search,string_code_points,string_utf8_input,string_owned_values,string_nested_owned_values}`; `check/pass/string-builtins` | `run/string_slice_not_boundary` and `run/string_char_at_continuation` park at `TRAP_INDEX_OOB` (offsets are bytes; a code point is never split), `run/string_push_surrogate` at `TRAP_CAST_RANGE` with the text unchanged; `check/fail/string-{arena-element,option-payload,use-after-move,append-to-itself,from-bytes,not-a-literal,char-not-u32,println-needs-stdout}` |
| Typed sequences (§10.6.8) | `run/seq_jobs` | Owned jobs survive growth, stable removal, migration and restart in `tests/e2e/linux-language/seq.sh`; `check/fail/seq-mutates-borrow` rejects mutation during a borrow. |
| Safepoints and faults | `run/{recursion_stack_overflow,deadline_loop_continue,deadline_counted_loop,deadline_constant_nested_loops,deadline_branching_recursion,assert_parks_without_rollback,domain_error_parks_before_commit}` | Stack/deadline guards park the cell; this is not a hardware fault or a steady-state rollback. A step that computes before it records parks with earlier results kept and the failing job still pending (§10.6 interactive recovery) |
| C lowering and platform ABI | `run/{c_warning_bait,c_name_collisions,c_long_identifiers,c_large_embedded_source,pure_platform_imports,nominal_dt}` | Strict C build and state checks exercise C warnings, names, source >64 KiB, imports and nominal time |

### Patch and migration transitions (§§4.3, 4.9, 5.6, 7.3)

| Behavior | Cases under `patch/` | Observable distinction |
|---|---|---|
| Code-only vs structural migration vs same-hash repair | `code_only`, `added_field`, `renamed_field`, `same_hash_root_repair`, `same_hash_arena_repair` | Unchanged layout does not skip an explicit repair, including one nested in an arena |
| Library edit as a qualified replacement (§10.6.6) | `module_function_replaced`, `module_private_after_patch` | A patch replaces `fn text::helper` like any function; the merged program is checked for visibility |
| Derived and user enum/array/option conversions | `enum_added_variant`, `enum_removed_variant`, `enum_gains_payload_variant`, `payload_enum_added_variant`, `payload_enum_owned_added_variant`, `payload_enum_payload_gains_field` | Variant name, not old numeric position, determines the new value; the active payload is converted by the derived or user conversion of its type |
| Unmappable payload variants | `payload_enum_removed_variant`, `payload_enum_unit_gains_payload`, `migrate_binds_owned_payload` | A removed variant or a unit variant gaining a payload is underivable and listed in `details.variants`; a migrate body cannot bind an owned payload of the read-only `old` |
| Byte buffer copy, rebuild and failed copy | `bytes_added_field`, `bytes_rebuilt_by_migration`, `bytes_migration_trap` | `..old` copies the buffer (one type hash for every `Bytes`); a user migration reads `in old.data`; a trap after growth leaves the old buffer byte-identical |
| Text copy, conversion from bytes and failed copy | `string_added_field`, `string_rebuilt_from_bytes`, `string_from_bytes_needs_migrate`, `string_migration_trap` | A new text field is built in the new domain; `Bytes` → `String` is written, not derived, and decides how ill-formed input is treated; a trap after growth leaves the old text unchanged |
| Arena slot-preserving conversion vs replacement | `arena_preserves_handles`, `arena_retargets_handles`, `arena_retargets_optional_handles`, `fresh_arena_replaces_handle`, `fresh_arena_stale_handle` | Shape conversion keeps generations and free-list order; a fresh arena has independent slot history. A derived element map (`Option<Particle> → Option<Grain>`) also retargets handles, which copy bits, so a stale handle stays stale |
| Anchor, merge, grants and removal | `stale_base`, `wrong_cell`, `no_op`, `remove_unused`, `remove_used`, `capability_escalation`, `capability_granted`, `inherited_function_broken` | Verification sees the complete merged program; an explicit grant can admit the same source |
| Hook and migration diagnostics | `bad_hook_signature`, `missing_migrate`, `underivable_field`, `wrong_same_schema_migrate_hash`, `migrate_duplicate`, `migrate_mutates_old`, `migrate_unknown_type`, `migrate_impure` | A rejected patch is not applied |
| Inherit, replace or clear invariants | `invariant_inherited`, `invariant_replaced`, `invariant_cleared`, `invariant_clear_repeated`, `invariant_clear_then_replace` | Omission is not clearing; a mixed or repeated clear is rejected |
| Gates vs probation | `migration_trap`, `migration_timeout`, `invariant_after_migration`, `probation_trap`, `probation_timeout`, `probation_log_survives`, `snapshot_none_positive_probation`, `snapshot_none_zero_probation` | Failure before activation is not a rolled-back generation. A failed trial restores state, not logs |

## Diagnostic and trap index

Each row names a representative oracle or the first external test that can observe the behavior. External tests are obligations of their named tickets, not additional `.al` cases.

| Result | Representative fixture or external obligation |
|---|---|
| `E_ABI_MISMATCH` | **External:** `runtime/tests/test_host.c` (`tk-9d3982`). wrong ABI version in a native fixture → gate refusal |
| `E_ALIAS_CONFLICT` | [`check/fail/alias-arena-elements.al`](check/fail/alias-arena-elements.al), [`check/fail/alias-array-indices-even-if-constant-distinct.al`](check/fail/alias-array-indices-even-if-constant-distinct.al) |
| `E_APPLY_BASE_REQUIRED` | [Apply E2E](../e2e/apply/run.sh): edited file without base anchor → return live hash, do not apply |
| `E_APPLY_MIGRATE_FILE` | [Apply E2E](../e2e/apply/run.sh): non-migration item in migration file → refuse apply |
| `E_ARENA_ELEM_NOT_COPY` | [`check/fail/arena-owned-array-element.al`](check/fail/arena-owned-array-element.al) |
| `E_ARG_COUNT` | [`check/fail/wrong-argument-count.al`](check/fail/wrong-argument-count.al), [`check/fail/println-argument-count.al`](check/fail/println-argument-count.al) (the literal arguments of the failed call add no `E_STR_NOT_STORABLE`) |
| `E_ARG_MODE_MISMATCH` | [`check/fail/in-marker-for-inout.al`](check/fail/in-marker-for-inout.al), [`check/fail/in-marker-for-value.al`](check/fail/in-marker-for-value.al) |
| `E_ARRAY_LEN_ZERO` | [`check/fail/zero-length-array.al`](check/fail/zero-length-array.al) |
| `E_BAD_REQUEST` | [`patch/snapshot_none_positive_probation/expect.json`](patch/snapshot_none_positive_probation/expect.json) |
| `E_BORROW_ESCAPE` | [`check/fail/borrow-in-array-element.al`](check/fail/borrow-in-array-element.al), [`check/fail/borrow-in-option-payload.al`](check/fail/borrow-in-option-payload.al) |
| `E_BREAK_OUTSIDE_LOOP` | [`check/fail/break-outside-loop.al`](check/fail/break-outside-loop.al), [`check/fail/continue-outside-loop.al`](check/fail/continue-outside-loop.al) |
| `E_BUNDLE_MISMATCH` | **External:** `runtime/tests/test_host.c` (`tk-9d3982`). requested and loaded IR hashes differ → gate refusal |
| `E_CALL_ARG` | [REPL argument E2E](../e2e/repl/arguments.sh): argument JSON does not match entry type → refuse call |
| `E_CALL_ARG_UNSUPPORTED` | [REPL argument E2E](../e2e/repl/arguments.sh): unsupported entry argument type → refuse call |
| `E_CAP_MISSING` | [`check/fail/call-needs-capability.al`](check/fail/call-needs-capability.al), [`check/fail/caller-needs-transitive-capability.al`](check/fail/caller-needs-transitive-capability.al), [`check/fail/arg-needs-args-cap.al`](check/fail/arg-needs-args-cap.al) (the `arg` built-in has capability `args`, §10.6.5) |
| `E_CAP_NOT_GRANTED` | **External:** `runtime/tests/test_host.c` (`tk-9d3982`). ungranted import in a native fixture → gate refusal |
| `E_CAP_UNKNOWN` | [`check/fail/unknown-capability.al`](check/fail/unknown-capability.al) |
| `E_CAST_INVALID` | [`check/fail/cast-enum-to-wrong-integer.al`](check/fail/cast-enum-to-wrong-integer.al), [`check/fail/cast-int-to-bool.al`](check/fail/cast-int-to-bool.al), [`check/fail/payload-enum-cast.al`](check/fail/payload-enum-cast.al) |
| `E_CC_FAILED` | **External:** al-codegen-c build (`tk-b077e4`). system C compiler failure → diagnostic with compiler output |
| `E_CELL_CAP_EXCEEDED` | [`check/fail/entry-exceeds-capability-ceiling.al`](check/fail/entry-exceeds-capability-ceiling.al), [`check/fail/hook-exceeds-capability-ceiling.al`](check/fail/hook-exceeds-capability-ceiling.al) |
| `E_CELL_COUNT` | [`check/fail/no-cell.al`](check/fail/no-cell.al), [`check/fail/two-cells.al`](check/fail/two-cells.al) |
| `E_CELL_MISMATCH` | **External:** `runtime/tests/test_host.c` (`tk-9d3982`). loaded native descriptor names the wrong cell → gate refusal |
| `E_CONDITIONAL_MOVE` | [`check/fail/conditional-move-if.al`](check/fail/conditional-move-if.al), [`check/fail/conditional-move-match.al`](check/fail/conditional-move-match.al) |
| `E_DISPATCH_LIMIT` | `al-syntax` dispatch parser tests: bounded arm count, forwarded parameter count and forwarded name size (§10.6.11) |
| `E_DIV_ZERO_CONST` | [`check/fail/constant-zero-divisor.al`](check/fail/constant-zero-divisor.al) |
| `E_DUPLICATE_DEF` | [`check/fail/duplicate-struct.al`](check/fail/duplicate-struct.al) |
| `E_DUPLICATE_FIELD` | [`check/fail/duplicate-declared-field.al`](check/fail/duplicate-declared-field.al), [`check/fail/duplicate-literal-field.al`](check/fail/duplicate-literal-field.al) |
| `E_EMPTY_STRUCT` | [`check/fail/empty-struct.al`](check/fail/empty-struct.al) |
| `E_EVAL_RESULT_NOT_COPY` | **External:** `al-check/tests/unit_checks.rs` (`tk-3398c4`). eval returns a live arena → reject owned result |
| `E_EXIT_OUTSIDE_MAIN` | [`check/fail/exit-outside-main.al`](check/fail/exit-outside-main.al), [`check/fail/exit-in-cell-hook.al`](check/fail/exit-in-cell-hook.al) (span is the callee name, §10.6.5) |
| `E_EXTERN_CAP_MISMATCH` | [`check/fail/extern-wrong-capability.al`](check/fail/extern-wrong-capability.al) |
| `E_EXTERN_RUN_ONCE` | [`check/fail/streams-live-import.al`](check/fail/streams-live-import.al); [`check/pass/streams-filter.al`](check/pass/streams-filter.al) checks the run-once form |
| `E_EXTERN_SIG_MISMATCH` | [`check/fail/extern-wrong-signature.al`](check/fail/extern-wrong-signature.al), [`check/fail/extern-non-c-abi.al`](check/fail/extern-non-c-abi.al) |
| `E_EXTERN_UNKNOWN` | [`check/fail/unknown-extern.al`](check/fail/unknown-extern.al) |
| `E_FILE_KIND` | [`syntax/fail/patch_then_program.al`](syntax/fail/patch_then_program.al), [`syntax/fail/program_then_patch.al`](syntax/fail/program_then_patch.al) |
| `E_FRAME_TOO_LARGE` | [`check/fail/frame-exceeds-64-kib.al`](check/fail/frame-exceeds-64-kib.al), [`check/fail/total-frame-exceeds-64-kib.al`](check/fail/total-frame-exceeds-64-kib.al); accepted neighbor: in-place state initializer [`check/pass/large-state-initializer-frame.al`](check/pass/large-state-initializer-frame.al) |
| `E_HOOK_SIG` | [`check/fail/destroy-state-not-inout.al`](check/fail/destroy-state-not-inout.al), [`check/fail/init-result-not-state.al`](check/fail/init-result-not-state.al) |
| `E_IMPORT_UNAVAILABLE` | **External:** `runtime/tests/test_host.c` (`tk-9d3982`). native fixture requires an unavailable signature → gate refusal |
| `E_IMPURE_EVAL` | **External:** `al-check/tests/unit_checks.rs` (`tk-3398c4`). eval calls a capability → reject unit |
| `E_IMPURE_INVARIANT` | [`check/fail/impure-invariant.al`](check/fail/impure-invariant.al) |
| `E_IMPURE_MIGRATE` | [`patch/migrate_impure/expect.json`](patch/migrate_impure/expect.json) |
| `E_INDEX_OOB_CONST` | [`check/fail/constant-array-index-oob.al`](check/fail/constant-array-index-oob.al), [`check/fail/nested-constant-array-index-oob.al`](check/fail/nested-constant-array-index-oob.al) |
| `E_INTERNAL` | **External:** al-cli JSON envelope (`tk-be4cdb`). internal failure → structured error, not a source diagnostic |
| `E_INVARIANT_VIOLATION` | [`patch/invariant_after_migration/expect.json`](patch/invariant_after_migration/expect.json), [`patch/invariant_inherited/expect.json`](patch/invariant_inherited/expect.json) |
| `E_LAYOUT_CYCLE` | [`check/fail/direct-layout-cycle.al`](check/fail/direct-layout-cycle.al), [`check/fail/indirect-layout-cycle.al`](check/fail/indirect-layout-cycle.al) |
| `E_LEX_BAD_ESCAPE` | [`syntax/fail/short_hex_escape.al`](syntax/fail/short_hex_escape.al), [`syntax/fail/unicode_escape_non_scalar.al`](syntax/fail/unicode_escape_non_scalar.al) |
| `E_LEX_BAD_HASH` | [`syntax/fail/hash_too_long.al`](syntax/fail/hash_too_long.al), [`syntax/fail/hash_too_short.al`](syntax/fail/hash_too_short.al) |
| `E_LEX_BAD_NUMBER` | [`syntax/fail/bad_based_digit.al`](syntax/fail/bad_based_digit.al), [`syntax/fail/bad_exponent.al`](syntax/fail/bad_exponent.al) |
| `E_LEX_BLOCK_COMMENT` | [`syntax/fail/block_comment.al`](syntax/fail/block_comment.al) |
| `E_LEX_INVALID_UTF8` | [`invalid_source_utf8_reports_original_location`](../../compiler/crates/al-syntax/src/lexer.rs) passes raw bytes to the lexer; `.al` fixtures are UTF-8 |
| `E_LEX_UNEXPECTED_CHAR` | [`syntax/fail/non_ascii_identifier.al`](syntax/fail/non_ascii_identifier.al), [`syntax/fail/unexpected_character.al`](syntax/fail/unexpected_character.al) |
| `E_LEX_UNTERMINATED_STRING` | [`syntax/fail/unterminated_string.al`](syntax/fail/unterminated_string.al) |
| `E_LITERAL_RANGE` | [`check/fail/float-literal-range.al`](check/fail/float-literal-range.al), [`check/fail/inferred-literal-range.al`](check/fail/inferred-literal-range.al), [`check/fail/array-length-literal-range.al`](check/fail/array-length-literal-range.al), [`check/fail/repeat-count-literal-range.al`](check/fail/repeat-count-literal-range.al), [`check/fail/exit-status-out-of-range.al`](check/fail/exit-status-out-of-range.al) (an exit status is a `u8`) |
| `E_LOAD_FAILED` | **External:** `runtime/tests/test_host.c` (`tk-9d3982`). cannot load the private native image → gate refusal |
| `E_MATCH_DUPLICATE_ARM` | [`check/fail/match-repeats-some.al`](check/fail/match-repeats-some.al), [`check/fail/match-repeats-variant.al`](check/fail/match-repeats-variant.al) |
| `E_MATCH_NOT_EXHAUSTIVE` | [`check/fail/match-missing-none.al`](check/fail/match-missing-none.al), [`check/fail/match-missing-variant.al`](check/fail/match-missing-variant.al), [`check/fail/payload-enum-missing-variant.al`](check/fail/payload-enum-missing-variant.al) |
| `E_MIGRATE_DUPLICATE` | [`patch/migrate_duplicate/expect.json`](patch/migrate_duplicate/expect.json) |
| `E_MIGRATE_ONLY_SYNTAX` | [`check/fail/historical-pattern-outside-migration.al`](check/fail/historical-pattern-outside-migration.al), [`check/fail/historical-type-outside-migration.al`](check/fail/historical-type-outside-migration.al) |
| `E_MIGRATE_UNDERIVABLE` | [`patch/underivable_field/expect.json`](patch/underivable_field/expect.json), [`patch/payload_enum_removed_variant/expect.json`](patch/payload_enum_removed_variant/expect.json), [`patch/payload_enum_unit_gains_payload/expect.json`](patch/payload_enum_unit_gains_payload/expect.json) |
| `E_MIGRATE_UNKNOWN_TYPE` | [`patch/migrate_unknown_type/expect.json`](patch/migrate_unknown_type/expect.json) |
| `E_MIGRATION_TIMEOUT` | [`patch/migration_timeout/expect.json`](patch/migration_timeout/expect.json) |
| `E_MIGRATION_TRAP` | [`patch/migration_trap/expect.json`](patch/migration_trap/expect.json) |
| `E_MISSING_FIELD` | [`check/fail/missing-literal-field.al`](check/fail/missing-literal-field.al) |
| `E_MISSING_RETURN` | [`check/fail/missing-return-branch.al`](check/fail/missing-return-branch.al), [`check/fail/while-is-not-a-return-path.al`](check/fail/while-is-not-a-return-path.al) |
| `E_MOVE_IN_LOOP` | [`check/fail/outer-binding-moved-in-inner-loop.al`](check/fail/outer-binding-moved-in-inner-loop.al), [`check/fail/outer-binding-moved-in-while.al`](check/fail/outer-binding-moved-in-while.al) |
| `E_MOVE_REQUIRED` | [`check/fail/owned-argument-needs-move.al`](check/fail/owned-argument-needs-move.al), [`check/fail/owned-field-initializer-needs-move.al`](check/fail/owned-field-initializer-needs-move.al) |
| `E_MUTATE_IN` | [`check/fail/assign-to-borrowed-array-element.al`](check/fail/assign-to-borrowed-array-element.al), [`check/fail/assign-to-immutable-let.al`](check/fail/assign-to-immutable-let.al), [`check/fail/inout-of-temporary.al`](check/fail/inout-of-temporary.al) |
| `E_NOT_COPY` | [`check/fail/owned-parameter-by-value.al`](check/fail/owned-parameter-by-value.al), [`check/fail/repeat-owned-place-move.al`](check/fail/repeat-owned-place-move.al) |
| `E_NO_REFERENCE_TYPES` | [`syntax/fail/mutable_reference_type.al`](syntax/fail/mutable_reference_type.al), [`syntax/fail/pointer_type.al`](syntax/fail/pointer_type.al) |
| `E_NO_UPDATE_POINT_STMT` | [`syntax/fail/update_point_statement.al`](syntax/fail/update_point_statement.al) |
| `E_OPTION_ELEM_NOT_COPY` | [`check/fail/option-owned-element.al`](check/fail/option-owned-element.al) |
| `E_PARSE_CELL_MEMBER_SEP` | [`syntax/fail/cell_member_comma.al`](syntax/fail/cell_member_comma.al) |
| `E_PARSE_CHAINED_COMPARISON` | [`syntax/fail/chained_comparisons.al`](syntax/fail/chained_comparisons.al) |
| `E_PARSE_EXPR_STMT` | [`syntax/fail/non_call_expression_statement.al`](syntax/fail/non_call_expression_statement.al), [`syntax/fail/non_place_assignment.al`](syntax/fail/non_place_assignment.al) |
| `E_PARSE_LET_NEEDS_INIT` | [`syntax/fail/let_without_initializer.al`](syntax/fail/let_without_initializer.al) |
| `E_PARSE_MISSING_RETURN_TYPE` | [`syntax/fail/missing_return_type.al`](syntax/fail/missing_return_type.al) |
| `E_PARSE_NO_INCREMENT` | [`syntax/fail/increment.al`](syntax/fail/increment.al) |
| `E_PARSE_STRUCT_LITERAL_IN_COND` | [`syntax/fail/struct_literal_in_condition.al`](syntax/fail/struct_literal_in_condition.al) |
| `E_PARSE_TAIL_EXPR` | [`syntax/fail/tail_expression.al`](syntax/fail/tail_expression.al) |
| `E_PARSE_TOO_DEEP` | [`syntax/fail/nesting_depth.al`](syntax/fail/nesting_depth.al) |
| `E_PARSE_UNEXPECTED_TOKEN` | [`syntax/fail/empty_array.al`](syntax/fail/empty_array.al), [`syntax/fail/empty_enum.al`](syntax/fail/empty_enum.al) |
| `E_PARTIAL_MOVE` | [`check/fail/move-out-of-exclusive-borrow.al`](check/fail/move-out-of-exclusive-borrow.al), [`check/fail/move-out-of-shared-borrow.al`](check/fail/move-out-of-shared-borrow.al), [`check/fail/owned-payload-bound-from-place.al`](check/fail/owned-payload-bound-from-place.al), [`patch/migrate_binds_owned_payload/expect.json`](patch/migrate_binds_owned_payload/expect.json) |
| `E_PATCH_BAD_HOOK_SIG` | [`patch/bad_hook_signature/expect.json`](patch/bad_hook_signature/expect.json) |
| `E_PATCH_CAP_ESCALATION` | [`patch/capability_escalation/expect.json`](patch/capability_escalation/expect.json) |
| `E_PATCH_CELL_MISMATCH` | [`patch/wrong_cell/expect.json`](patch/wrong_cell/expect.json) |
| `E_PATCH_HASH_MISMATCH` | [`patch/wrong_same_schema_migrate_hash/expect.json`](patch/wrong_same_schema_migrate_hash/expect.json) |
| `E_PATCH_INVARIANT_LIST` | [`patch/invariant_clear_repeated/expect.json`](patch/invariant_clear_repeated/expect.json), [`patch/invariant_clear_then_replace/expect.json`](patch/invariant_clear_then_replace/expect.json) |
| `E_PATCH_MISSING_MIGRATE` | [`patch/missing_migrate/expect.json`](patch/missing_migrate/expect.json) |
| `E_PATCH_NOOP` | [`patch/no_op/expect.json`](patch/no_op/expect.json) |
| `E_PATCH_REMOVE_UNKNOWN` | [`patch/remove_unknown/expect.json`](patch/remove_unknown/expect.json) |
| `E_PATCH_STALE_BASE` | [`patch/stale_base/expect.json`](patch/stale_base/expect.json) |
| `E_PROBATION_TIMEOUT` | [`patch/probation_timeout/expect.json`](patch/probation_timeout/expect.json) |
| `E_PROBATION_TRAP` | [`patch/fresh_arena_stale_handle/expect.json`](patch/fresh_arena_stale_handle/expect.json), [`patch/probation_log_survives/expect.json`](patch/probation_log_survives/expect.json) |
| `E_RESERVED_NAME` | [`check/fail/reserved-builtin-name.al`](check/fail/reserved-builtin-name.al), [`check/fail/reserved-handles-name.al`](check/fail/reserved-handles-name.al), [`check/fail/args-reserved-names.al`](check/fail/args-reserved-names.al) |
| `E_SHADOW` | [`check/fail/local-shadowed-by-loop-variable.al`](check/fail/local-shadowed-by-loop-variable.al), [`check/fail/parameter-shadowed-by-local.al`](check/fail/parameter-shadowed-by-local.al) |
| `E_STATE_HASH_MISMATCH` | **External:** `runtime/tests/test_host.c` (`tk-9d3982`). same-schema repair with mismatched descriptor source hash → refuse before migration |
| `E_STORE_WRITE` | **External:** `runtime/tests/test_store.c` (`tk-9abf8f`). failure before journal append → veto and retain previous state; see §7.8 for uncertain and post-commit failures |
| `E_STR_NOT_STORABLE` | [`check/fail/nested-stored-string.al`](check/fail/nested-stored-string.al), [`check/fail/stored-string.al`](check/fail/stored-string.al) |
| `E_TARGET_UNSUPPORTED` | **External:** al-ir layout / codegen profile (`tk-032412`, `tk-b077e4`). non-LP64 or unknown target profile → refuse build |
| `E_TYPE_ANNOTATION_NEEDED` | [`check/fail/arena-new-needs-type.al`](check/fail/arena-new-needs-type.al), [`check/fail/none-needs-type.al`](check/fail/none-needs-type.al) |
| `E_TYPE_MISMATCH` | [`check/fail/arena-handle-element-mismatch.al`](check/fail/arena-handle-element-mismatch.al), [`check/fail/array-equality.al`](check/fail/array-equality.al), [`check/fail/move-of-copy-place.al`](check/fail/move-of-copy-place.al), [`check/fail/arg-index-not-usize.al`](check/fail/arg-index-not-usize.al) |
| `E_UNIT_STALE_BASE` | **External:** `runtime/tests/test_unit.c` (`tk-3398c4`). unit compiled for a previous generation → refused, no mutation |
| `E_UNKNOWN_FIELD` | [`check/fail/unknown-literal-field.al`](check/fail/unknown-literal-field.al), [`check/fail/unknown-projected-field.al`](check/fail/unknown-projected-field.al) |
| `E_UNKNOWN_NAME` | [`check/fail/unknown-function.al`](check/fail/unknown-function.al), [`check/fail/unknown-local.al`](check/fail/unknown-local.al), [`check/fail/println-misspelled.al`](check/fail/println-misspelled.al) (span is the callee name; no follow-on diagnostic for its arguments) |
| `E_UNKNOWN_TYPE` | [`check/fail/unknown-field-type.al`](check/fail/unknown-field-type.al) |
| `E_UNKNOWN_VARIANT` | [`check/fail/unknown-enum-variant.al`](check/fail/unknown-enum-variant.al) |
| `E_VARIANT_PAYLOAD` | [`check/fail/payload-on-unit-variant.al`](check/fail/payload-on-unit-variant.al), [`check/fail/payload-variant-missing-payload.al`](check/fail/payload-variant-missing-payload.al), [`check/fail/payload-pattern-without-binder.al`](check/fail/payload-pattern-without-binder.al), [`check/fail/unit-pattern-with-binder.al`](check/fail/unit-pattern-with-binder.al) |
| `E_USAGE` | **External:** al-cli command dispatch (`tk-be4cdb`). bad CLI arguments → usage error, exit 2 |
| `E_USE_AFTER_MOVE` | [`check/fail/use-after-consuming-match.al`](check/fail/use-after-consuming-match.al), [`check/fail/borrow-after-move.al`](check/fail/borrow-after-move.al), [`check/fail/field-projection-after-move.al`](check/fail/field-projection-after-move.al), [`check/fail/reinitialize-moved-out-local.al`](check/fail/reinitialize-moved-out-local.al) |
| `TRAP_ASSERT` | [`run/argument_first_trap.al`](run/argument_first_trap.al), [`run/assert_parks_without_rollback.al`](run/assert_parks_without_rollback.al) |
| `TRAP_CAST_RANGE` | [`run/cast_bad_enum_discriminant.al`](run/cast_bad_enum_discriminant.al), [`run/cast_float_above_i64.al`](run/cast_float_above_i64.al) |
| `TRAP_DEADLINE` | [`run/deadline_branching_recursion.al`](run/deadline_branching_recursion.al), [`run/deadline_loop_continue.al`](run/deadline_loop_continue.al) |
| `TRAP_DIV_ZERO` | [`run/divide_by_zero.al`](run/divide_by_zero.al), [`run/remainder_by_zero.al`](run/remainder_by_zero.al), [`run/domain_error_parks_before_commit.al`](run/domain_error_parks_before_commit.al) (in a helper called by `step`) |
| `TRAP_INDEX_OOB` | [`run/array_index_out_of_bounds.al`](run/array_index_out_of_bounds.al) |
| `TRAP_INTERRUPT` | **External:** `runtime/tests/test_guard.c` (`tk-5deedf`). interrupt a running invocation at a safepoint; next invocation remains healthy |
| `TRAP_INT_OVERFLOW` | [`run/divide_min_by_minus_one.al`](run/divide_min_by_minus_one.al), [`run/overflow_i16_sub.al`](run/overflow_i16_sub.al) |
| `TRAP_INVALID_STATE` | **External:** al-codegen-c native harness (`tk-b077e4`). inject an out-of-range enum discriminant; matching traps; verified source alone cannot construct it |
| `TRAP_OOM` | **External:** `runtime/tests/test_host.c` with a small domain quota (`tk-9d3982`). arena growth denied → synchronous trap; `runtime/tests/test_arena.c` checks failed growth is atomic |
| `TRAP_SHIFT_RANGE` | [`run/shift_left_width.al`](run/shift_left_width.al), [`run/shift_right_width.al`](run/shift_right_width.al) |
| `TRAP_STACK_OVERFLOW` | [`run/recursion_stack_overflow.al`](run/recursion_stack_overflow.al) |
| `TRAP_STALE_HANDLE` | [`run/stale_handle_after_free.al`](run/stale_handle_after_free.al), [`run/stale_handle_after_reuse.al`](run/stale_handle_after_reuse.al) |
| `TRAP_UNWRAP_NONE` | [`run/unwrap_none.al`](run/unwrap_none.al) |
| `W_CAP_UNUSED` | [`check/pass/warn-unused-capability.al`](check/pass/warn-unused-capability.al) |
| `W_MIGRATE_UNUSED` | **External:** `al-check/tests/patch_checks.rs` (`tk-2192cf`). unused migration → warning; patch verification may still succeed |
| `W_UNUSED_PARAM` | [`check/pass/warn-unused-parameter.al`](check/pass/warn-unused-parameter.al) |
| `W_UNUSED_VARIABLE` | [`check/pass/warn-unused-local.al`](check/pass/warn-unused-local.al) |

## Open specification questions

None outstanding. The six cases settled by [amendment A34](../../DESIGN.md#11-amendment-log-revision-2) now have executable expectations:

- [`arena_json_slot_count`](run/arena_json_slot_count.al) and [`handles_initial_slot_bound`](run/handles_initial_slot_bound.al) distinguish the high watermark from reserved capacity.
- [`cast_float_integer_fractional_boundary`](run/cast_float_integer_fractional_boundary.al) checks that truncation precedes the integer range check.
- [`trailing_decimal_point`](syntax/fail/trailing_decimal_point.al) checks the position of the missing field name; [`float_exponent_notation`](syntax/pass/float_exponent_notation.al) and [`float_separator`](syntax/pass/float_separator.al) check accepted spellings.

## Integration obligations

The later release audit (`tk-b23522`) must match each fixture path to a discovered test invocation, not count files as passes. Raw invalid bytes, injected native faults, host quota exhaustion, store failures, emitted ABI symbols, transaction cancellation and timing need non-language inputs. Use the external test owners in the table; do not make a verified program manufacture impossible state. `tk-9d3982` checks that logs survive a rolled-back probation and that invocation locals are reclaimed; `tk-8274c3` checks timeout cancellation before dispatch; `tk-2192cf` checks inherited spans, derived plan kinds and unused migrations. `tk-b077e4` checks native call/stack bounds and symbol allow-lists on the built object.
