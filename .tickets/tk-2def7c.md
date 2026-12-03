---
id: tk-2def7c
type: idea
status: done
priority: medium
title: Specify and check the ownership and quiescence theorem for a small language core
created_at: 2026-12-03T16:17:54Z
updated_at: 2026-12-03T20:41:10Z
created_by: codex
tags: research, verification
---

## Goal
Use the second-class-values and MVS papers in research/ to state exactly which theorem transfers to agentlang. Model nested call arguments, moves, exclusivity, arena growth, synchronous traps and empty-stack updates. This is a research track alongside v0.1.

## Dependencies
- None for the design decision.

## Owned Files
A small reference semantics under research/ and a summary of assumptions in research/README.md. Coordinate language changes via DESIGN.md §11.

## Acceptance Criteria
- Give progress (value/step/trap), preservation of unique ownership and absence of live borrows at update points with explicit trusted premises. Label proof, bounded model checking and tested examples separately.
- Exhibit derivations or counterexamples for move overlapping a pending borrow, disjoint owned fields, and a trap between mutations. Export representative cases for tk-1f0411. Identify separately what native lowering must preserve.

## Log
- 2026-12-03T16:17:54Z [codex] created
- 2026-12-03T20:36:54Z [codex] claimed (ttl=45m, pid=948383)
- 2026-12-03T20:41:10Z [codex] done: Implemented in bea78a719d. Ownership/quiescence proof and corpus witnesses in research/ownership-core.md; python3 research/ownership_core.py passed examples and 20,449 bounded cases. No native refinement claim.
