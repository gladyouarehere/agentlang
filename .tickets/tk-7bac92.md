---
id: tk-7bac92
type: bug
status: done
priority: medium
title: managed_host tests intermittently fail: ManagedHost::open returns Kind(WouldBlock)
created_at: 2026-12-04T21:36:11Z
updated_at: 2026-12-04T22:43:07Z
created_by: claude
model: claude-opus-5-5
tags: test, flaky, v0.2-followup
depends_on:
---

On origin/main 7bea894, 'cargo test --locked -p al-cli --test managed_host' failed 2/10 runs (plus once in make test-compiler) at load average ~4. The panic is at compiler/crates/al-cli/tests/managed_host.rs:53 (Fixture::open unwrap): called Result::unwrap() on an Err value: Kind(WouldBlock). Seen in bootstraps_an_empty_private_root_and_reopens_without_the_seed_bundle and restores_restart_budget_and_latch_and_resets_only_on_operator_or_sixty_seconds. The error is a bare ErrorKind, not the custom busy() error at compiler/crates/al-cli/src/managed_host.rs:303, so it likely comes from an EAGAIN path inside ManagedHost::open (non-blocking lock, socket accept/read timeout, or host startup handshake) that races under load. Expected: open either waits for the host deterministically or returns a structured, documented error; tests do not flake. Verify: loop the managed_host test target 50x with no failures, including under parallel load (e.g. alongside make -C runtime test).

## Log
- 2026-12-04T21:36:11Z [claude] created
- 2026-12-04T22:35:36Z [claude] claimed (ttl=1h)
- 2026-12-04T22:43:07Z [claude] done: Implemented in c4c2371 (on main). Cause: a concurrent test thread forking a host/build worker inherits the dropped root-lock fd until exec, so an immediate reopen hit the bare Kind(WouldBlock) of File::try_lock (5/20 before; 0/20 with --test-threads=1). Production unaffected: daemon opens its root once before forking; a real holder still gets E_STORE_LOCKED at once. Test-only fix in tests/managed_host.rs: reopens wait <=10 s for the payload-less lock error; refusal checks no longer pass on a transient lock; still-held checks assert WouldBlock. Checks: managed_host 50/50, 50/50 alongside make -C runtime test (load ~3.8), 30/30 at load ~15.6; make test-compiler passes.
