---
id: tk-df4f0f
type: task
status: open
priority: medium
title: Generate checked command registrations from one definition
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-05T18:11:18Z
created_by: release-planning
tags: linux-1.0, meta
depends_on: tk-68832a
---

DESIGN.md §10.6 and A60 define the Linux 1.0 target.

## Owned Files
compiler/crates/{al-syntax,al-ir,al-check,al-codegen-c}/ and tests/conformance/. Own the meta cases and tests/e2e/linux-language/meta.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Declare a command once in a small CLI and derive its registration from that declaration. Add a second command and demonstrate that it can be invoked without editing a parallel registration list. Build and live-edit the result using ordinary agentlang tools. The generated declarations must pass the usual type, effect and patch checks. Show a source-located error for an invalid declaration and reproduce the same program hash from the same inputs. Choose the simplest verified implementation that supports this authoring workflow. General execution of project code during compilation is a separate, optional idea (tk-3cd2e8).

## Verification
Provide and run sh tests/e2e/linux-language/meta.sh from the repository root. Run make test-compiler.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
- 2026-12-05T17:40:25Z [agent] updated
- 2026-12-05T18:11:18Z [agent] updated
