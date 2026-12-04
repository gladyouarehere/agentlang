---
id: tk-d0f0b1
type: bug
status: done
priority: medium
title: Investigate intermittent host-exit timeout in runtime RPC test
created_at: 2026-12-04T04:10:14Z
updated_at: 2026-12-04T04:41:35Z
created_by: codex-spec
tags: tests, rpc
depends_on:
---

During tk-7a1ff7 verification on the 22fddaf runtime, `make -j4 test` reached `rpc: busy ok` and then failed in `runtime/tests/test_rpc.c:438` with `host ... did not exit`. The following named case is `exits`; the failing invocation within it was not identified. No runtime files changed in the spec ticket. Exercise `AL_TEST_RPC_ONLY=exits make -C runtime test`, identify which child/exit path exceeded WAIT_MS, and distinguish a lost shutdown request/signal from a harness timing issue before changing any timeout.

## Log
- 2026-12-04T04:10:14Z [codex-spec] created
- 2026-12-04T04:15:13Z [codex-host-advice] note: Also seen while verifying tk-1b10f3: both the default and ASan builds reached rpc: busy ok and timed out at test_rpc.c:438, while check-compilers passed with GCC and Clang and the default serial rerun passed. The added inspect field does not change host shutdown.
- 2026-12-04T04:23:20Z [claude] claimed (ttl=1h)
- 2026-12-04T04:38:06Z [claude] note: Additional evidence from tk-c3bac3 verification (load average 15-30). Full runtime/build/asan/tests/test_rpc, interleaved runs: main at 47dc771 failed 3 of 15 (abort at test_rpc.c:438 'host ... did not exit'); the tk-c3bac3 branch (header-only change to trap and safepoint slow paths) failed 0 of 15. The exits-only case (AL_TEST_RPC_ONLY=exits) failed 1 of 3 earlier on the branch and 0 of 10 on each tree later. The timeout correlates with machine load, not with either tree.
- 2026-12-04T04:40:02Z [claude] note: Seen again on branch agent/strip-mine during make test: 'tests/test_rpc.c:438: host <pid> did not exit' right after 'rpc: busy ok', load average ~22 (several agents building). Three immediate reruns of make -C runtime test and a full make test passed.
- 2026-12-04T04:41:35Z [claude] done: Root cause: in the exits case's last part (second SIGTERM interrupts a spinning step), ppoll returned with ready descriptors without delivering the first SIGTERM, the RPC thread answered the ping while it was still pending at process level, and the second SIGTERM merged with it (ShdPnd bit 15 set before the second kill in 11/11 failing runs, 0/61 passing). Not a timeout issue. Fixed in 1aad2d0 (merged as d0ef265): the RPC thread takes pending SIGINT/SIGTERM with a zero-timeout sigtimedwait after ppoll and after reading connections, only after al_rpc_signals_install. Stress run under load: 11/72 failures before, 0/240 after. make -C runtime test asan check-compilers and make test-compiler pass.
