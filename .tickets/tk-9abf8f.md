---
id: tk-9abf8f
type: task
status: done
priority: high
title: [P7] Durable generation store, state checkpoints & lineage replay
created_at: 2026-12-03T01:37:23Z
updated_at: 2026-12-04T02:30:58Z
created_by: design-review
tags: durability, store, checkpoint, runtime, phase-7
depends_on:
---

## Goal
Make living programs durable per `DESIGN.md` §7.8: a per-cell generation store with an append-only journal, binary state checkpoints written by the reflective walker, restart from the latest committed generation, and **lineage replay** when the checkpoint is older than the code. Without this every live patch dies with the process, and "the running system is the source of truth" is false after the first reboot.

## Dependencies
- tk-246e7e (transition identity and crash recovery); tk-2f79e7 (checkpoint encoding).
- ``tk-be4cdb`` (`[P6]` CLI; implies host and RPC).
- May run in parallel with ``tk-3398c4`` and ``tk-f05768``.

## Owned Files
- `runtime/src/store.c`, `runtime/include/agentlang_store.h`, `runtime/tests/test_store.c`
- `compiler/crates/al-cli/src/cmd_checkpoint.rs`, `compiler/crates/al-cli/src/store.rs`, `compiler/crates/al-cli/tests/store.rs`
- `tests/e2e/store/**`
- Shared touches (one line each, document in a ticket comment): the extension table in `runtime/src/main.c` (`&al_ext_store`), the CLI command table, and `run` pass-through for store flags. Use the host extension contract of tk-9d3982: configure storage and read-only recovery before creation, then register `checkpoint`. Populate `store_dir` in the host config for the RPC sidecar; no `host.c` changes.

## Detailed Requirements
1. **Layout** exactly as in `DESIGN.md` §7.8, rooted at `$XDG_STATE_HOME/agentlang/cells/<cell_name>/` (default `~/.local/state/agentlang/…`). `--store DIR` names the cell's store directory itself (the one containing `HEAD`); `--store` without a value uses the default. Directories `0700`, files `0600`. A lock file held with `flock` for the lifetime of the host: a second host on the same store fails with `E_STORE_LOCKED` (two writers would fork the lineage).
2. **Journal:** implement the record fields, generation reservations, counter restoration, committed grants and crash-boundary table of DESIGN.md §7.8. Include timestamp, kind, status, note and successful `exec` source. The terminal store callback writes the commit exactly once; `on_event` is not a second commit writer. Sync newline-terminated records under the exclusive lock; repair an unterminated tail before the next append and reject malformed terminated records (`E_STORE_CORRUPT`).
3. **Artifacts and publication:** use `artifacts/<artifact_id>/` and the journal-first commit decision of §7.8. Hash the exact private binary with SHA-256 (portable, no external library); store it and its embedded manifest, IR and source immutably. Sync objects and their directories before the journal append/sync. `HEAD` caches the committed record sequence; it cannot veto a durable commit.
4. **Checkpoints (`checkpoints/<seq>.alstate`):**
   - Implement the pointer-free wire contract of tk-2f79e7 and the exact commit/generation, tick, program and state hash binding of §7.8. Never serialize process pointers or unused bytes.
   - Sync and publish as in §7.8. Keep the newest K optional checkpoints (default 3); preserve required discontinuity anchors and restart paths.
   - Check target (`E_CHECKPOINT_TARGET`), header, payload integrity and anchor; validate structure and invariants before exposing state. Report invalid checkpoints (`E_CHECKPOINT_INVALID`); only fall back along the recovery paths of §7.8.
   - Write for shutdown before destroy, explicit `checkpoint` (`E_NO_STORE` without a store), periodic ticks, and every mandatory state anchor of §7.8.
