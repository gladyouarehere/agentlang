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

The JSON report lists each completed scenario under `scenarios`.

Each invocation emits one JSON report with `ok`, `host`, the names and count of passed checks, and an error on failure. Missing isolation or an unqualified host fails the gate; nothing is counted as skipped. Standalone `make test-e2e` does not run this gate.

The 64 MiB **store** is a private tmpfs for these tests; it survives process restarts, not unmount or power loss. The 64 MiB **host quota** applies per allocation domain, not to total process or machine memory. Process crashes and journal publication tests are not physical power-cut tests. A crash that must lose live ticks after a checkpoint (`recovery`, checkpoint lag) stops the native host before it kills `agentlangd`. A disconnected supervisor is a clean host shutdown, and that shutdown writes the final checkpoint ([DESIGN.md §7.8](../../../DESIGN.md#78-durable-generation-store--checkpoints)).
