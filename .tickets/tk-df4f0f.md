---
id: tk-df4f0f
type: task
status: done
priority: medium
title: Generate checked command registrations from one definition
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-06T02:15:42Z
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
- 2026-12-06T02:03:29Z [codex-registry] claimed (ttl=45m)
- 2026-12-06T02:07:22Z [codex-registry] note: §10.6 leaves the registration form open. Use opt-in commands:true in a named v2 library: each public zero-argument function returning u8 is one command, private helpers are not commands. Compose a public dispatch(in Bytes) -> Option<u8> with the union of handler caps. Exact ASCII identifier bytes, None on an unknown command. The generated ordinary function is packed, verified and patched normally; no compile-time project code or new IR/ABI. Minimal shared touch: al-cli/src/project_input.rs to decode the optional manifest flag.
- 2026-12-06T02:15:42Z [codex-registry] done: Integrated on main in 434e170f8e. make test-compiler and sh tests/e2e/linux-language/meta.sh pass on the project-pinned glibc profile. meta.sh also passes on the qualified ASan/UBSan host with the installed glibc. Default release-host qualification on that libc remains tk-f7efe2.