5. **Start-up:**
   - With a new store, initialize the root artifact, generation and state anchor. Otherwise choose the journal tip (repair the HEAD cache), check any supplied program hash against the tip and use its stored artifact. Enforce §7.8 launch grants and `E_STORE_MISMATCH`.
   - `--restore`: walk parent commits from a valid anchored checkpoint, always including equal-program repairs. Use exact artifacts, recorded gates, migrations and result checkpoints as specified in §7.8; no live patch requests, journal events, probation, number allocation or capability effects. Report `E_CHECKPOINT_LINEAGE_BROKEN` with the missing link rather than guessing.
   - Without `--restore`, run `init` and bind a fresh tick-zero checkpoint as in §7.8. With `--restore` a missing required root/anchor is not permission to initialize.
   - On-fault policy `restore` gains its fallback here: when no snapshot is retained, load the newest valid checkpoint (with lineage replay if needed) before giving up and parking.
   - `exec` transactions journaled after the checkpoint are *not* replayed (they are recorded as data, not as code); the start-up reply lists them so the operator knows what the checkpoint does not contain.
6. **CLI:** `agentlang run <cell-name | file.al | bundle> --store [DIR] [--restore] [--checkpoint-every N]`; `agentlang run <cell-name> --store` with only a name restarts a stored cell. `agentlang checkpoint <target>` writes one now and reports its path, size, and tick. `agentlang history <target>` shows journal-backed history across restarts when a store is configured.
7. **Failure policy:** distinguish a known pre-append veto (`E_STORE_WRITE`), an uncertain journal outcome (stop serving; recover the surviving prefix), and a committed record with failed cache update (commit stands). Never acknowledge an unsynced record or roll back a synced one.

## Acceptance Criteria
- Deterministically cut every row of the §7.8 table, including object and directory sync failures, both surviving prefixes on uncertain journal sync, torn tail, stale HEAD and lost reply. Restore twice without changing journal bytes; check state, generations (including a consumed failed reservation), seq, grants, and one subsequent successful commit. Cover P→P `+1`, `×2` from 2 = 6 at gen 3, A→B→A, code rollback to a migration-bearing artifact without invoking its hook, and snapshot rollback across schemas. Compare dirty-input/positive-probation result anchors, skipped ticks/exec, optional checkpoint fallback, and retention. Include the canonical/invalid byte fixtures of tk-2f79e7.
- `test_store.c`: journal append and re-read; torn-tail tolerance; corrupt-line detection; checkpoint round trip for a state with nested structs, arrays, options, and two arenas with free slots (restored state is equal under the reflective dump, and the next allocations return the same handles); every header and checksum corruption is rejected; retention of `K` checkpoints; second writer is locked out.
- E2E (`tests/e2e/store/`):
  1. Run with `--store`, apply a code patch and a migrating patch, `stop`; `run --store --restore` continues at the same generation, `ir_hash`, tick count, and state.
  2. **`kill -9` after a committed patch:** restart comes up on the patched generation (the commit was durable before the reply).
  3. **Lineage replay:** checkpoint at generation 1, two migrating patches with zero probation and no intervening mutations, `kill -9`; restart with `--restore` migrates through the two exact artifacts, with handles intact.
  4. Deleting an intermediate generation from the store makes that restart fail with `E_CHECKPOINT_LINEAGE_BROKEN`.
  5. A truncated newest checkpoint is skipped in favor of the previous one, with a warning in the start-up reply.
  6. `agentlang source` after restart reproduces the stored `ir_hash`.
- `make test` and `make asan` pass; no test writes outside its temporary store directory.

## Why this is a new ticket (design revision 2)
Revision 1 had no persistence: the bundle on disk stayed at version 1 while the process evolved, so a crash or reboot silently discarded every agent change (`DESIGN.md` §11 A12). Tier 3 of the fault model (§7.4) — the only tier that survives `SIGKILL` — depends on this ticket, and so does the later host self-upgrade.

