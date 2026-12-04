---
id: tk-d0f0b1
type: bug
status: open
priority: medium
title: Investigate intermittent host-exit timeout in runtime RPC test
created_at: 2026-12-04T04:10:14Z
updated_at: 2026-12-04T04:15:13Z
created_by: codex-spec
tags: tests, rpc
depends_on:
---

During tk-7a1ff7 verification on the 22fddaf runtime, `make -j4 test` reached `rpc: busy ok` and then failed in `runtime/tests/test_rpc.c:438` with `host ... did not exit`. The following named case is `exits`; the failing invocation within it was not identified. No runtime files changed in the spec ticket. Exercise `AL_TEST_RPC_ONLY=exits make -C runtime test`, identify which child/exit path exceeded WAIT_MS, and distinguish a lost shutdown request/signal from a harness timing issue before changing any timeout.

## Log
- 2026-12-04T04:10:14Z [codex-spec] created
- 2026-12-04T04:15:13Z [codex-host-advice] note: Also seen while verifying tk-1b10f3: both the default and ASan builds reached rpc: busy ok and timed out at test_rpc.c:438, while check-compilers passed with GCC and Clang and the default serial rerun passed. The added inspect field does not change host shutdown.
