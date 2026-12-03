# Patch queue model

Run `python3 tests/model/patch_queue.py` (standard library only). It explores a paused cell with one FIFO cell thread, up to three independent one-shot clients, no background ticks, one probation tick per activation and full snapshots. Timeout may win at any point while queued; dequeue takes ownership and excludes timeout. Replies may be delayed after the worker finishes, so reply order need not match execution order.

The initial program P, generation 1, has `{count: 41}`. Both patches name P as their base. A migrates to `{count, step: 2}` and its successful tick adds one. B changes code only and its successful tick adds two. Either tick can instead write `count = 999` and trap. A may also trap during migration. R reads the complete typed root; tuples in the output are field values in schema order. Program letters stand for distinct IR hashes. History generation is reported next to each writer result (`None` for a rejection or cancellation), not as an extra RPC response field.

The deterministic search starts with A alone, enables failures, then adds B and R. It checks every enabled edge and merges histories only when their model state, results and real-time ordering constraints are equal. At completion a separate oracle tries every serial client order consistent with reply-before-submit edges; results, final image and last allocated generation must agree. On failure the search prints the client and transition sequence from the initial state. The startup checks include invalid histories that would otherwise hide a stale read, a leaked trial value or execution after cancellation.

## Replay inputs for host/RPC tests

Start a fresh paused cell for each row. `A!`/`B!` select a tick that writes 999 then traps; `Am!` selects a migration trap. An arrow waits for the preceding reply. Brackets enqueue requests in order before releasing the cell thread. Use a worker barrier for the timeout case, not a sleep.

| Schedule | Required observations |
|---|---|
| `[A, B, R]` | A commits generation 2; B gets `E_PATCH_STALE_BASE` without migrating; R sees `{count: 42, step: 2}`. |
| `Am! → B → R` | A gets `E_MIGRATION_TRAP`, no generation; B commits generation 2; R sees `{count: 43}`. |
| `[A!, R, B]` | A gets `E_PROBATION_TRAP`, generation 2 rolled back; R sees the original `{count: 41}`; B commits generation 3. |
| `[B!, R, A]` | The failed code-only write is restored from the full snapshot; R sees `{count: 41}`; A commits generation 3. |
| `queue A; let A time out → [B, R]` | A gets `E_CELL_BUSY` and never executes; B commits generation 2; R sees `{count: 43}`. |

This checks the bounded model against DESIGN.md §§7.3, 7.5–7.6 and 8.2, not the C host or socket implementation. It does not model timing, memory ordering, durable storage, manual rollback or other gate failures.
