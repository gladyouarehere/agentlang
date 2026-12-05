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

Each invocation emits one JSON report with `ok`, `host`, the names and count of passed checks, and an error on failure. Missing isolation or an unqualified host fails the gate; nothing is counted as skipped. Standalone `make test-e2e` does not run this gate.

The 64 MiB **store** is a private tmpfs for these tests; it survives process restarts, not unmount or power loss. The 64 MiB **host quota** applies per allocation domain, not to total process or machine memory. Process crashes and journal publication tests are not physical power-cut tests.
