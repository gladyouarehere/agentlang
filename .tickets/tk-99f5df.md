---
id: tk-99f5df
type: task
status: done
priority: medium
title: Build a reusable local package and distribute an application
created_at: 2026-12-05T17:31:12Z
updated_at: 2026-12-06T02:29:07Z
created_by: release-planning
tags: linux-1.0, package
depends_on: tk-68832a, tk-e51804
---

DESIGN.md §10.6 and A59 define the Linux 1.0 target.

## Owned Files
compiler/crates/al-cli/, Makefile and Linux packaging files. Own the package cases and tests/e2e/linux-language/package.sh. Shared DESIGN.md touch for exact feature semantics and registered diagnostics where needed.

## Acceptance
Build two applications against one versioned local dependency. Rebuild offline from the recorded inputs, diagnose incompatible versions, and execute the packaged application on a second clean Linux prefix without a source checkout.

## Verification
Provide and run sh tests/e2e/linux-language/package.sh from the repository root. Run make test-compiler.

## Log
- 2026-12-05T17:31:12Z [release-planning] created
- 2026-12-05T17:32:58Z [agent] updated
- 2026-12-06T01:55:34Z [omp-pkg] claimed (ttl=45m)
- 2026-12-06T02:18:21Z [omp-pkg] note: Using a local v3 manifest with explicit major.minor.patch requirements. The package will ship the checked bundle and recorded source inputs; no registry, network resolution or new runtime ABI.
- 2026-12-06T02:20:33Z [omp-pkg] heartbeat (ttl=45m)
- 2026-12-06T02:29:07Z [omp-pkg] done: Integrated in 6f780aae20 on main. make test-compiler and sh tests/e2e/linux-language/package.sh passed on the pinned glibc profile: two applications share one versioned dependency, incompatible and damaged inputs refused, offline IR/bundle hashes reproduced and both applications executed from the recipient prefix.
