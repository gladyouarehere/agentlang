# `agentlang`

**A statically verified, zero-GC, agent-native systems language for living software.**

`agentlang` closes the 50-year split between **live-evolvable runtimes** (Common Lisp/SBCL, Smalltalk, Erlang) and **statically verified native systems languages** (Rust, C, Zig). Instead of compiling source code into a frozen, opaque binary, `agentlang` compiles programs into **self-describing living cells**: an AI agent (or a human) can connect to the running process, read its source, evaluate expressions against its state, patch its code, migrate its data layout, and roll back — with no garbage collector, and with every change verified before it runs.

The long-term goal is an **agentic operating system**: one in which the compositor, the desktop, system services, and eventually kernel subsystems are living cells, so that "change my system so that …" is a verified live patch rather than a script that edits configuration files and restarts things.

> **Status:** The v0.1 user-space prototype supports live inspection, verified patches, migration, rollback, and store-backed restart on supported hosts. The control client is trusted; this is not yet a sandbox for untrusted agents.

---

## Core Ideas at a Glance

1. **Cells with no state spill (*Theseus OS*).** Every `cell` owns its entire persistent state in one root `state` type and declares its capability ceiling (`caps: [clock, log]`). No hidden globals, no pointers or code addresses in state — so state can always be cloned, serialized, migrated, and checkpointed.
2. **Zero-GC safety without lifetime annotations (*second-class values*, *Hylo*).** Single ownership, borrows (`in` / `inout`) that exist only for the duration of a call, and generational `Arena<T>` / `Handle<T>` for graphs. Code is swapped only between entry invocations, when no cell code is on the stack, so no borrow and no old stack frame can survive a patch.
3. **No undefined behavior.** Every operation yields a value or a **trap** — overflow, division by zero, out-of-bounds, stale handle. A trap is contained: during a patch's probation it rolls the patch back; in steady state it **parks** the cell with its state intact, like landing in the Lisp debugger.
4. **The process is its own source of truth.** A running cell carries its canonical IR, its source (comments included), and a **Live Schema IDL** with content hashes, sizes, and offsets of every type. `agentlang source <cell>` returns the code that is actually running.
5. **Typed live evaluation.** `eval` runs a type-checked, pure expression against live state; `exec` runs a verified one-shot transaction that is undone if it traps or breaks an invariant.
6. **Typed, non-destructive state migration.** Changing a live type requires a `migrate` that is checked against the exact running `type_hash`. It reads the old state and builds the new one; the untouched old state is the rollback snapshot. Unchanged fields are derived (`..old`), including the elements of arenas, with handles preserved.
7. **Patches cannot be lost or misapplied.** Each patch names the `base` hash of the program it was written against; a stale patch is rejected instead of overwriting someone else's change. With a store configured, the host journals committed generations and can restore checkpointed state on restart.
8. **No ambient authority.** A cell reaches native code only through capabilities resolved by the host. A patch cannot bind arbitrary C symbols or widen its capabilities without an explicit grant.

---

## Quickstart

Build the `build-compiler` Make target from a supported checkout. Run these blocks in order in the same shell from the repository root; the JSON extraction uses Python 3. The exercise uses a temporary store and a private socket directory so the name `counter` refers only to this demo.

Start the [example counter](examples/counter/) paused at 41. While paused, only explicit ticks (or patch probation) run `step`.

<!-- guide: launch -->
```sh
al=${AGENTLANG:-./compiler/target/debug/agentlang}
work=$(mktemp -d)
export AGENTLANG_RUNTIME_DIR="$work/rt"
mkdir -m 700 "$AGENTLANG_RUNTIME_DIR"

field() {
    python3 -c 'import json, sys; print(json.load(sys.stdin)["result"][sys.argv[1]])' "$1"
}

started=$("$al" run examples/counter/counter.al --paused --detach --store "$work/store" --json)
printf '%s\n' "$started"
```

`eval` reads state without changing it; `exec` makes a verified, invariant-checked state edit. Capture the canonical source and its base hash in **one** response. Edit the tick increment, preview the derived patch, and commit. With zero probation ticks, the only step is the one requested by `tick`.

<!-- guide: apply -->
```sh
query=$("$al" eval counter 'state.count * 2' --json)
printf '%s\n' "$query"                 # value: 82
"$al" exec counter 'state.step_size = 3;' --json
"$al" source counter --json > "$work/base.json"
base=$(field ir_hash < "$work/base.json")
field text < "$work/base.json" | sed 's/s\.count + s\.step_size/s.count + 2 * s.step_size/' > "$work/edited.al"
"$al" apply counter "$work/edited.al" --base "$base" --dry-run --json
"$al" apply counter "$work/edited.al" --base "$base" --probation-ticks 0 --json
"$al" tick counter 1 --json
"$al" state counter --path count --json # value: 47
```

Default rollback mode restores earlier **code**, keeping `count` at 47 and `step_size` at 3. The original step adds 3 again, not 6.

<!-- guide: code-rollback -->
```sh
"$al" rollback counter --probation-ticks 0 --json
"$al" tick counter 1 --json
"$al" state counter --path count --json # value: 50
```

For a schema change, take the base program hash and the old layout hash from the same inspection. The patch template's `..old` keeps the existing fields; the migration adds `multiplier`.

<!-- guide: migrate -->
```sh
"$al" inspect counter --brief --json > "$work/live.json"
base=$(field ir_hash < "$work/live.json")
old=$(field state_type_hash < "$work/live.json")
sed -e "s/{{ir_hash}}/$base/g" -e "s/{{type_hash:CounterState}}/$old/g" \
    examples/counter/patch_v2_migrate.al > "$work/migrate.al"
"$al" verify counter "$work/migrate.al" --json
"$al" patch counter "$work/migrate.al" --probation-ticks 0 --json
"$al" tick counter 1 --json
"$al" state counter --json             # count: 56, step_size: 3, multiplier: 2
```

Code-mode rollback now refuses with `E_ROLLBACK_NEEDS_MIGRATION` because the earlier code expects a different layout. Snapshot mode explicitly discards newer state: with no probation steps it restores `count` to 50 and reports one discarded tick. Use a forward migration instead if you need to keep changes made under the new schema.

<!-- guide: snapshot-rollback -->
```sh
rc=0
"$al" rollback counter --json > "$work/refused.json" || rc=$?
test "$rc" -eq 4
cat "$work/refused.json"
snapshot=$("$al" rollback counter --mode snapshot --probation-ticks 0 --json)
printf '%s\n' "$snapshot"
"$al" state counter --path count --json # value: 50
```

Checkpoint, stop, and restart by cell name from the store, not from a source file. `--restore` keeps checkpointed state; without it the stored code runs its initializer again.

<!-- guide: restart -->
```sh
"$al" checkpoint counter --json
stopped=$("$al" stop counter --json)
printf '%s\n' "$stopped"
restored=$("$al" run counter --store "$work/store" --restore --paused --detach --json)
printf '%s\n' "$restored"
"$al" state counter --path count --json # value: 50
```

When finished (or leaving the exercise early), stop the demo and remove its temporary files. See the [agent skill](skill/agentlang/SKILL.md) for the live editing and parked-fault workflow.

<!-- guide: cleanup -->
```sh
stopped=$("$al" stop counter --json)
printf '%s\n' "$stopped"
test "$(printf '%s\n' "$stopped" | field stopped)" = True &&
    rm -rf "$work" &&
    unset AGENTLANG_RUNTIME_DIR
```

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
