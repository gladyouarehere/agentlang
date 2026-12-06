---
id: tk-e8ba97
type: task
status: done
priority: medium
title: Grow and iterate typed sequences
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-06T02:24:42Z
created_by: release-planning
tags: linux-1.0, seq
depends_on: tk-6c8180, tk-d9d7e5
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
compiler/crates/{al-syntax,al-ir,al-check,al-codegen-c}/ and tests/conformance/, runtime/{src,include,platform,tests}/. Own the seq cases and tests/e2e/linux-language/seq.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Build a sequence larger than its initial allocation, remove elements and traverse it. Cover checked bounds, deterministic iteration, owned elements, invalidated borrows, allocation failure and checkpoint migration.

## Verification
Provide and run sh tests/e2e/linux-language/seq.sh from the repository root. Run make test-compiler. Run make -C runtime test asan check-compilers.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
- 2026-12-06T02:04:37Z [codex-sequences] claimed (ttl=45m)
- 2026-12-06T02:06:06Z [codex-sequences] note: §10.6 names sequences but does not choose a surface or removal/borrow contract. Implement Seq<T> with contextual seq_new, seq_push, seq_len, Copy-only seq_get and order-preserving seq_remove returning ownership. Iterate by counted index; do not expose an interior reference that a later growth could invalidate. Checkpoint logical elements only and derive elementwise migrations. Document the additive reflection kind and the exact semantics in DESIGN. Small shared al-cli touches classify sequence call arguments and migration suggestions consistently with the checker.
- 2026-12-06T02:13:11Z [codex-sequences] note: Clarification for owned-element traversal: support ordinary indexed places s[i], exactly as arrays delay resolution until argument evaluation is finished. This permits e.g. bytes_len(in s.jobs[i].data) without draining jobs and does not yield an escaping reference. Test that borrowing s[i] rejects a nested mutation of s and that an aggregate copied from the same sequence survives growth.
- 2026-12-06T02:24:42Z [codex-sequences] done: Integrated in 5546934 on main (DESIGN §10.6.8/A69). Passed sh tests/e2e/linux-language/seq.sh, make test-compiler and make -C runtime test asan check-compilers on the pinned signed glibc profile. Installed libc remains unqualified (tk-f7efe2); no admission override.
