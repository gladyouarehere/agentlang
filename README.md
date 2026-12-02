# `agentlang`

**A statically verified, zero-GC, agent-native systems language for living software.**

`agentlang` closes the 50-year split between **live-evolvable runtimes** (Common Lisp/SBCL, Smalltalk, Erlang) and **statically verified native systems languages** (Rust, C, Zig). Instead of compiling source code into a frozen, opaque binary blob, `agentlang` compiles programs into **self-describing living cells** that an AI agent (or human) can inspect, hot-patch, schema-migrate, and safely roll back while running — at native C speed and with zero garbage collection.

---

## Core Ideas at a Glance

1. **Cells, Not Tangled Globals (*Theseus OS*):** Every stateful unit (`cell`) explicitly owns its root `state` struct and declares its capability ceiling (`caps: [clock, gpu, ...]`). Zero hidden mutable globals, zero state spill.
2. **Zero-GC Safety Without `'a` Lifetime Soup (*2nd-Class Values & Hylo*):** Single ownership + strictly non-escaping second-class borrows (`in` / `inout`) + generational `Arena<T>` / `Handle<T>`. At every `update_point`, zero live borrows exist on cell state — making live memory migration provably free of dangling pointers.
3. **Self-Describing Artifacts (Code + Live Schema IDL):** Every build emits native code paired with a canonical content-addressed **Live Schema IDL (`manifest.json`)** containing exact `type_hash`es, byte sizes, alignments, field offsets (checked with `_Static_assert`), function hashes, and capabilities.
4. **First-Class Typed State Migration (`migrate`) & Auto-Rollback (`invariant`):** Changing a live struct layout requires a compiler-checked `migrate Old#hash -> New` function anchored to the exact running `type_hash`. Runtime `invariant` predicates plus a signal/deadline watchdog automatically roll back both code and state snapshot if a patch violates invariants, crashes, or hangs.

---

## What It Looks Like

Initial running cell (`counter.al`):

```text
struct CounterState {
    count: i64,
    step_size: i64,
}

cell counter {
    state: CounterState,
    caps: [clock],
    invariant: state.step_size > 0,
}

fn counter.init() -> CounterState {
    return CounterState { count: 0, step_size: 1 };
}

fn counter.step(inout s: CounterState, dt: f64) -> void {
    s.count = s.count + s.step_size;
}
```

Live schema-evolving patch (`patch_v2.al`) applied **without restarting or losing live state**:

```text
patch counter {
    struct CounterState {
        count: i64,
        step_size: i64,
        multiplier: i64,
    }

    invariant: state.step_size > 0;
    invariant: state.multiplier >= 1;

    migrate CounterState#9f3a8c12 -> CounterState (old) {
        return CounterState {
            count: old.count,
            step_size: old.step_size,
            multiplier: 2,
        };
    }

    fn counter.step(inout s: CounterState, dt: f64) -> void {
        s.count = s.count + (s.step_size * s.multiplier);
    }
}
```

```bash
agentlang run examples/counter/counter.al
agentlang inspect counter --json
agentlang state counter --json
agentlang patch counter examples/counter/patch_v2.al --json
agentlang rollback counter --json
```

---

## Architecture & Implementation Stack (v0.1)

- **Compiler, Verifier & CLI (`compiler/`):** **Rust** workspace (`al-syntax`, `al-ir`, `al-check`, `al-codegen-c`, `al-cli`) — exhaustive static checks, structured JSON diagnostics, and clean upgrade path to native **Cranelift** codegen in v0.3.
- **Target Runtime (`runtime/`):** **Pure C17** (zero external dependencies) — portable across x86_64/ARM64/RISC-V, seamless C-FFI (SDL3, Vulkan, Wayland), quiescent `update_point` swapping, signal/watchdog probation, and atomic rollback ring.

---

## Repository Guide

- **[DESIGN.md](DESIGN.md)** — **Authoritative Architecture & Language Canon.** Read this first; every feature and ticket is evaluated against the principles and rubric defined here.
- **[AGENTS.md](AGENTS.md)** — Instructions, hard invariants, and `agenticket` workflow for AI coding agents building `agentlang`.
- **[research/](research/README.md)** — Local PDF copies of the 8 foundational CS papers (Theseus, Kitsune, 2nd-Class Values, Mutable Value Semantics, Typed Assembly Language, Foundational PCC, Proof-Carrying Code, Region-Based Memory Management) with an explicit adoption/rejection map.
- **[.tickets/](.tickets/)** — Ordered, phase-structured backlog (`[P0]` → `[P1]` → `[P2]` → `[P3]` → `[P4]`) to build the complete v0.1 prototype step by step via `agenticket`.

---

## Prototype v0.1 Roadmap (via `agenticket`)

Inspect available tickets:

```bash
agenticket stats --json
agenticket list --available --json
```

- **`[P0]` Foundation:** Rust workspace + portable C17 runtime scaffold, `Makefile`, shared ABI header (`tk-c9575b`).
- **`[P1]` Frontend & Low-Level Runtime (parallel):** Lexer/parser/formatter (`tk-8db467`), C17 generational `Arena` + signal/watchdog guard (`tk-2c263f`).
- **`[P2]` Canonical IR & Live Host (parallel):** Content-addressed IR, layout engine & Live Schema IDL (`tk-032412`), C17 live host supervisor + atomic swap + rollback ring + Unix-socket RPC (`tk-9d3982`).
- **`[P3]` Verification & Codegen:** Type + 2nd-class borrow + capability verifier (`tk-ef54da`), live-patch & `migrate` verifier (`tk-2192cf`), deterministic C17 codegen + `_Static_assert` layout proofs + `.albundle` builder (`tk-b077e4`).
- **`[P4]` CLI, E2E Proof & Living Demos:** Unified `agentlang` CLI with `--json` on every path (`tk-be4cdb`), real-process E2E verification suite + runnable living demos + agent `SKILL.md` (`tk-a42307`).
