# Managed release gate

From the repository root, as the **unprivileged operator**, run both profiles:

```sh
make test-managed
make -C runtime BUILD=build/asan SANITIZE='-fsanitize=address,undefined -fno-omit-frame-pointer -g -O1' all
AGENTLANG_HOST=runtime/build/asan/agentlang-host make test-managed
```

Use the [two-principal demo prerequisites](../../../examples/managed-counter/README.md#prerequisites): x86-64 Linux/glibc, user and mount namespaces, a subordinate UID and GID, distro mapping helpers, private operator home, bubblewrap, util-linux, Python, Rust, C compiler and binutils. The launcher must be able to observe its own worker via `/proc`. No usernames, hostnames or fixed UIDs are required. The demo supplies the actual production processes, agent stream, operator socket and quota-limited store. No `sudo`, external service or pre-populated store is needed.

Each invocation emits one JSON report with `ok`, `host`, the names and count of passed checks, and an error on failure. Missing isolation or an unqualified host fails the gate; nothing is counted as skipped. Standalone `make test-e2e` does not run this gate.

The 64 MiB **store** is a private tmpfs for these tests; it survives process restarts, not unmount or power loss. The 64 MiB **host quota** applies per allocation domain, not to total process or machine memory. Process crashes and journal publication tests are not physical power-cut tests.
