---
id: tk-b5c45f
type: task
status: open
priority: high
title: Decide v0.6 cold-restart qualification on one integrated revision
created_at: 2026-12-05T07:25:27Z
updated_at: 2026-12-05T07:34:38Z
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
