---
id: tk-9abf8f
type: task
status: open
priority: high
title: [P7] Durable generation store, state checkpoints & lineage replay
created_at: 2026-12-03T01:37:23Z
updated_at: 2026-12-03T16:35:49Z
created_by: design-review
tags: durability, store, checkpoint, runtime, phase-7
---

## Goal
Make living programs durable per `DESIGN.md` §7.8: a per-cell generation store with an append-only journal, binary state checkpoints written by the reflective walker, restart from the latest committed generation, and **lineage replay** when the checkpoint is older than the code. Without this every live patch dies with the process, and "the running system is the source of truth" is false after the first reboot.

## Dependencies
- tk-2f79e7 (design contract consumed here).
- ``tk-be4cdb`` (`[P6]` CLI; implies host and RPC).
- May run in parallel with ``tk-3398c4`` and ``tk-f05768``.

## Owned Files
- `runtime/src/store.c`, `runtime/include/agentlang_store.h`, `runtime/tests/test_store.c`
- `compiler/crates/al-cli/src/cmd_checkpoint.rs`, `compiler/crates/al-cli/src/store.rs`, `compiler/crates/al-cli/tests/store.rs`
- `tests/e2e/store/**`
- Shared touches (one line each, document in a ticket comment): the extension table in `runtime/src/main.c` (`&al_ext_store`), the CLI command table, the `run` command's pass-through list for `--store` / `--restore` / `--checkpoint-every`. `host.c` is **not** touched: the store is an extension of ``tk-9d3982`` — it parses its own flags, sets the initial image and `load_state` in `pre_create`, and attaches observers (`on_commit` with veto, `on_event` for the journal, `on_shutdown` for the final checkpoint, `on_restore_fallback`) and the `checkpoint` method in `post_create`. The sidecar's `store_dir` is read by ``tk-8274c3`` from the host config, which `pre_create` fills.

## Detailed Requirements
1. **Layout** exactly as in `DESIGN.md` §7.8, rooted at `$XDG_STATE_HOME/agentlang/cells/<cell_name>/` (default `~/.local/state/agentlang/…`). `--store DIR` names the cell's store directory itself (the one containing `HEAD`); `--store` without a value uses the default. Directories `0700`, files `0600`. A lock file held with `flock` for the lifetime of the host: a second host on the same store fails with `E_STORE_LOCKED` (two writers would fork the lineage).
2. **Journal (`journal.ndjson`):** one JSON object per line with `seq`, timestamp, `kind` (`start`, `patch`, `rollback`, `exec`, `fault`, `checkpoint`, `grant`), generation number, `ir_hash`, `base_ir_hash`, `state_type_hash`, `status` (`committed`, `rolled_back`, `rejected`, `applied`), note, and for `exec` the source text. (The host never learns a `bundle_hash`; the journal does not record one.) Every kind arrives through the host's `on_event` observer, `exec` included. Appended with `O_APPEND` and `fsync`ed before the reply to the client is sent. On start, a torn last line (crash during append) is detected and ignored with a warning; any other malformed line is `E_STORE_CORRUPT`.
3. **Generations (`gen/<ir_hash>/`, layout per `DESIGN.md` §7.8):** on commit, write `ir.json` and `source.al` from the strings embedded in the loaded binary, and under `from-<base_ir_hash[0..16] | root>/` the embedded manifest and a copy of the binary as `cell.so` — the host has only the binary, not the client's bundle directory. Use temporary names and `rename`, `fsync` files and directories, then append the journal entry, then replace `HEAD` atomically. Order: generation, journal, `HEAD` — so that `HEAD` never names a generation that is not fully stored. One `ir_hash` reached from two bases has two `from-…` directories, because their migration code differs; lineage replay picks the one matching each journal edge.
4. **Checkpoints (`checkpoints/<seq>-<state_type_hash>.alstate`):**
   - Format: header (magic `ALSTATE1`, format version, target string, `ir_hash`, `state_type_hash`, tick count, generation, payload length, CRC-32 (IEEE) of the payload — implemented in `store.c`; the runtime contains no SHA-256), then the state block, then for each arena in `al_reflect_walk_arenas` order its `cap`, `high`, `len`, `free_head`, generation array, and slot buffer. Little-endian, LP64; a different target is `E_CHECKPOINT_TARGET`.
   - Write to a temporary file, `fsync`, `rename`. Keep the newest `K` checkpoints (default 3).
   - Load: verify magic, version, checksum, and `state_type_hash`; allocate arena buffers in the instance's domain and patch the arena pointers; run `al_reflect_validate`; then the cell's invariants. Any failure is `E_CHECKPOINT_INVALID` with the reason, and the next older checkpoint is tried.
   - Written on `shutdown` (before `destroy` runs, so a restored state was never destroyed), on the `checkpoint` method (`E_NO_STORE` without a store), and every `N` ticks with `--checkpoint-every N`.
