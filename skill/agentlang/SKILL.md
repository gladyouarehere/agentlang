---
name: agentlang
description: Inspect, edit, and recover a live agentlang cell through its CLI. Use for live state, patches, migrations, parked faults, and store-backed recovery.
---

# Operate a live cell

Use `--json`: read `result` on success and `error.code`, `error.details`, and `diagnostics` on failure. Work only on authorized cells. Discover with `list`; if a name is ambiguous, select the exact process ID from the listing. The prototype trusts same-user control clients to submit native bundles.

## Inspect, edit, verify

The examples below start from the **first** block of the [Quickstart](../../README.md#quickstart) (the fresh paused `counter`, with `$al`, `$work`, and `field` set up). Use the Quickstart's cleanup block when done.

<!-- guide: live-edit -->
```sh
"$al" list --json
"$al" inspect counter --brief --json
"$al" source counter --json > "$work/base.json"
"$al" eval counter 'state.count * 2' --json
base=$(field ir_hash < "$work/base.json")
field text < "$work/base.json" | sed 's/s\.count + s\.step_size/s.count + 2/' > "$work/edited.al"
"$al" apply counter "$work/edited.al" --base "$base" --dry-run --emit-patch "$work/review.al" --json
"$al" verify counter "$work/review.al" --json
"$al" patch counter "$work/review.al" --probation-ticks 0 --json
"$al" state counter --path count --json # still 41: no probation step ran
```

In normal operation, review the edit and use `apply` without `--dry-run`, or write a patch and use `verify` then `patch` as above. Anchor full-source edits to the `ir_hash` from the exact source you edited. Anchor handwritten patches to that hash in `base #HASH`. If it goes stale, reread the live source and reconcile the edits; don't just replace the hash. For a layout change, `migrate` names the running **old type's** `type_hash`, not the program hash; `..old` derives matching fields without modifying the old state. Keep normal probation enabled unless deliberately single-stepping a test.

Repeat `in` and `inout` at calls. Borrows cannot escape, and an exclusive `inout` cannot overlap another borrow. An owned place used as a value needs `move`; the old binding is then unusable. There are no implicit conversions: use `cast<T>` when checked conversion is intended. Integer overflow traps; use `wrapping_*` only for intentional wraparound. `caps` is a declaration, not a grant. `extern` must match the platform manifest; widening the host grant set requires explicit operator approval.

## Diagnose and repair a fault

Use `pause`, `tick`, and `eval` to single-step. Here we deliberately put the paused counter into a state that will overflow on the next step. Do not induce a fault on a real service.

<!-- guide: park -->
```sh
"$al" pause counter --json
"$al" tick counter 1 --json
"$al" eval counter state.count --json # 43
"$al" exec counter 'state.count = 9223372036854775807;' --json
rc=0
"$al" tick counter 1 --json > "$work/fault.json" || rc=$?
test "$rc" -eq 4
cat "$work/fault.json"
parked=$("$al" inspect counter --brief --json)
printf '%s\n' "$parked"
"$al" explain TRAP_INT_OVERFLOW --json
"$al" state counter --path count --json
```

A steady-state trap parks the cell without undoing writes it already made. A failed `tick` is not transactional either: `error.details.ticks_run` counts the steps that completed before the failing one, and `error.details.fault.tick` is the live tick afterwards (a trapped or timed-out step does not advance it; a step that fails a `--check-invariants` check does, with `E_INVARIANT_VIOLATION`). Inspect the state before running more steps; never resubmit the batch as a retry. Read `last_fault.trap`, `function`, `line`, `column`, and `expr` against the canonical source; an invariant fault names the invariant instead. If a running step will not return, `interrupt` requests a park at a safepoint. For bad state, repair it transactionally with `exec`, then `resume` (which checks invariants). For bad code, a successful fixing patch resumes a parked cell. If state is structurally invalid after a native fault, restore a retained snapshot or restart from a valid checkpoint instead of trying to edit that state.

<!-- guide: repair -->
```sh
"$al" exec counter 'state.count = 41;' --json
resumed=$("$al" resume counter --json)
printf '%s\n' "$resumed"
```

Default rollback restores older code on the current state; a different layout yields `E_ROLLBACK_NEEDS_MIGRATION`. Explicit snapshot rollback restores earlier code **and** state and reports discarded ticks. The Quickstart exercises both modes and restarting by name with `--store` and `--restore`. Checkpointed state is recoverable; later ordinary steps and `exec` edits are not replayed.

| Exit | Meaning |
|---|---|
| `0` | Success. |
| `1` | Static verification or compilation failed; no mutation was submitted. |
| `2` | Command usage error. |
| `3` | Target, I/O, or transport failure; after a lost reply check `inspect` and `history` before retrying. |
| `4` | The host refused the request or reported a fault; inspect the details for rollback, restored state, or parking. Only a failed `tick` keeps earlier effects: see `details.ticks_run`. |
