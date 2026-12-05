---
id: tk-df4f0f
type: task
status: open
priority: medium
title: Provide verified structured metaprogramming
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T17:32:58Z
created_by: release-planning
tags: linux-1.0, meta
depends_on: tk-29800d, tk-68832a
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
compiler/crates/{al-syntax,al-ir,al-check,al-codegen-c}/ and tests/conformance/. Own the meta cases and tests/e2e/linux-language/meta.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Port a Lisp macro that evaluates its argument once and generates reusable declarations. Specify expansion order, hygiene, source spans, deterministic hashing and resource limits. Generated programs pass ordinary checking and live-patch rules.

## Verification
Provide and run sh tests/e2e/linux-language/meta.sh from the repository root. Run make test-compiler.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
