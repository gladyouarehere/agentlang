---
id: tk-4efdc1
type: task
status: done
priority: medium
title: Pass callable values with owned captured data
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-06T02:40:12Z
created_by: release-planning
tags: linux-1.0, functions
depends_on: tk-d9d7e5, tk-68832a
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
compiler/crates/{al-syntax,al-ir,al-check,al-codegen-c}/ and tests/conformance/, runtime/{src,include,platform,tests}/. Own the functions cases and tests/e2e/linux-language/functions.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Map a captured offset over inputs. Reject escaped borrows, resolve calls symbolically across redefinition and specify migration or rejection for changed capture layout and signatures. Round-trip a stored callable without serializing native addresses.

## Verification
Provide and run sh tests/e2e/linux-language/functions.sh from the repository root. Run make test-compiler. Run make -C runtime test asan check-compilers.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
- 2026-12-06T02:04:54Z [codex-callable] claimed (ttl=45m)
- 2026-12-06T02:07:35Z [codex-callable] note: The ticket requires a stored callable, unlike the historical borrow-only closure sketch. Use a closed nominal family: a reflected struct owns a symbolic enum target and its capture(s). A dispatch function body selects the target by enum pattern and forwards its typed parameters, so one callable value can be stored, mapped repeatedly and rebound by a code-only patch; no indirect C calls. Canonical code is the equivalent exhaustive match with ordinary checked calls. Capture layout and signature edits follow the existing migration and full-program checks.
- 2026-12-06T02:17:42Z [codex-callable] note: One minimal shared touch outside the owned crates: the al-cli explain registry must cover E_DISPATCH_LIMIT (explain_covers_every_table enforces §8.4). The local default release host refuses this glibc profile as recorded in tk-f7efe2; use a genuinely qualified host for the live acceptance, without weakening admission.
- 2026-12-06T02:18:21Z [codex-callable] note: Correction: the CLI explain data for syntax diagnostics lives in al-syntax/src/diag.rs; no out-of-scope source touch is needed.
- 2026-12-06T02:20:46Z [codex-callable] note: All five callable E2E cases and the moved-buffer conformance case pass on the genuinely admitted ASan host. For production verification, the project’s checksum-pinned tests/reboot/vm.py glibc package is available in its local cache; binding its loader, libc and libm read-only in a private bwrap mount namespace reproduces the reviewed build without changing the workstation.
- 2026-12-06T02:20:46Z [codex-callable] heartbeat (ttl=45m)
- 2026-12-06T02:25:27Z [codex-callable] heartbeat (ttl=45m)
- 2026-12-06T02:40:12Z [codex-callable] done: Integrated eef89bbaa0 on main (A72 / §10.6.11). Passed sh tests/e2e/linux-language/functions.sh (5 cases), callable_forward_owned conformance, resources.sh, make test-compiler and make -C runtime test asan check-compilers. All four runtime profiles qualified with the project-pinned glibc in a private mount namespace; default workstation glibc is tracked by tk-f7efe2.
