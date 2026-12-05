# Managed release gate

From the repository root, as the **unprivileged operator**, run both profiles:

```sh
make test-managed
make -C runtime BUILD=build/asan SANITIZE='-fsanitize=address,undefined -fno-omit-frame-pointer -g -O1' all
AGENTLANG_HOST=runtime/build/asan/agentlang-host make test-managed
```

Use the [two-principal demo prerequisites](../../../examples/managed-counter/README.md#prerequisites): x86-64 Linux/glibc, user and mount namespaces, a subordinate UID and GID, distro mapping helpers, private operator home, bubblewrap, util-linux, Python, Rust, C compiler and binutils. The launcher must be able to observe its own worker via `/proc`. No usernames, hostnames or fixed UIDs are required. The demo supplies the actual production processes, agent stream, operator socket and quota-limited store. No `sudo`, external service or pre-populated store is needed.

The scenarios run in order, each with a fresh store: `boundary`, `limits` and `recovery` use the counter seed. `projects` covers the v0.3 project flow ([DESIGN.md §10.1](../../../DESIGN.md#101-v03-reproducible-multi-file-programs), [work-queue flow](../../../examples/work-queue/README.md#managed-editing-operator-and-agent)). The operator packs `examples/work-queue/queue.alproj` and must get exactly `tests/projects/work_queue/expected.al`. It then bootstraps `work_queue` from that canonical `.al`. The agent edits members in its own `0700` workspace, which the operator cannot read. Each edit starts from one saved `source` reply, goes through offline `diff`, and only the patch text is sent with `verify` and `submit`. The scenario checks state, head, grants, journals and receipts for:

- an ordinary commit;
- a stale pair after a commit;
- a stale `commit_id` whose `ir_hash` is current, caused by a same-hash repair in between;
- a `log` capability: one request denied, one exact request approved;
- a manifest or path sent instead of patch text;
- reopening the store after each commit.

`array_extents` covers the v0.4 one-literal resize ([DESIGN.md §10.3](../../../DESIGN.md#103-v04-fixed-array-extents), [`array_extents.py`](array_extents.py)). The operator bootstraps the frozen v0.3 program `tests/projects/work_queue/expected.al`. The agent copies `examples/work-queue/with-extents` into its own `0700` workspace and reaches the eight-slot program through ordinary patches only, each derived offline from one saved `source` reply:

1. It adopts the four-slot spelling at the same layout and state type hash.
2. It briefly replaces the step so that the live queue operations wrap a queue of distinct jobs (`[55, 66, 0, 44]`, head 3), then restores the project's step.
3. It changes exactly `items: [i64; 4]` to `8` and supplies `migrate_capacity.al`.

Expected states, FIFO orders and hashes come from the independent oracle in `tests/projects/work_queue/extents/expectations.json`. The scenario checks:

- the distinct operator and agent UIDs and the selected host binary;
- a manifest or path sent instead of patch text;
- offline `diff` refusing the resize without a migration;
- a stale `commit_id` whose `ir_hash` is current again;
- a migration that traps on the wrapped ring: failed receipt, state, head and grants unchanged;
- the resize committing directly, with no capability to approve, while the agent's stream is disconnected and the daemon is killed;
- the receipt from a fresh delegation, the wrapped jobs in order in eight slots (reflected as `[i64; 8]`), and the eight-slot canonical source;
- a durable reopen.

`prepared` exercises the v0.5.0 handoff ([DESIGN.md §10.4](../../../DESIGN.md#104-v05-exact-base-managed-handoff), [`prepared.py`](prepared.py)). The operator bootstraps the frozen v0.3 program. The agent runs the [`prepared-*` runbook blocks](../../../examples/work-queue/README.md#prepared-handoff-agentlang-prepare) as its own UID. It freezes the pristine project, prepares the verify params, submits those saved params with a nonce, and looks up a receipt on a fresh stream. The scenario checks:

- the distinct operator and agent UIDs and the selected host binary;
- the prepared `verify` and `submit` objects: exact keys, the saved commit and hash, the ordinary offline patch and no path. `--json` wraps the same object, and identical inputs give identical bytes;
- `verify` alone leaves head, grants, state and journals unchanged; an intervening workspace edit is not submitted, and repeating the submit block cannot replace the original nonce;
- a FIFO change: the receipt against the independently read journal commit and its parent, the live program hash and source, the actual queue (`[22, 33]`), and the operator's review of the exact source;
- a stale pristine copy refused by `prepare` with `E_PATCH_STALE_BASE` (exit 1), without the agent stream and without printing params, also through the verify block;
- after the head has returned to the same hash, the old verify params refused, and old params prepared again locally refused by `submit` without a receipt;
- a `log` capability pending until the operator approves that exact proposal: identical params return the same pending receipt, a different proposal ID cannot be approved, and approval then commits the edit;
- a submit reply lost on the real stream, followed by a `SIGKILL` of the daemon. The retained params reconcile to exactly one durable commit, resending them commits nothing more, and the same inputs and nonce reproduce them byte for byte;
- a durable reopen, and no workspace path anywhere in the store.

`projects` and `array_extents` remain independent controls with hand-written params.

The JSON report lists each completed scenario under `scenarios`.

Each invocation emits one JSON report with `ok`, `host`, the names and count of passed checks, and an error on failure. Missing isolation or an unqualified host fails the gate; nothing is counted as skipped. Standalone `make test-e2e` does not run this gate.

The 64 MiB **store** is a private tmpfs for these tests; it survives process restarts, not unmount or power loss. The 64 MiB **host quota** applies per allocation domain, not to total process or machine memory. Process crashes and journal publication tests are not physical power-cut tests. A crash that must lose live ticks after a checkpoint (`recovery`, checkpoint lag) stops the native host before it kills `agentlangd`. A disconnected supervisor is a clean host shutdown, and that shutdown writes the final checkpoint ([DESIGN.md §7.8](../../../DESIGN.md#78-durable-generation-store--checkpoints)).
