---
name: agentlang
description: Inspect, edit, and recover a live agentlang cell through its CLI. Use for live state, patches, migrations, parked faults, and store-backed recovery — as a delegated managed agent (one stream, `agentlang managed --fd`) or with the operator's trusted standalone tools.
---

# Operate a live cell

Use `--json`: read `result` on success and `error.code`, `error.details`, and `diagnostics` on failure. Work only on authorized cells.

**Pick the mode from what you were given, never the other way round.**

- You were handed a **descriptor** (e.g. fd 3) for one cell: you are a **managed agent**. Use only `agentlang --json managed --fd FD METHOD` ([managed mode](#managed-mode-one-delegated-stream)). Do not look for sockets, runtime directories or a host; there is no fallback.
- You run as the operator with the operator's own socket directory: the **standalone** v0.1 interface ([standalone mode](#standalone-mode-trusted-operator-tools)). Its clients are fully trusted and submit native code; it is never handed to an agent.

## Managed mode: one delegated stream

The operator runs `agentlangd` for one cell and gave you the other end of a connected stream; your process has a different Unix UID and no access to the operator's files, socket or store ([DESIGN.md §8.5.1](../../DESIGN.md#851-managed-single-cell-updates-v02-release-contract)). Each command reads **one** params object from stdin. The [managed counter runbook](../../examples/managed-counter/README.md) runs this end to end with two real UIDs (`examples/managed-counter/run.sh`).

| Method | stdin | Result |
|---|---|---|
| `inspect` | `{}` | `status` (`starting`, `ready`, `recovering`, `crash_loop`), `host_status`, `last_fault`, `restored_tick`, `skipped_exec`, `commit_id`, `ir_hash`, `state_type_hash`, `granted` |
| `source` | `{}` | canonical `text`, `ir_hash`, `commit_id` of one published generation |
| `state` | `{}` or `{"path":…,"offset":…,"limit":…,"depth":…}` | projected state; page large values |
| `verify` | `{"base_commit":N,"base_ir_hash":H,"source":TEXT}` | candidate `ir_hash`, sorted `added_caps`; no build, no mutation |
| `submit` | as `verify` plus `"nonce":` 32 lowercase hex | a receipt: `committed` (`commit_id`, `generation`), `pending`, `dispatching`, `denied`, `failed`, `not_committed` |
| `proposal` | `{"proposal_id":ID}` | the latest receipt for that ID |

```sh
printf '{}' | agentlang --json managed --fd 3 inspect > head.json
printf '{}' | agentlang --json managed --fd 3 source > base.json     # edit result.text, or write a patch
agentlang --json managed --fd 3 verify < verify.json                 # {base_commit, base_ir_hash, source}
agentlang --json managed --fd 3 submit < submit.json > receipt.json  # same + nonce; keep submit.json
```

- **Anchor** `base #ir_hash`, `base_commit` and `base_ir_hash` to one published generation. `source` returns the text and both base fields; get `state_type_hash` for `migrate` from `inspect` with the same `commit_id` and `ir_hash`. If either changed, fetch the source again. Never just swap the hash: a same-IR repair still advances the commit.
- **Check the unedited workspace**, not just the `diff` base. Before editing a local project, compare its `check --json` `result.ir_hash` to the saved `source` hash. On mismatch reconcile the pristine project first. Otherwise a valid patch can revert another author's edit while carrying the correct live commit and hash.
- **Prepared params (v0.5.0 handoff).** `agentlang prepare REPLY.json PRISTINE EDITED [--nonce HEX]` turns the saved `source --json` reply, the unedited project copy the edit started from and the edited project into exactly the `verify` params, or with `--nonce` the `submit` params. It runs offline and never creates a nonce. Exit 1 `E_PATCH_STALE_BASE` means your unedited copy is not the saved live program: reconcile before editing again. A local success does not mean the base is current; only `verify`/`submit` decide that. [Runbook](../../examples/work-queue/README.md#prepared-handoff-agentlang-prepare).
- **Verify first.** For submission, add only a fresh nonce to the saved verify params; do not derive the patch again from a mutable workspace. Empty `added_caps`: `submit` dispatches and returns the final receipt. Otherwise `pending` means **not installed**: give the operator the `proposal_id`, capabilities and reason, then poll `proposal`. `denied` (`E_CAP_NOT_GRANTED`) is the operator's decision; do not resubmit it. Only one request may wait for approval (`E_CELL_BUSY` for another).
- **Exit codes:** `0` valid result including `pending`; `1` compiler diagnostics; `2` usage; `3` transport or untrustworthy reply, **outcome unknown**; `4` refused, denied, stale, busy or rolled back.
- **Uncertain result (exit 3):** for a submitted patch or decision, query `error.details.proposal_id` with `proposal`. The supervisor can report an uncertain journal sync even if your own stream is intact. Get a fresh channel if it closed. `unknown_proposal`: resend the **identical** params (same nonce); never retry with a fresh nonce. `pending`/`dispatching`: poll. A terminal receipt is the answer. If the preliminary `inspect` failed, the CLI did not send `submit`.
- **Busy or recovering** (`E_CELL_BUSY`, `details.status`): nothing was dispatched; wait and `inspect`.
- **After a restart** `inspect` shows `restored_tick` and `skipped_exec`: state resumes from the last checkpoint, not the last tick. Committed generations and grants remain.
- **Parked fault:** `host_status: "parked"` with `last_fault`; state stays readable. Recover with a **source repair** (a code fix and/or a `migrate` that rewrites the bad state, `return S { field: v, ..old };`) submitted like any patch; it runs one probation step and, if that passes, the cell runs again. If it is still parked, ask the operator for an invariant-checked `resume`. You have no `resume`, `exec`, `tick`, `eval`, `rollback` or `apply`.

## Standalone mode: trusted operator tools

Discover with `list`; if a name is ambiguous, select the exact process ID from the listing. The prototype trusts same-user control clients to submit native bundles.

### Inspect, edit, verify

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

### Diagnose and repair a fault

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
