---
id: tk-d7f85b
type: bug
status: done
priority: low
title: coverage.md cites a renamed al-check diff test
created_at: 2026-12-04T17:57:15Z
updated_at: 2026-12-04T18:00:44Z
created_by: claude
tags: verification, coverage
depends_on:
---

python3 tests/verification/check_evidence.py reports 2 unresolved references: tests/verification/coverage.md:243 and :338 cite compiler/crates/al-check/tests/diff.rs::identical_and_order_only_edits_are_noops_even_with_migrate, but commit 61d5fa6 (tk-d2563c) renamed or replaced it (diff.rs now has identical_and_order_only_edits_require_a_migration). Acceptance: update both rows to the tests that now carry that evidence; check_evidence.py reports 0 unresolved.

## Log
- 2026-12-04T17:57:15Z [claude] created
- 2026-12-04T17:59:12Z [codex] claimed (ttl=45m, pid=3050268)
- 2026-12-04T18:00:44Z [codex] done: Implemented in b0630c9 on agent/tk-d7f85b; check_evidence.py checked 544 references with 0 unresolved.
