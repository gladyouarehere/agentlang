# v0.4 fixed-array extents: standalone upgrade and resize proof

`run.py` proves the standalone half of the v0.4 release gate
([DESIGN.md §10.3](../../../DESIGN.md#103-v04-fixed-array-extents), A53). The actual v0.3.0
release writes a durable store. The candidate reopens it, adopts the four-slot v0.4 spelling, and
grows the live queue from four to eight slots by editing one literal. All of this happens in one
process. Every observation comes from the running cell: its state, entry results, `source`,
`inspect`, `history`, the store's `HEAD` and journal. The expected FIFO states are in
[`expectations.json`](expectations.json). They were derived by hand from the ring-buffer
semantics and are never captured from a run.

## Running it

```sh
make test-array-extents
AGENTLANG_HOST=runtime/build/asan/agentlang-host make test-array-extents
```

The target builds the candidate (`make all`). On first use it builds the frozen v0.3.0 tools
offline into `build/compat-v0.3.0`; this takes a few minutes. It then runs `run.py`. To reuse
tools prepared elsewhere, set `AGENTLANG_COMPAT_OLD=DIR`. This works with no interaction, the
same way as the [compatibility runner](../../projects/work_queue/compat/README.md#selecting-the-binaries):

```sh
python3 -B tests/projects/work_queue/compat/run.py prepare --old "$OLD"   # once
AGENTLANG_COMPAT_OLD="$OLD" python3 -B tests/e2e/array_extents/run.py     # or --old "$OLD"
```

The candidate is `--cli`/`--host`, else `$AGENTLANG`/`$AGENTLANG_HOST`, else this checkout's
`compiler/target/debug/agentlang` and `runtime/build/agentlang-host`. Missing or unidentified
tools, old or new, are a `FAIL`, never a skip. The old tools are checked by the compatibility
runner itself: commit, tree, every source blob and both binary digests. This proof uses that
runner's public commands (`check`, `write`) and does not reimplement it.

The `tools` line and the final JSON record the resolved path and SHA-256 of the candidate CLI
and host. For every host this proof starts, it checks that `/proc/<pid>/exe` is the selected
host and that the host runs under the test's effective uid. Each such observation is recorded
under `observed`.

## Cases

The cases run in order on one store and, until the forced restart, on one host process.

| Case | What is proved |
|---|---|
| `v03_control` | `compat/run.py check` passes with this candidate: the frozen v0.3.0 oracle and checkpoint are retained, unchanged |
| `old_store` | `compat/run.py write`: v0.3.0 writes generation 2 (commit 12), wrapped queue `[55, 66, 0, 44]` head 3 and checkpoint `16.alstate` with its pinned bytes |
| `reopen_v03_store` | The candidate restores that checkpoint and runs the edited v0.3 program. The program is identified by its pinned `ir_hash` and source digest. It still refuses `-7` |
| `adopt_same_layout` | `apply` of the four-slot project (`[0; _]`, `.items.len`) at the v0.3 base is code-only (`migrated: false`). The state type hash and the state are unchanged. `source` returns `four.al`, keeping `.len` and `_`. The adopted code accepts `-7`; the wrapped queue becomes full and refuses `77` |
| `resize_without_migration` | The project differs from the published one only in `items: [i64; 4]` → `[i64; 8]`. `apply` without `--migrate` returns `E_MIGRATE_UNDERIVABLE`, with a skeleton bound to the four-slot type. Generation, state, history and journal bytes are unchanged |
| `resize_wrong_source_hash` | A correct body bound to the eight-slot source type (`migrate_wrong_source.al`) is refused with `E_PATCH_HASH_MISMATCH`. Nothing is sent |
| `resize_trapping_migration` | `migrate_unwrapped.al` forgets the old modulus and traps (`TRAP_INDEX_OOB`) on the wrapped queue. The result is `E_MIGRATION_TRAP` with `rolled_back: false`. The rejected history entry has no generation; generation, state and `HEAD` are kept |
| `resize_failed_probation` | The resize with the canonical migration and a step that indexes past `items.len` fails probation (`E_PROBATION_TRAP`, `rolled_back: true`). The attempt consumes a generation number; the previous generation and its state are restored |
| `resize_success` | `apply --migrate examples/work-queue/with-extents/migrate_capacity.al` migrates from the four-slot to the eight-slot state type hash, in `apply` and in `history`. The full wrapped queue `[55, 66, -7, 44]` head 3 becomes `[44, 55, 66, -7, 0, 0, 0, 0]` head 0, which needs the old modulus. `source` returns `eight.al`: the only capacity literal is the declaration, and `[0; _]` is not turned into `[0; 8]` |
| `snapshot_rollback` | `rollback --mode snapshot` restores the four-slot code, state type and pre-resize state; the job queued after the resize is discarded. The resize is then applied again |
| `fill_drain_reuse` | Eight jobs are queued and a ninth is refused (`rejected` counts it). After two dequeues, the freed slots 0 and 1 take the next jobs at the wrapped tail |
| `checkpoint_restart` | Checkpoint, then `kill -9` (pidfd) and `run work_queue --store … --restore`. Generation, program, tick, state and journal history are equal; nothing is replayed or skipped. The queue then drains in FIFO order and reuses slot 2 |
| `inputs_unchanged` | The shared v0.4 fixtures (`tests/projects/work_queue/extents/`, the example project and its migration), the v0.3 oracle and the compatibility pins are byte-identical after the run |

The two negative migrations here and the probation edit in `expectations.json` are wrong on
purpose. Each one is applied only to a private copy of the project. The shared v0.4 fixtures
come from the FIFO task: `four.al`, `eight.al`, the pins and `capacity_edit` in
`tests/projects/work_queue/extents/expectations.json`, and the example project with its
migration.

The last line is one JSON object, `{"name": "v04-array-extents-standalone", "ok": true|false,
"cases": {...}, "tools": {...}, "observed": [...]}`. On failure it names the failed case. Exit
status is 0 or 1. Each run uses its own temporary directory and private runtime directory, and
stops its hosts on every exit path. It needs no network, root or managed endpoint. The suite
has no `run.sh`, so `make test-e2e` does not run it: it needs the frozen v0.3.0 build.