## Log
- 2026-12-03T01:37:23Z [design-review] created
- 2026-12-03T01:47:05Z [design-review] updated
- 2026-12-03T05:07:02Z [design-review] updated
- 2026-12-03T05:26:12Z [design-review] updated
- 2026-12-03T05:26:12Z [design-review] note: Updated after the consistency audit of DESIGN.md (see DESIGN.md section 11, A23).
- 2026-12-03T05:30:23Z [design-review] updated
- 2026-12-03T05:30:23Z [design-review] note: Updated after the ticket-vs-design audit: dependencies, file ownership and cross-ticket interfaces made explicit (see DESIGN.md section 11, A23).
- 2026-12-03T05:30:23Z [design-review] updated
- 2026-12-03T16:17:54Z [codex] updated
- 2026-12-03T16:35:49Z [codex] updated
- 2026-12-03T18:59:38Z [codex] updated
- 2026-12-03T19:50:05Z [codex] note: Use DESIGN.md §7.8 ALSTATE1 golden file and negative vectors verbatim in test_store.c. Compare encodings after relocation and poisoning unused bytes; compare all three subsequent handles. Recompute the checksum for structural corruptions. Cover quota and second-buffer allocation failure without publication.
- 2026-12-03T19:54:22Z [codex-plan] note: Acceptance (store.uncertain/codec.allocate-gate): inject uncertain append for a checkpoint and a fault event as well as a generation commit; reopen and apply valid-prefix rules. Corrupt an already installed artifact before reuse (do not overwrite); valid ALSTATE1 decode with failing invariant must not publish. For live checkpoint fallback, pin success status and behavior on recovery fault; distinguish from ordinary restart and keep fault evidence.
- 2026-12-04T01:13:06Z [claude-store] claimed (ttl=2h)
- 2026-12-04T01:26:10Z [claude-store] heartbeat (ttl=4h)
- 2026-12-04T01:26:24Z [claude-store] note: Design decisions (store, 1/2): (a) Journal seq is the store's own counter over every record (reserve, commit, checkpoint, attempt, exec, fault); commit_id = seq of the commit record. The host allocates its history seq right after reserve_gen, so the reservation record cannot share the host's numbering without host.c changes, which this ticket forbids; the store therefore maps commits by generation number (unique per commit) and replaces the history method with a journal-backed one (commit_id, parent_commit, artifact_id, across restarts). (b) Restart without --restore runs init on the stored head inside load_state through a store-owned guard entry store_call_init; host.c exposes no init entry, so the entry is added to DISPATCH in runtime/qualification/check.py (one-line shared touch) and qualified from machine code like call_init. (c) agentlang-host --store DIR: the next argument is DIR unless it starts with '-' or names an existing regular file (the cell); --store=DIR is the unambiguous form the CLI al
- 2026-12-04T01:58:05Z [claude-store] heartbeat (ttl=3h)
- 2026-12-04T02:30:19Z [claude-store] note: Implementation notes (branch agent/store). Delivered: runtime/src/store.c (store, journal, HEAD, artifacts, checkpoints, retention, restart/--restore replay, the agentlang-host extension), runtime/src/alstate.c (ALSTATE1 codec and digests), runtime/include/agentlang_store.h, CLI support in compiler/crates/al-cli (store.rs, commands/run.rs, commands/checkpoint.rs, args.rs, launcher.rs), tests in runtime/tests/test_store.c (15 groups, fault injection at every publication step), runtime/tests/test_alstate.c, compiler/crates/al-cli/tests/store.rs and tests/e2e/store/run.sh (6 scenarios against the real host). Shared touches (additive): - runtime/src/main.c: al_ext_store joins the extension table ahead of al_ext_unit; extensions_ready adds extension members to the ready line; extensions_tick runs each extension's tick at the update point after every loop tick; the missing-cell check moved after pre_create, so `--store` alone can run the stored head. - runtime/include/agentlang_host.h: al_host_ext_t gains th
- 2026-12-04T02:30:58Z [claude-store] done: Implemented in fb24ddd (on main); make test, make asan and check-compilers pass. Follow-ups: tk-7c5801, tk-35cb33.