5. **Start-up:**
   - `agentlang-host --store DIR` (no cell path): load the generation named by `HEAD`. With a cell path and an empty store: initialize the store with that bundle as generation 1. With a cell path and a non-empty store: allowed only when the bundle's `ir_hash` equals `HEAD` (`E_STORE_MISMATCH` otherwise).
   - `--restore`: load the newest valid checkpoint. If its `state_type_hash` differs from `HEAD`'s, perform **lineage replay**: follow the journal from the checkpoint's `ir_hash` to `HEAD`, and for each committed edge submit an in-process `patch` request for that edge's stored `cell.so` with `probation_ticks: 0` (so every step goes through the normal gates, migration, and invariant check) until the state has `HEAD`'s type. A missing generation or a gap in the lineage is `E_CHECKPOINT_LINEAGE_BROKEN`, naming the missing link; the host does not start with a guessed state.
   - Without `--restore`, or with no checkpoint: run `init`.
   - On-fault policy `restore` gains its fallback here: when no snapshot is retained, load the newest valid checkpoint (with lineage replay if needed) before giving up and parking.
   - `exec` transactions journaled after the checkpoint are *not* replayed (they are recorded as data, not as code); the start-up reply lists them so the operator knows what the checkpoint does not contain.
6. **CLI:** `agentlang run <cell-name | file.al | bundle> --store [DIR] [--restore] [--checkpoint-every N]`; `agentlang run <cell-name> --store` with only a name restarts a stored cell. `agentlang checkpoint <target>` writes one now and reports its path, size, and tick. `agentlang history <target>` shows journal-backed history across restarts when a store is configured.
7. **Failure policy:** a store write error during a commit fails the *patch* (rolled back, `E_STORE_WRITE`) rather than leaving a generation that would be lost on restart.

## Acceptance Criteria
- Turn the crash-boundary table from tk-246e7e into repeatable fault-injection tests at each durable commit stage, including a lost reply. Restart twice after each cut, assert the specified complete lineage, checkpoint state, grants and counters, and continue with one successful new commit. Cover same-hash repairs (+1 then ×2), A→B→A, snapshot rollback across a schema change, and the canonical byte fixtures and invalid-input cases from tk-2f79e7.
- `test_store.c`: journal append and re-read; torn-tail tolerance; corrupt-line detection; checkpoint round trip for a state with nested structs, arrays, options, and two arenas with free slots (restored state is equal under the reflective dump, and the next allocations return the same handles); every header and checksum corruption is rejected; retention of `K` checkpoints; second writer is locked out.
- E2E (`tests/e2e/store/`):
  1. Run with `--store`, apply a code patch and a migrating patch, `stop`; `run --store --restore` continues at the same generation, `ir_hash`, tick count, and state.
  2. **`kill -9` after a committed patch:** restart comes up on the patched generation (the commit was durable before the reply).
  3. **Lineage replay:** checkpoint at generation 1, two migrating patches, `kill -9`; restart with `--restore` migrates the old checkpoint through both generations to `HEAD`'s schema, with handles intact.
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
