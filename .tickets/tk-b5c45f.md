---
id: tk-b5c45f
type: task
status: done
priority: high
title: Decide v0.6 cold-restart qualification on one integrated revision
created_at: 2026-12-05T07:25:27Z
updated_at: 2026-12-05T17:03:16Z
created_by: codex
model: openai-codex/gpt-6.2-astra
tags: v0.6
depends_on: tk-dced2b, tk-28459a, tk-235579
---

This is the decision, not a promise of v0.6.0. DESIGN.md §10.5 limits the claim to the recorded x86-64 Linux guest, ext4 and virtual disk configuration.

## Owned Files
`tests/verification/README.md`, release markers in `README.md`, `DESIGN.md`, `AGENTS.md`; `compiler/Cargo.toml`, `compiler/Cargo.lock`, `bench/latency/Cargo.lock` only for the product version on the candidate. Keep older results intact.

## Acceptance
- Freeze one candidate containing both scenario integrations and all post-v0.5 fixes, record SHA before running. Verify dependency ancestry; run the oracle self-test and both guests from clean disposable images. Record guest/image/checksums, host binaries/profile, boot IDs and disk identity, filesystem and flush/cache settings, UIDs, exact commands, counts/skips, distinct proposal/commit/parent evidence and measured state. No imported pass/skip or physical power-loss claim. Retain the current ABI, wire, checkpoint and journal formats.
- Re-run the prior standalone and real-UID Managed gates on the same candidate, including the offline exact-base oracle. Do not qualify a new CPU, libc, storage controller or all filesystems. Missing prerequisites or an unexplained outcome: publish no-go with a reproducible blocking ticket, keep v0.5.0 the last qualified release. Do not promote a failing candidate.

## Verify
Run each from the repository root: `python3 -B tests/reboot/vm.py --smoke`, `python3 -B tests/reboot/oracle.py --self-test`, `python3 -B tests/reboot/clean.py`, `python3 -B tests/reboot/unclean.py`. Retained gates: `make test`, `make asan`, `make -C runtime check-compilers`; `make test-projects`, `make test-array-extents` and `make test-managed` with the production host and again with `AGENTLANG_HOST=runtime/build/asan/agentlang-host`; `python3 -B tests/projects/managed_prepare/oracle.py --reference` and `--candidate`; `python3 -B tests/verification/check_evidence.py`. Record scope limits and the decision against the candidate SHA.

## Log
- 2026-12-05T07:25:27Z [codex] created
- 2026-12-05T07:30:27Z [codex] updated
- 2026-12-05T07:32:26Z [codex] updated
- 2026-12-05T07:34:38Z [codex] updated
- 2026-12-05T16:43:49Z [claude] claimed (ttl=2h)
- 2026-12-05T16:48:27Z [claude] note: Candidate frozen before any gate: 946f1e4574aa46131a5e10507162f13613e39647 (branch agent/tk-b5c45f-claude) = origin/main dc0d799 + 26cd989 (tk-80a49a: adds the missing unclean_approved cut that tk-28459a's acceptance required, plus an oracle precedence fix) + 0.6.0 version bump. Ancestry verified for tk-928ed1 1b1f4f1, tk-c208da 6059d5a/ac96699, tk-dced2b 91ff8a0, tk-d8b746/db06b8 95c30ac, tk-28459a 88c4a70/dc0d799, tk-235579 daa1b5f/f7c212d, post-v0.5 fixes 7d1f4c9/668ff93/0fbdda6/13927e4.
- 2026-12-05T17:03:16Z [claude] heartbeat (ttl=30m)
- 2026-12-05T17:03:16Z [claude] note: Decision GO. All gates on candidate 946f1e4 (clean tree before/after each): oracle --self-test 19 checks (5 cases incl. new unclean_approved, 13 mutations rejected); vm.py --smoke 18/18; both negative preflights exit 2; clean.py 26/26 oracle accepted; unclean.py 4/4 (pending, approved, lost_reply, never_sent), each on a new ext4 disk with an external QEMU SIGKILL and two reopens. make test 475 cargo + e2e 8/8; make asan; check-compilers; test-managed 302/302 with production and ASan hosts; test-projects 9/9 x2; test-array-extents 14/14 x2; managed_prepare oracle --reference/--candidate ok; check_evidence 576/0; demo run.sh ok; foreign_uid ok on 4 builds.
- 2026-12-05T17:03:16Z [claude] note: Limits recorded: one QEMU 11.1.2/kernel 7.3.6-arch1-2/glibc 2.44 pinned/ext4 defaults/virtio-blk raw combination; store image on the outer host's tmpfs, so a QEMU kill loses guest RAM only and flush ordering/volatile disk cache/physical power loss are NOT exercised; cut points are causal (after acknowledgements), no cut inside a write. Record commit eafabfc (doc-only) also corrects the managed-counter cold-reopen runbook: --initial on a nonempty store is refused for a different seed (seed identity mismatch), it does not replace user data. make test-e2e re-run on eafabfc: 8/8.
- 2026-12-05T17:03:16Z [claude] done: v0.6.0 qualified on candidate 946f1e4; record in eafabfc integrated on main (tests/verification/README.md#v060-release--qualified). All reboot and retained gates pass on the same SHA; see comments for counts and limits.
