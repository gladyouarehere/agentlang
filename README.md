# `agentlang`

**A statically verified, zero-GC, agent-native systems language for living software.**

`agentlang` closes the 50-year split between **live-evolvable runtimes** (Common Lisp/SBCL, Smalltalk, Erlang) and **statically verified native systems languages** (Rust, C, Zig). Instead of compiling source code into a frozen, opaque binary, `agentlang` compiles programs into **self-describing living cells**: an AI agent (or a human) can connect to the running process, read its source, evaluate expressions against its state, patch its code, migrate its data layout, and roll back — with no garbage collector, and with every change verified before it runs.

The long-term goal is an **agentic operating system**: one in which the compositor, the desktop, system services, and eventually kernel subsystems are living cells, so that "change my system so that …" is a verified live patch rather than a script that edits configuration files and restarts things.

> **Status:** The build scaffold is in place. Run `make` to build the Rust CLI and C17 runtime archive, `make test` for the workspace and ABI tests, and `make asan` for the sanitizer build. The CLI currently returns `E_USAGE`; it cannot compile or run the examples below yet.

---

## Core Ideas at a Glance

1. **Cells with no state spill (*Theseus OS*).** Every `cell` owns its entire persistent state in one root `state` type and declares its capability ceiling (`caps: [clock, log]`). No hidden globals, no pointers or code addresses in state — so state can always be cloned, serialized, migrated, and checkpointed.
2. **Zero-GC safety without lifetime annotations (*second-class values*, *Hylo*).** Single ownership, borrows (`in` / `inout`) that exist only for the duration of a call, and generational `Arena<T>` / `Handle<T>` for graphs. Code is swapped only between entry invocations, when no cell code is on the stack, so no borrow and no old stack frame can survive a patch.
3. **No undefined behavior.** Every operation yields a value or a **trap** — overflow, division by zero, out-of-bounds, stale handle. A trap is contained: during a patch's probation it rolls the patch back; in steady state it **parks** the cell with its state intact, like landing in the Lisp debugger.
4. **The process is its own source of truth.** A running cell carries its canonical IR, its source (comments included), and a **Live Schema IDL** with content hashes, sizes, and offsets of every type. `agentlang source <cell>` returns the code that is actually running.
5. **Typed live evaluation.** `eval` runs a type-checked, pure expression against live state; `exec` runs a verified one-shot transaction that is undone if it traps or breaks an invariant.
6. **Typed, non-destructive state migration.** Changing a live type requires a `migrate` that is checked against the exact running `type_hash`. It reads the old state and builds the new one; the untouched old state is the rollback snapshot. Unchanged fields are derived (`..old`), including the elements of arenas, with handles preserved.
7. **Patches cannot be lost or misapplied.** Each patch names the `base` hash of the program it was written against; a stale patch is rejected instead of overwriting someone else's change. With a store configured, the host journals committed generations. A restart can restore a checkpoint. Recovery across repeated repairs and snapshot rollbacks is an open design item below.
8. **No ambient authority.** A cell reaches native code only through capabilities resolved by the host. A patch cannot bind arbitrary C symbols or widen its capabilities without an explicit grant.

---

## What It Looks Like

Initial running cell (`counter.al`):

```text
/// Persistent state of the counter cell.
struct CounterState {
    count: i64,
    step_size: i64,
}

cell counter {
    state: CounterState;
    caps: [];
    invariant: state.step_size > 0;
}

fn counter.init() -> CounterState {
    return CounterState { count: 0, step_size: 1 };
}

fn counter.step(inout s: CounterState, dt: f64) -> void {
    s.count = s.count + s.step_size;
}
```

A schema-evolving patch (`patch_v2.al`), applied **without restarting or losing state**:

```text
patch counter base #90e3ecb2 {
    struct CounterState {
        count: i64,
        step_size: i64,
        multiplier: i64,
    }

    invariant: state.step_size > 0;
    invariant: state.multiplier >= 1;

    migrate CounterState#4151c2fb -> CounterState (old) {
        return CounterState { multiplier: 2, ..old };
    }

    fn counter.init() -> CounterState {
        return CounterState { count: 0, step_size: 1, multiplier: 2 };
    }

    fn counter.step(inout s: CounterState, dt: f64) -> void {
        s.count = s.count + s.step_size * s.multiplier;
    }
}
```

The agent's loop:

```bash
agentlang run examples/counter/counter.al --detach
agentlang inspect counter --json            # status, generation, hashes, last fault
agentlang source counter                    # the code that is actually running
agentlang eval counter 'state.count * 2'    # typed query against live state
agentlang verify counter patch_v2.al --json # dry run against the live program
agentlang patch counter patch_v2.al --json  # verify, build, migrate, probation, commit
agentlang pause counter && agentlang tick counter 1   # single-step the live process
agentlang state counter --path count --json
agentlang rollback counter --mode snapshot  # generation 1 again: its code and its state
                                            # (the default code mode keeps the current state and
                                            #  applies when the state type did not change)
```

To edit the full source instead of writing a patch by hand, capture the text and its base hash together:

```bash
agentlang source counter --json > base.json
jq -r '.result.text' base.json > edited.al
# Edit edited.al, then review the derived patch without changing the process:
agentlang apply counter edited.al --base "$(jq -r '.result.ir_hash' base.json)" --dry-run --emit-patch review.al
agentlang patch counter review.al
```

Every command prints one JSON object with `--json`; every diagnostic has a stable code, an exact span, and a machine-applicable fix where one exists (`agentlang explain <CODE>`).

---

## Architecture & Implementation Stack (v0.1)

- **Compiler, verifier & CLI (`compiler/`):** Rust workspace (`al-syntax`, `al-ir`, `al-check`, `al-codegen-c`, `al-cli`).
- **Runtime (`runtime/`):** pure C17, zero dependencies: allocation domains, generational arenas, the trap guard with safepoints and a deadline watchdog, a reflective state walker (JSON, paths, clone, checkpoints), the swap state machine with probation and parking, a Unix-socket control plane, and a durable generation store.
- **Code generation:** deterministic, UB-free C17 compiled by the system `cc` into a content-addressed Cell Bundle; every layout is proven with `_Static_assert`. A native backend (Cranelift) replaces the C compiler in v0.3.

---

## Repository Guide

- **[DESIGN.md](DESIGN.md)** — the authoritative architecture and language canon. Read this first. Section 11 lists what revision 2 changed and why.
- **[AGENTS.md](AGENTS.md)** — hard invariants and the `agenticket` workflow for agents building `agentlang`.
- **[research/](research/README.md)** — local copies of the foundational papers, with an adoption/rejection map.
- **[.tickets/](.tickets/)** — the backlog, managed with `agenticket`.

---

## Prototype v0.1 Roadmap (via `agenticket`)

```bash
agenticket stats --json
agenticket list --available --json
```

Three design decisions affect the v0.1 implementation sequence. The stack contract precedes the P0 ABI. Durable transition identity feeds the host commit interface. Checkpoint encoding feeds the store. Each ticket contains a concrete failure case and acceptance criteria. [Native stack bounds](.tickets/tk-db5d5d.md) · [Durable transitions](.tickets/tk-246e7e.md) · [Checkpoint format](.tickets/tk-2f79e7.md)

The prototype accepts native bundles from a trusted local client. The supervisor milestone moves verification to the operator’s side of that boundary. The first desktop demonstration should keep a window open across a successful layout migration and recover from a failed update with input still working. [Trust model](DESIGN.md#85-trust-model-platform-manifest--capability-grants) · [Desktop provider ticket](.tickets/tk-955a52.md)

Tickets within a phase can be built in parallel when their prerequisites are complete. Each ticket's `## Dependencies` section is authoritative.

| Phase | Ticket | Scope |
|---|---|---|
| **P0** | `tk-c9575b` | Workspace, build system, the complete ABI header, shared diagnostic type |
| **P1** | `tk-8db467` | `al-syntax`: lexer, parser, AST with comments, canonical formatter |
| | `tk-2c263f` | Runtime: allocation domains and generational arena |
| | `tk-5deedf` | Runtime: trap guard, safepoints, deadline watchdog, signal backstop |
| | `tk-6e139b` | Runtime: base platform providers, import resolver, platform manifest |
| | `tk-1f0411` | Conformance corpus — the executable language specification |
| **P2** | `tk-032412` | `al-ir`: typed IR, canonical hashing, layouts, manifest, source rendering |
| | `tk-22f831` | Runtime: JSON and the reflective state walker |
| **P3** | `tk-ef54da` | `al-check`: types, ownership, borrows, capabilities, platform check |
| | `tk-9d3982` | Runtime: host core — swap state machine, parking, history, rollback |
| **P4** | `tk-2192cf` | Patch verifier: merge, base anchor, grants, migration planning |
| | `tk-b077e4` | Code generator core: UB-free C17, layout proofs, reflection tables, bundles |
| | `tk-8274c3` | Runtime: NDJSON socket server and the `agentlang-host` binary |
| **P5** | `tk-c935fa` | Migration lowering and patch bundles |
| **P6** | `tk-be4cdb` | The `agentlang` CLI and the E2E test runner |
| **P7** | `tk-3398c4` | Typed live REPL: `eval`, `exec`, `call` |
| | `tk-9abf8f` | Durable generation store, checkpoints, lineage replay |
| | `tk-f05768` | `agentlang apply`: derive the patch from an edited full source |
| **P8** | `tk-a42307` | End-to-end proofs, living demos, agent skill |
| | `tk-fe5ae0` | Benchmarks: steady-state overhead, patch latency, snapshot cost |

Beyond the prototype (`v0.2` idea tickets, each needing a design amendment first): the `agentlangd` supervisor (`tk-92844c`), multi-cell systems with atomic patch sets (`tk-549aab`), native providers and resource handles for real desktop software (`tk-955a52`), payload enums (`tk-ef6eae`), `Vec` / `String` / slices (`tk-8ac186`), modules, generics, and second-class closures (`tk-19b2b0`), record/replay and shadow probation (`tk-f05561`), an MCP server (`tk-60de4e`), an object cache (`tk-0355a2`), and host self-upgrade (`tk-c10e10`). `DESIGN.md` §10 describes the path from there to a native backend and a bare-metal seed.
