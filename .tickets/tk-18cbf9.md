---
id: tk-18cbf9
type: task
status: done
priority: high
title: Store, build and search UTF-8 strings
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-06T05:02:55Z
created_by: release-planning
tags: linux-1.0, text
depends_on: tk-6c8180
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
compiler/crates/{al-syntax,al-ir,al-check,al-codegen-c}/ and tests/conformance/, runtime/{src,include,platform,tests}/. Own the text cases and tests/e2e/linux-language/text.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Join non-ASCII text at runtime, search it and print it. Specify code point versus byte operations, empty strings, embedded zero, invalid UTF-8 at input, canonical hashes and rollback of edits to stored text.

## Verification
Provide and run sh tests/e2e/linux-language/text.sh from the repository root. Run make test-compiler. Run make -C runtime test asan check-compilers.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
- 2026-12-06T05:02:55Z [omp-text-gates] done: Implemented and integrated on origin/main (30cc0f170d62c259b46c71b9556c8fa2588f35bd, f58c98ff3472ad52f8595e62aaac959d0468c2ff, 151279e7109ac446aef094ed8f4a269b2f734704, 401bf2200395d2d2d31fdf014790699748f3a73c). Passed sh tests/e2e/linux-language/text.sh, make test-compiler, and make -C runtime test asan check-compilers; also passed string-seq.sh and all 12 String run/patch conformance fixtures.
