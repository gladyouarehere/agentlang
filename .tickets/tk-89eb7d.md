---
id: tk-89eb7d
type: idea
status: open
priority: medium
title: Compare binary I/O and text processing across languages on a shared corpus
created_at: 2026-12-06T10:21:53Z
updated_at: 2026-12-06T10:21:53Z
created_by: release-review
tags: benchmark, linux, io
depends_on:
---

Extend the warm CPU-kernel comparison in bench/cross-language/ with the same byte-stream word counter and bounded request-header parser in agentlang, C++, Rust, Go and Python. Add a JavaScript or JVM result if the harness can publish separate cold and warm timings. Generate small and large inputs from a recorded seed, including empty lines, non-ASCII text and a rejected over-limit header. Compare every result with an independent oracle and publish input hashes.

Measure an already-built end-to-end CLI and a warm in-process parser separately. Report wall time, throughput, peak RSS in KiB and raw samples on a pinned CPU with the power profile, compiler settings and dataset sizes. Repeat with at least two input sizes. Describe buffering, process startup and framing differences. This is an unversioned measurement idea.

## Log
- 2026-12-06T10:21:53Z [release-review] created
