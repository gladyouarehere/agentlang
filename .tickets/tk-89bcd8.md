---
id: tk-89bcd8
type: task
status: cancelled
priority: medium
title: Close the Common Lisp application capability matrix
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T17:40:25Z
created_by: release-planning
tags: parity
depends_on: tk-ae7737, tk-29800d, tk-fe7c79, tk-daf635, tk-df4f0f, tk-037869, tk-e643da, tk-469599, tk-ffbe81, tk-556bd6, tk-99f5df
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
bench/, examples/. Own the parity cases and tests/e2e/linux-language/parity.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Run each paired program on the same fixtures, compare observable behavior and include a new independent application port. Record and fix or file blocking tickets for every missing capability, including new counterexamples. Keep this gate open until all demonstrated gaps have working counterparts.

## Verification
Provide and run sh tests/e2e/linux-language/parity.sh from the repository root.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
- 2026-12-05T17:40:25Z [release-planning] cancel: Withdrawn under A60. Linux 1.0 is qualified by writing and live-editing applications. This comparison-derived assignment is retired.
- 2026-12-05T17:40:25Z [agent] updated
