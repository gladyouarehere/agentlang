---
id: tk-db06b8
type: bug
status: done
priority: high
title: Oracle treats an unchanged same-IR program source as store reinitialization
created_at: 2026-12-05T09:54:01Z
updated_at: 2026-12-05T10:14:56Z
created_by: omp
tags: v0.6, confirmed
depends_on:
---

On a real ext4 store, the artifact source of the same-IR repair head is byte-identical to seed.al: a migrate-only patch changes the artifact/migration, not the program source (DESIGN.md §7.8, canonical program source). The oracle instead requires any non-root head's source to differ from the seed, so a legitimate unclean_pending / unclean_lost_reply reopen is rejected: 'observation [18]: the recovered source was reinitialized to the seed'.

Evidence: debugfs of the retained store, repair artifact 33b83c22.../source.al == tests/reboot/fixtures/seed.al (diff empty).

Fix: require a source change only when the head's ir_hash differs from the root's; keep the capability declaration check. Add a self-test transcript whose same-IR head returns the seed source and must pass; reinitialized state/marker remains rejected.

## Owned Files
tests/reboot/oracle.py

## Acceptance
oracle.py --self-test accepts a same-IR repair head with the seed program source and still rejects reinitialized state; a real unclean_pending transcript passes.

## Log
- 2026-12-05T09:54:01Z [omp] created
- 2026-12-05T09:54:07Z [omp] claimed (ttl=45m)
- 2026-12-05T10:14:56Z [omp] done: Fixed in 95c30ac, integrated in dc0d799. A same-IR repair keeps the base program source (the repair artifact's source.al is byte-identical to seed.al; only the artifact changes), so the oracle now requires a source change only when the head ir_hash differs from the root. Reinitialized state/marker remains rejected; a capability head must still contain its declaration. Self-test adds the accepted same-IR seed-source transcript (17 checks).
