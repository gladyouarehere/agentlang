---
id: tk-0ced9d
type: bug
status: done
priority: medium
title: Make the full benchmark validator reject missing measurements
created_at: 2026-12-04T06:57:56Z
updated_at: 2026-12-04T12:29:17Z
created_by: codex
tags: v0.1-audit, verification-tooling, non-blocking
depends_on:
---

## Requirement
tk-fe5ae0 detailed requirement 7 and acceptance require all workload rows and units; bench/README.md:22–25,63–74 promises missing rows/units fail, including full 100 MiB pause cases and both eval round trips.

## Evidence at f4a3ccd
bench/report.py:99–110 hard-codes just 1KiB/1MiB for pause even in full mode and requires only cli_roundtrip_ms for eval. At this commit, removing all five 100MiB pause rows from bench/reference-run.json in memory still passed validate(doc,"full"); separately removing host_roundtrip_ms also passed. Current producers do emit these rows: this is a validator bug, not a latency regression.

## Impact and priority
MEDIUM (non-blocking): A broken benchmark can be reported green while its largest pause or its host-only eval result is entirely absent. No deployed cell behavior changes.

## Acceptance Criteria
- Validate all five pause cases for every size of the selected mode. Require host and CLI eval median/p95 and the documented current guard measurement fields (do not misrepresent legacy saved documents as current).
- Validate a complete quick/full result; independently remove one large-state pause row, one required timing/unit, and verify failure names the missing measurement. Over-budget but complete output still passes.

## Owned Files
bench/report.py, bench/README.md and focused benchmark report validation tests under bench/.

## Dependencies
None pending.

## Related history
tk-fe5ae0 and tk-8c305e (closed).

## Log
- 2026-12-04T06:57:56Z [codex] created
- 2026-12-04T07:11:55Z [codex] updated
- 2026-12-04T07:18:44Z [codex] note: Additional f4a3ccd audit evidence: The checked-in old bench/reference-run.json also has guard rows without wall_ns_per_call (inspect their keys). bench/report.py:72–82 does not require the documented wall time. Apply the same current-producer schema validation to guard timing, distinguishing legacy display compatibility if retained.
- 2026-12-04T12:26:48Z [codex-1110206] claimed (ttl=30m, pid=1110206)
- 2026-12-04T12:28:33Z [codex-1110206] note: Validated all five pause cases at every mode size, both eval median/p95 pairs, and both current guard timing profiles. Historical reference-run.json remains unchanged and is documented as historical. Four focused unittest cases and CLI checks for full/quick tables, over-budget data, legacy input and mode mismatch passed. No workload timings remeasured.
- 2026-12-04T12:29:17Z [codex-1110206] done: Implemented and pushed in d4e36ea786 (agent/tk-0ced9d-1110206); focused report tests and CLI checks pass.
