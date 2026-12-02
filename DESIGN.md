# `agentlang` — Architecture, Language Design & Constitution

> **Status:** Authoritative Design Canon (v0.1 Prototype & Long-Term Architecture)  
> **Role of this document:** Single Source of Truth. Every language feature, compiler pass, runtime mechanism, ABI field, and future proposal MUST be evaluated against the principles and admission rubric in this document before implementation.

---

## Table of Contents

1. [Vision & The 50-Year Split](#1-vision--the-50-year-split)
2. [Design Constitution & Feature Admission Rubric](#2-design-constitution--feature-admission-rubric)
3. [Two-Layer Program Representation (Graph IR + Bijective Surface)](#3-two-layer-program-representation-graph-ir--bijective-surface)
4. [Language Specification (Prototype v0.1)](#4-language-specification-prototype-v01)
5. [Memory Model & Static Verification Rules](#5-memory-model--static-verification-rules)
6. [The Living Artifact Format (Code + Live Schema IDL)](#6-the-living-artifact-format-code--live-schema-idl)
7. [Runtime Architecture, Quiescent Swap & Automatic Rollback](#7-runtime-architecture-quiescent-swap--automatic-rollback)
8. [Agent Control Plane, Wire Protocol & Diagnostics](#8-agent-control-plane-wire-protocol--diagnostics)
9. [Implementation Stack & Repository Layout](#9-implementation-stack--repository-layout)
10. [Long-Term Roadmap (User-Space to Self-Evolving Kernel Seed)](#10-long-term-roadmap-user-space-to-self-evolving-kernel-seed)

---

## 1. Vision & The 50-Year Split

Modern computing suffers from a 50-year-old split inherited from C and Unix:

1. **Source code** contains rich semantics: types, invariants, ownership, capabilities, data layouts, and intent.
2. **The compiler discards ~95% of those semantics** and outputs a flat, opaque byte blob (an ELF binary).
3. **The operating system executes the blob as an opaque black box** of virtual memory pages.

Because of this split, software engineers and AI agents are forced into a false dichotomy:

- **Dynamic live environments (Common Lisp / SBCL, Smalltalk, Erlang):**
  - *Strength:* Surgical runtime evolution — you can inspect and patch a running spacecraft (Deep Space 1), server, or desktop app without restarting.
  - *Weakness:* Dynamic typing hides bugs until runtime; garbage collection pauses hurt real-time graphics, games, compositors, and kernels; weak static optimization without brittle hints; opaque heap image dumps (`save-lisp-and-die`) make reproducibility and static guarantees fragile.
- **Static compiled systems languages (C, Rust, Zig):**
  - *Strength:* Static memory and type safety, zero-cost abstractions, no GC pauses, bare-metal capability.
  - *Weakness:* Once compiled, the program is a **frozen brick**. Live evolution is reduced to fragile `dlopen` hacks where a shifted struct field, ABI drift, dangling pointer, or renamed symbol causes immediate memory corruption or segfaults.

### Why AI Agents Change the Target

Traditional languages were designed around **human cognitive bottlenecks**: plain text files, syntactic sugar, line-oriented diffs, implicit coercions, and minimal verbosity when typing by hand. Humans dislike writing explicit memory regions, capability signatures, and typed state-migration hooks.

**AI coding agents are the opposite:**
- Agents operate continuously on **living systems** — inspecting live state, diagnosing failures, synthesizing surgical patches, and evolving software iteratively.
- Agents *thrive* on **explicit, machine-checkable contracts** (strict types, explicit capabilities, canonical content hashes, exact layout schemas, structured JSON compiler errors with counterexamples).
- Humans still need visibility, which is served cleanly by **lossless rendered views / pseudocode** generated directly from the canonical typed representation.

### The Core Thesis of `agentlang`

`agentlang` unifies both worlds by redesigning **language + compiler + binary artifact + runtime** as one coherent contract:

> **A statically verified, zero-GC, native systems language whose compiled artifacts are self-describing living programs — safely inspectable, hot-patchable, schema-migratable, and automatically rollback-capable at runtime.**

The first milestone (**Prototype v0.1**) proves the entire architecture in **user-space** (capable of hosting real-time services and native desktop/GPU apps via C-FFI). Because the runtime is tiny, zero-dependency, and portable, the exact same design scales upward to multi-cell applications and downward to future bare-metal / self-evolving microkernel seeds.

---

## 2. Design Constitution & Feature Admission Rubric

### 2.1 Seven Non-Negotiable Principles

Every design choice and PR in `agentlang` MUST preserve all seven invariants:

1. **Static Safety Before Execution**
   Memory safety, ownership, second-class borrow rules, capability boundaries, and live schema compatibility are checked **statically before a single instruction of a patch runs**. Never rely on "hope the ABI matches."
2. **Zero Garbage Collection, Zero Steady-State Patch Overhead**
   No tracing or stop-the-world GC. Inside hot loops, compiled code executes straight native instructions. Live patchability costs at most **one predicted-not-taken atomic check** at explicit `update_point` boundaries (inspired by *Kitsune*, `research/02-kitsune-dsu-hayden-hicks.pdf`).
3. **No State Spill (Explicit Cell Ownership)**
   Inspired by *Theseus OS* (`research/01-theseus-osdi2020-boos.pdf`): every `cell` explicitly owns its entire persistent state in one root `state` type. Hidden mutable global variables and cross-cell raw pointer aliasing are forbidden.
4. **Second-Class Borrows Only (No Escaping References, No `'a` Lifetime Soup)**
   Inspired by *Second-Class Values* (`research/03-second-class-values-osvald-rompf-2016.pdf`) and *Mutable Value Semantics* (`research/04-mutable-value-semantics-racordon-2022.pdf`): references (`in` / `inout`) are stack-bounded and can **never** be stored in structs, arrays, heaps, or returned from functions. Persistent graphs/collections use typed `Arena<T>` + generational `Handle<T>`. Consequently, at every `update_point`, **zero borrows exist on the cell state** — making live memory migration provably free of dangling pointers.
5. **State Migration Is a First-Class Type-Checked Construct**
   Changing the layout of any live type requires an explicit `migrate OldType#hash -> NewType` function verified by the compiler against the **exact running `type_hash`**. No untyped byte-casting, no unverified layout shifts.
6. **Self-Describing Artifacts (Code + Live Schema IDL)**
   The compiler never emits an opaque binary alone. Every build and every patch emits a verified **Cell Bundle** pairing native machine code with a machine-readable **Live Schema IDL (`manifest.json`)**: exact type hashes, field byte offsets, sizes, alignments, function signatures, capabilities, and canonical IR hash.
7. **Defense in Depth: Static Proofs + Runtime Invariants + Atomic Rollback**
   Types prevent memory corruption, data races, and schema mismatches; they cannot prevent *domain logic bugs* (e.g., setting `zoom = -1.0` or entering an infinite loop). Therefore every `cell` supports declarative `invariant` predicates plus a runtime fault/deadline watchdog. Any migration fault, invariant violation, signal crash, or probation timeout triggers an **automatic atomic rollback** to the previous code generation and pre-patch state snapshot.

### 2.2 Explicit Non-Goals (Do Not Add These)

The following features fundamentally conflict with `agentlang`'s constitution and MUST be rejected:

- **Tracing/compacting Garbage Collector** (breaks deterministic real-time frame budgets and bare-metal path).
- **First-class escaping references or Rust-style `'a` lifetime parameter graphs** (destroys the empty-borrow-set guarantee at `update_point` and explodes compiler/migration complexity).
- **Text-based preprocessor macros (`#define`), header files, or implicit type coercions** (breaks 1:1 IR bijection and creates opaque failure modes for agents).
- **Untyped string `eval` or unverified `dlopen` symbol patching** (defeats static verification).
- **Hidden mutable global state** (causes *state spill* and breaks atomic cell snapshots/rollbacks).
- **Syntactic sugar that breaks canonical 1:1 round-tripping** between surface syntax and the typed AST/IR.
- **Heavy runtime dependencies** (the target runtime MUST remain tiny, zero-dependency, portable C17).

### 2.3 Feature Admission Rubric (Gate for Every Future Feature)

Before adding *any* feature to `agentlang`, evaluate it against all five questions. A single **"No"** means the feature must be redesigned or rejected:

| # | Question | Required Answer |
|---|----------|-----------------|
| 1 | **Zero-GC & Quiescence:** Can every live instance of this feature be deterministically snapshotted, migrated at an `update_point`, and freed without a tracing GC? | **Yes** |
| 2 | **Second-Class Safety:** Does this preserve non-escaping borrows (zero live pointers into cell state at `update_point`)? | **Yes** |
| 3 | **Content-Addressed Clarity:** Does this have a single canonical representation in the typed IR with a deterministic hash and explicit layout in the Live Schema IDL? | **Yes** |
| 4 | **Capability Honesty:** Are all side effects, IO, and FFI interactions explicitly visible in `caps` signatures? | **Yes** |
| 5 | **Agent Ergonomics:** Does this reduce ambiguity and produce exact, actionable structured JSON diagnostics on error rather than adding human-only syntactic cleverness? | **Yes** |

---

## 3. Two-Layer Program Representation (Graph IR + Bijective Surface)

A common misconception from Lisp is that parentheses alone equal "code as data." In untyped Lisp, S-expressions are merely an untyped concrete syntax tree — types, layouts, ownership, and effects are absent.

`agentlang` separates **canonical truth** from **human/agent text projection**:

### Layer 1: Canonical Content-Addressed Typed Program Graph (IR)

The true program is a **typed, versioned semantic graph** serialized deterministically as canonical JSON (and in future versions compact binary CBOR/capnp):

- Every top-level definition (`struct`, `enum`, `cell`, `fn`, `migrate`, `extern`) has a deterministic **Content Hash** (SHA-256 / BLAKE3; abbreviated to 8–16 hex chars in diagnostics, full 64 hex chars in manifests):
  - **`type_hash(T)`**: Hash of canonical type kind, name, field names in declaration order, field `type_hash`es, byte size, alignment, and exact field byte offsets. Any memory layout or semantic field change produces a new `type_hash`.
  - **`fn_sig_hash(f)`**: Hash of function name, parameter modes (`in` / `inout` / `move` / `val`), parameter `type_hash`es, return `type_hash`, and sorted `caps` set.
  - **`fn_body_hash(f)`**: Hash of the canonical typed IR of the function body (independent of whitespace or comments).
  - **`cell_schema_hash(c)`**: Hash of cell name, `state` `type_hash`, declared `caps`, and invariant signature hashes.
- **Why this matters:**
  - Patches are **typed graph transactions** anchored to an exact `base_state_hash`, not fragile text line-diffs.
  - Agents can query the running program like a database (types, offsets, callers, capabilities, invariants).
  - Multiple historical generations coexist cleanly by hash with zero symbol collision (inspired by *Unison*).

### Layer 2: Bijective Surface Syntax (`.al`)

To maximize accuracy and token efficiency for LLMs while preserving zero-ambiguity parsing, `agentlang` defines a **compact, strictly regular block syntax** (`.al` files):

- **1:1 Bijection:** Every `.al` program parses into an exact AST and formats back to canonical `.al` deterministically (`agentlang fmt` is idempotent).
- **No nesting-count traps:** Braced blocks avoid deeply nested Lisp `)))))))` counting errors in long functions while keeping grammar tiny and LL(1)/recursive-descent clean.
- **Lossless Views:**
  - `agentlang ir <file.al> --json` emits the canonical typed IR graph.
  - `agentlang fmt <file.al>` renders canonical `.al` from `.al` or IR.
  - `agentlang pseudocode <file.al>` (optional view) prints an annotated human summary (showing inferred layouts, ownership moves, capabilities, and hashes).

---

## 4. Language Specification (Prototype v0.1)

This section defines the exact language surface for **v0.1**. Everything outside this specification is deferred to v0.2+ (see Section 10).

### 4.1 Type System

#### Primitive Scalar Types (all `Copy`)
- `void` (unit / no value)
- `bool` (`true`, `false`)
- Signed integers: `i8`, `i16`, `i32`, `i64`
- Unsigned integers: `u8`, `u16`, `u32`, `u64`, `usize`
- Floating point: `f32`, `f64`

*Rule:* **Zero implicit numeric conversions.** Casting is always explicit: `cast<f64>(x)`.

#### Composite & Managed Types
- **`struct Name { field: Type, ... }`** — C-compatible deterministic layout (`repr(C)` alignment & padding rules, verified via emitted `_Static_assert` against the compiler's layout engine!).
  - A `struct` is `Copy` if and only if all of its fields are `Copy`. Otherwise it is `Owned` (single-owner, affine move semantics).
- **`enum Name { VariantA, VariantB, ... }`** — v0.1 supports C-like discriminated enums (`u32` tag); payload-carrying tagged unions are planned for v0.2.
- **Fixed Arrays `[T; N]`** — inline value array of compile-time constant length `N`; bounds-checked indexing (checked statically where constant, trapped cleanly at runtime otherwise).
- **`Arena<T>` (Owned, Zero-GC Slab)** — owns a dynamically growable contiguous slab of slots for `T` with per-slot 32-bit generation counters and a free list. `Arena<T>` is `Owned` (never `Copy`) and deterministically freed when its owner drops or is migrated.
- **`Handle<T>` (`Copy`, 64-bit `{ index: u32, gen: u32 }`)** — safe generational reference into an `Arena<T>`. Can be freely stored in structs, copied, and serialized! Dereferencing via `arena_get(in arena, h)` / `arena_get_mut(inout arena, h)` checks generation and yields a second-class borrow or fails safely.
- **`Option<T>`** — built-in `Some(v)` / `None` type for fallible lookups (e.g., `Handle<T>` dereference) without null pointers!

### 4.2 Parameter Passing Modes

Every function parameter explicitly declares its passing mode (no hidden copies or hidden aliasing):

| Mode | Meaning | Allowed Types | Escapes? |
|------|---------|---------------|----------|
| *(default / `val`)* | By value (copy for `Copy` types) | `Copy` types | Yes (copied) |
| `move` | Ownership transfer; invalidates caller binding | `Owned` (or `Copy`) | Yes (transferred) |
| `in` | Immutable second-class borrow (read-only view) | Any | **Never** |
| `inout` | Exclusive mutable second-class borrow | Any | **Never** |

### 4.3 Top-Level Declarations

1. **`struct` / `enum`**: Pure type definitions.
2. **`cell`**: Declares a living stateful unit:
   - `state: StateStruct` — exact root state type.
   - `caps: [cap1, cap2, ...]` — maximum capability ceiling granted to this cell.
   - `invariant: <pure bool expr>` (0 or more) — boolean predicates over `in state` checked immediately after `init`, after every `migrate`, and after probation ticks.
   - Lifecycle hooks bound to the cell: `cell.init`, `cell.step`, optional `cell.destroy`.
3. **`fn`**: Top-level or cell-namespaced function (`fn app.step(...) caps [...] -> RetType { ... }`).
   - Omitting `caps [...]` means **pure** (`caps: []`).
4. **`migrate`**: First-class typed state transformation for live upgrades:
   ```text
   migrate OldState#<hash> -> NewState (old) {
       NewState { ... }
   }
   ```
   - `migrate` MUST be pure (only `caps: []` and arena migration helpers allowed — no network/disk IO during an atomic swap).
   - `old` is an immutable view (`in OldState`) of the live pre-patch state (or `move OldState` when transferring owned `Arena`s).
5. **`extern`**: Explicit capability-gated C-FFI declaration:
   ```text
   extern "C" fn al_clock_now_ns() caps [clock] -> u64;
   ```
   - Only callable by functions that declare the matching capability!
   - `extern` parameters and return types must be C-ABI-safe (`Copy` scalars, C-layout structs, opaque handles).
6. **`patch`**: Atomic live-update transaction targeting a running cell:
   ```text
   patch <cell_name> {
       // Optional updated struct/enum definitions
       // Mandatory migrate block if state type_hash changed
       // Optional updated invariant expressions
       // Updated or newly added fn definitions
   }
   ```

### 4.4 Explicit `update_point`

A cell's driver loop (either managed by the host runner calling `cell.step` once per tick, or inside an explicit cell loop) marks quiescent boundaries with `update_point;`.
- **In v0.1 host-driven cells:** the host runtime executes an implicit `update_point` between every `cell.step(inout state, dt)` invocation — giving zero-boilerplate quiescence for tick/frame-based apps, servers, and GUI loops.
- **Inside user loops:** `update_point;` is statically verified to have **zero active borrows** on `cell.state` in scope.

### 4.5 Concrete v0.1 EBNF Grammar

```ebnf
program        := item* EOF ;
item           := struct_decl | enum_decl | cell_decl | fn_decl
                | migrate_decl | extern_decl | patch_decl ;

struct_decl    := "struct" IDENT "{" field_list? "}" ;
field_list     := field ("," field)* ","? ;
field          := IDENT ":" type ;

enum_decl      := "enum" IDENT "{" ident_list? "}" ;
ident_list     := IDENT ("," IDENT)* ","? ;

cell_decl      := "cell" IDENT "{" cell_member* "}" ;
cell_member    := "state" ":" IDENT ","?
                | "caps" ":" "[" ident_list? "]" ","?
                | "invariant" ":" expr ","? ;

fn_decl        := "fn" qname "(" param_list? ")" caps_clause? "->" type block ;
extern_decl    := "extern" STRING "fn" IDENT "(" param_list? ")" caps_clause? "->" type ";" ;
caps_clause    := "caps" "[" ident_list? "]" ;
param_list     := param ("," param)* ","? ;
param          := param_mode? IDENT ":" type ;
param_mode     := "in" | "inout" | "move" ;

migrate_decl   := "migrate" IDENT "#" HEXHASH "->" IDENT "(" IDENT ")" block ;

patch_decl     := "patch" IDENT "{" patch_item* "}" ;
patch_item     := struct_decl | enum_decl | migrate_decl | fn_decl | invariant_item ;
invariant_item := "invariant" ":" expr ";" ;

type           := IDENT
                | "[" type ";" INT "]"
                | "Arena" "<" type ">"
                | "Handle" "<" type ">"
                | "Option" "<" type ">" ;

block          := "{" stmt* expr? "}" ;
stmt           := let_stmt | assign_stmt | if_stmt | while_stmt
                | return_stmt | update_stmt | expr_stmt ;
let_stmt       := "let" "mut"? IDENT (":" type)? "=" expr ";" ;
assign_stmt    := lvalue "=" expr ";" ;
if_stmt        := "if" expr block ("else" (if_stmt | block))? ;
while_stmt     := "while" expr block ;
return_stmt    := "return" expr? ";" ;
update_stmt    := "update_point" ";" ;
expr_stmt      := expr ";" ;

lvalue         := IDENT ("." IDENT | "[" expr "]")* ;
qname          := IDENT ("." IDENT)? ;
```

### 4.6 End-to-End Worked Example

#### Initial Program (`counter.al`)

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
    return CounterState {
        count: 0,
        step_size: 1,
    };
}

fn counter.step(inout s: CounterState, dt: f64) -> void {
    s.count = s.count + s.step_size;
}
```

#### Live Patch Transaction (`patch_v2.al`)

Suppose the running `counter` process currently reports `state_type_hash = 9f3a8c12...` and `count = 420`. The agent decides to add a `multiplier: i64` field and change `step` logic — **without restarting or losing `count = 420`**:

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

When submitted via `agentlang patch counter patch_v2.al --json`:
1. Compiler queries the live process's manifest, verifies `9f3a8c12` matches the active `state_type_hash`, type-checks `migrate` and `counter.step`, verifies second-class borrows and capabilities, and checks layout consistency.
2. Compiler generates C17 + `_Static_assert` layout guards + auto-generated `al_serialize_state`, compiles `cell_v2.so`, and sends the bundle over the Unix socket.
3. Host snapshots `V1`, runs `migrate` under fault guard (`count = 420` becomes `{ count: 420, step_size: 1, multiplier: 2 }`), runs both `invariant` checks, swaps atomically, validates probation tick, and returns `{ "ok": true, "old_gen": 1, "new_gen": 2, "migrated": true }`.

---

## 5. Memory Model & Static Verification Rules

`agentlang`'s static verifier (`al-check`) enforces five orthogonal safety properties before codegen:

### 5.1 Type Safety
- Strict nominal typing for `struct` and `enum`.
- Zero implicit widening/narrowing (`i32` never silently coerces to `i64` or `f64`).
- Exhaustive field initialization in struct literals (missing or extra fields are hard compile errors).
- Return-path completeness analysis on all non-`void` functions.

### 5.2 Single Ownership & Move Semantics (Affine Types)
- Every `Owned` value has exactly one owning variable or struct field at any program point.
- Passing an `Owned` value to a `move` parameter or assigning it to another binding **moves** ownership and marks the original binding *moved-out*.
- Reading, borrowing, or moving a *moved-out* binding on any reachable control-flow path is a compile-time error (`E_USE_AFTER_MOVE`).
- At scope exit (and on early `return`), the compiler emits deterministic cleanup calls (`al_arena_destroy`, etc.) for all still-live owned bindings.

### 5.3 Second-Class Borrows & Law of Exclusivity
Inspired by *Osvald et al. (OOPSLA 2016)* and *Hylo's Mutable Value Semantics*:

1. **Non-Escaping Rule (`E_BORROW_ESCAPE`):**
   - `in` and `inout` are parameter/local-view modes, **not first-class types**. They cannot appear as struct fields, array elements, `Arena<T>` elements, `Option<T>` payloads, or function return types.
2. **Disjoint-Path Exclusivity (`E_ALIAS_CONFLICT`):**
   - In any function call `f(a1, a2, ...)`, if argument `ai` is passed `inout`, no other argument `aj` (`j != i`) may borrow an overlapping root path.
   - Disjoint struct fields ARE allowed simultaneously: `swap(inout s.left, inout s.right)` is valid because path `s.left` and path `s.right` are statically disjoint; `f(inout s, in s.left)` is rejected because `s` prefixes `s.left`.
   - Array indexing `arr[i]` and `arr[j]` with dynamic indices conservatively conflict at the `arr` root (preventing aliasing of the same element).
3. **Immutability Rule (`E_MUTATE_IN`):**
   - Writing to any field/element reachable through an `in` borrow or immutable `let` binding is rejected statically.
4. **Quiescence Rule (`E_BORROW_ACROSS_UPDATE_POINT`):**
   - `update_point;` is forbidden inside any function that holds an `in`/`inout` borrow of `cell.state` (only permitted at the cell driver boundary where the borrow set is empty `∅`).

### 5.4 Generational `Arena<T>` & `Handle<T>`
Because second-class borrows prevent storing raw pointers inside structs, dynamic object graphs (UI trees, ECS entities, AST nodes, network sessions) use `Arena<T>`:
- `arena_alloc(inout a, val) -> Handle<T>`
- `arena_free(inout a, h) -> bool` (increments slot `gen`, returns slot to free list)
- `arena_contains(in a, h) -> bool`
- `arena_get(in a, h)` / `arena_set(inout a, h, val)` (runtime generation check prevents use-after-free cleanly)
- **Live Migration Benefit:** An `Arena<T>` is a flat owned slab (`slots[]`, `generations[]`, `occupied[]`, `len`, `cap`). Snapshotting an `Arena<T>` for rollback is a deterministic `memcpy` of its buffers; migrating `Arena<OldT>` to `Arena<NewT>` walks every occupied index `i`, preserves `(index=i, gen=generations[i])`, and transforms each live element via `migrate(old_elem) -> new_elem` — so **every `Handle` stored anywhere in state remains 100% valid across live upgrades!**

### 5.5 Capability & Purity Verification
- Every `fn` declares `caps [...]` (default `[]` = pure).
- Calling function `g` from function `f` requires `caps(g) ⊆ caps(f)` (`E_CAP_MISSING`).
- Every cell entry point (`init`, `step`, `destroy`) must satisfy `caps(fn) ⊆ caps(cell)` (`E_CELL_CAP_EXCEEDED`).
- `migrate` and `invariant` blocks MUST have `caps == []` (pure — no IO, no FFI, no side effects) (`E_IMPURE_MIGRATE`, `E_IMPURE_INVARIANT`).
- Calling an `extern` function requires the capability declared on that `extern` item.

### 5.6 Live Patch Verification Rules (`al-check/patch`)
When verifying `patch <cell>` against a live `manifest.json`:
1. Target `cell_name` must match the running cell (`E_PATCH_CELL_MISMATCH`).
2. Capability ceiling **cannot silently escalate** in a patch (`caps(new_fn) ⊆ live_cell.caps`) (`E_PATCH_CAP_ESCALATION`).
3. If `new_state_type_hash == live.state_type_hash`:
   - **Code-only swap:** No `migrate` block required; state bytes stay untouched in RAM!
4. If `new_state_type_hash != live.state_type_hash`:
   - **Schema-evolution swap:** A `migrate OldName#<hash> -> NewName` block MUST exist (`E_PATCH_MISSING_MIGRATE`).
   - Its `#<hash>` prefix MUST match `live.state_type_hash` (`E_PATCH_HASH_MISMATCH`).
   - The `OldName` layout used to type-check `old` is reconstructed **directly from the running process's `manifest.json` IDL** — guaranteeing 100% fidelity to actual live memory layout!
5. Required lifecycle hooks (`step`, invariants) must still match the host ABI signature (`E_PATCH_BAD_HOOK_SIG`).

---

## 6. The Living Artifact Format (Code + Live Schema IDL)

Every compiled cell produces a self-contained **Cell Bundle** directory (`<name>.albundle/`):

```text
counter.albundle/
├── manifest.json     # Live Schema IDL + hashes + canonical IR reference
├── ir.json           # Canonical content-addressed typed IR snapshot
├── generated.c       # Deterministic C17 source (auditable & reproducible)
└── cell_v1.so        # Compiled native shared object (-O2 -fPIC -shared)
```

### `manifest.json` Schema (Live Schema IDL)

```json
{
  "abi_version": 1,
  "compiler_version": "0.1.0",
  "cell_name": "counter",
  "generation": 1,
  "binary": "cell_v1.so",
  "ir_hash": "sha256:...",
  "state_type": "CounterState",
  "state_type_hash": "9f3a8c12...",
  "state_size": 16,
  "state_align": 8,
  "caps": ["clock"],
  "types": {
    "9f3a8c12...": {
      "name": "CounterState",
      "kind": "struct",
      "copy": true,
      "size": 16,
      "align": 8,
      "fields": [
        { "name": "count", "type": "i64", "type_hash": "...", "offset": 0, "size": 8 },
        { "name": "step_size", "type": "i64", "type_hash": "...", "offset": 8, "size": 8 }
      ]
    }
  },
  "functions": {
    "counter.init": { "sig_hash": "...", "body_hash": "...", "symbol": "al_fn_counter_init", "caps": [] },
    "counter.step": { "sig_hash": "...", "body_hash": "...", "symbol": "al_fn_counter_step", "caps": [] }
  },
  "invariants": [
    { "index": 0, "expr": "state.step_size > 0", "symbol": "al_check_invariants" }
  ],
  "migration": null
}
```

For a schema-evolving patch bundle (`generation: 2`), `"migration"` contains:
```json
{
  "from_state_hash": "9f3a8c12...",
  "to_state_hash": "c3d41e09...",
  "symbol": "al_migrate_state"
}
```

### Compile-Time Layout Proof (`_Static_assert`)

To guarantee zero drift between `al-ir`'s computed offsets and the C compiler's actual ABI on the target architecture (x86_64, ARM64, RISC-V), `al-codegen-c` emits explicit compile-time assertions for **every** struct and field:

```c
_Static_assert(sizeof(al_CounterState) == 16, "IDL sizeof mismatch: CounterState");
_Static_assert(_Alignof(al_CounterState) == 8, "IDL alignof mismatch: CounterState");
_Static_assert(offsetof(al_CounterState, count) == 0, "IDL offsetof mismatch: CounterState.count");
_Static_assert(offsetof(al_CounterState, step_size) == 8, "IDL offsetof mismatch: CounterState.step_size");
```

If the target C compiler ever disagrees with the IDL by even 1 byte, **compilation hard-fails** — making silent layout corruption impossible.

---

## 7. Runtime Architecture, Quiescent Swap & Automatic Rollback

The target runtime (`runtime/`) is pure, warning-free **C17** (`-std=c17 -Wall -Wextra -Wpedantic -Werror`) with **zero external library dependencies**.

### 7.1 Runtime ABI (`AL_RT_ABI_VERSION = 1`)

Every compiled cell `.so` exports a single discovery entry point:

```c
const al_cell_descriptor_t* al_cell_describe(void);
```

Which returns a static descriptor struct containing:
- `uint32_t abi_version` (must equal `AL_RT_ABI_VERSION`)
- `const char* cell_name`
- `const char* state_type_hash`
- `size_t state_size`, `size_t state_align`
- `const char* manifest_json` (embedded verbatim so the running process is 100% self-describing even if files on disk move!)
- Function pointers:
  - `void (*init)(void* state_out)`
  - `void (*step)(void* state, double dt)`
  - `void (*destroy)(void* state)`
  - `bool (*check_invariants)(const void* state, const char** failed_expr_out)`
  - `int (*serialize_state_json)(const void* state, char* buf, size_t cap)`
  - `int (*snapshot_clone)(const void* src_state, void* dst_state)` (deep-clones owned arenas + copies POD bytes for safe rollback!)
  - `void (*snapshot_free)(void* state)`
  - Optional migration hook (present on schema-evolving patches):
    - `const char* migrate_from_hash`
    - `bool (*migrate)(const void* old_state, void* new_state)`

### 7.2 Zero-Overhead Hot Path

```c
while (host->running) {
    // Single predicted-not-taken atomic load at quiescent update_point:
    if (atomic_load_explicit(&host->patch_pending, memory_order_acquire)) {
        al_host_apply_pending_patch(host);
    }

    // Straight native execution (no interpreter, no GC, no lock):
    host->active->step(host->state, dt);
    host->tick_count++;
}
```

### 7.3 Six-Step Atomic Swap & Rollback State Machine

When the RPC thread receives a `patch` request (`bundle_so_path`, `expected_state_hash`, `probation_ticks`, `deadline_ms`), it queues the request, sets `patch_pending = 1`, and waits for the main cell thread to reach the next `update_point`:

1. **Load & ABI Gate:** `dlopen(bundle_so_path, RTLD_NOW | RTLD_LOCAL)`, resolve `al_cell_describe()`, verify `abi_version == AL_RT_ABI_VERSION` and `cell_name == host->cell_name`.
2. **Defense-in-Depth Hash Gate:** Verify `expected_state_hash == active->state_type_hash`. If `new->state_type_hash != active->state_type_hash`, verify `new->migrate != NULL` and `strcmp(new->migrate_from_hash, active->state_type_hash) == 0`.
3. **Immutable Pre-Patch Snapshot:** Allocate snapshot buffer and run `active->snapshot_clone(host->state, snapshot)` (capturing POD state + any owned `Arena` slabs). Keep `active` handle & descriptor intact in the rollback history ring.
4. **Guarded State Migration (if schema changed):**
   - Allocate aligned `new_state` (`new->state_size`, `new->state_align`).
   - Arm fault guard (`sigsetjmp` catching `SIGSEGV`, `SIGFPE`, `SIGABRT`, `SIGILL`, `SIGBUS`) and watchdog timer (`deadline_ms`, default 200 ms).
   - Execute `new->migrate(host->state, new_state)`.
   - Disarm guard. On fault, timeout, or `false` return → free `new_state`, `dlclose(new_handle)`, keep `V1` untouched, reply with `MIGRATION_FAULT` / `MIGRATION_TIMEOUT`.
   - *(If schema unchanged: copy `host->state` into `new_state` via `snapshot_clone` so rollback always has a clean untouched `V1` copy!)*
5. **Pre-Commit Invariant Gate:**
   - Execute `new->check_invariants(new_state, &failed_expr)` under fault guard.
   - If `false` → abort swap before executing a single new `step`, free `new_state`, `dlclose`, keep `V1`, reply with `INVARIANT_VIOLATION` + exact `failed_expr`.
6. **Probation Window & Commit (or Auto-Rollback):**
   - Swap `host->active = new`, `host->state = new_state`, `host->generation++`.
   - Execute `probation_ticks` (default `1`) guarded by signal handler + per-tick deadline watchdog (`deadline_ms`), followed by `new->check_invariants(host->state)`.
   - **If probation passes:** Push `V1` (descriptor + snapshot + `dlopen` handle) into the bounded rollback history ring (default capacity: 8 generations; evicting oldest via `snapshot_free` + `dlclose`) and reply `{ "ok": true, "old_gen": ..., "new_gen": ..., "migrated": ... }`.
   - **If probation fails (crash, div-by-zero, timeout, or invariant violation):**
     - Immediately destroy `new_state`, restore `host->active = V1` and `host->state = snapshot`, record failed attempt in history as `rolled_back`, `dlclose` failed candidate, and reply `{ "ok": false, "rolled_back": true, "error": { "code": "...", "detail": "..." } }`!
     - **The host process never dies.**

---

## 8. Agent Control Plane, Wire Protocol & Diagnostics

### 8.1 Runtime Discovery & Socket Paths
- Each running `agentlang` process listens on a private (`0600`) Unix domain socket:
  - Directory: `$XDG_RUNTIME_DIR/agentlang/` (fallback `/tmp/agentlang-$UID/`).
  - Socket path: `<dir>/<cell_name>-<pid>.sock` (strictly validated against Linux `UNIX_PATH_MAX` = 108 bytes).
  - Sidecar metadata file: `<dir>/<cell_name>-<pid>.json` containing `{ pid, cell_name, socket, generation, state_type_hash, started_at, project_dir }`.
  - Cleanly removed on exit; stale sidecars from dead PIDs are ignored/reaped by `agentlang list`.

### 8.2 NDJSON Wire Protocol
One JSON object per newline (`\n`) per request and response:

- Request: `{"v": 1, "id": "req-1", "method": "<method>", "params": { ... }}`
- Response: `{"v": 1, "id": "req-1", "ok": true, "result": { ... }}` or `{"v": 1, "id": "req-1", "ok": false, "error": { "code": "...", "message": "...", "details": { ... } }}`

| Method | Purpose |
|--------|---------|
| `inspect` | Returns active `cell_name`, `generation`, `tick_count`, `state_type_hash`, full `manifest` (IDL), and rollback ring summary. |
| `state` | Executes `serialize_state_json` at safe boundary and returns typed JSON of the live `cell.state` in RAM. |
| `patch` | Queues verified bundle `.so` + expected `state_type_hash` + probation settings; blocks until quiescent swap + probation completes (or rolls back). |
| `rollback` | Atomically restores the previous generation (or target `generation` ID) from the rollback history ring. |
| `history` | Returns ordered list of generations (`gen`, `state_type_hash`, `status`: `active` / `superseded` / `rolled_back`, `timestamp`, `note`). |
| `ping` / `shutdown` | Liveness check and clean graceful stop. |

### 8.3 Unified CLI (`agentlang`)
Every subcommand MUST support `--json` and emit valid JSON on **both** success and error paths:

```bash
agentlang check <file.al> [--json]                  # Static type/borrow/cap check
agentlang fmt <file.al> [--check]                   # Canonical lossless formatter
agentlang ir <file.al> [--json]                     # Emit canonical content-addressed IR + hashes
agentlang build <file.al> [-o out.albundle] [--json]# Compile cell bundle (C17 + .so + manifest.json)
agentlang run <file.al | bundle> [--tick-ms 16]     # Build (if .al) and run under live C17 host supervisor
agentlang list [--json]                             # Discover running live agentlang processes
agentlang inspect <target> [--json]                 # Fetch Live Schema IDL & runtime status
agentlang state <target> [--json]                   # Inspect live typed state in RAM
agentlang verify <target> <patch.al> [--json]       # Dry-run verify patch against live schema hash
agentlang patch <target> <patch.al> [--json]        # Verify, compile, atomic swap + probation
agentlang rollback <target> [--gen N] [--json]      # Roll back live process to prior generation
agentlang history <target> [--json]                 # Show live patch/rollback history
```

### 8.4 Structured Compiler Diagnostics
Every compiler error includes a stable error code, exact source span (`file`, `line`, `col`, `end_line`, `end_col`), human message, and machine-readable context (e.g., `expected_hash` vs. `actual_hash`, conflicting borrow paths, missing capability name) so an AI agent can self-correct in one turn.

---

## 9. Implementation Stack & Repository Layout

### Chosen Stack
- **Compiler, Verifier & CLI (`compiler/`):** **Rust** (stable Cargo workspace) — chosen for exhaustive ADTs/pattern matching over AST/IR/borrow states, memory safety in the Trusted Computing Base, and direct future integration with **Cranelift** (pure-Rust multi-arch native JIT/AOT codegen for x86_64, ARM64, RISC-V).
- **Target Runtime (`runtime/`):** **Pure C17** (zero external dependencies) — portable across all architectures, trivial C-FFI with SDL3/Vulkan/Wayland/POSIX, and clean future path to freestanding/bare-metal targets.
- **v0.1 Codegen Target:** Warning-free C17 (`-std=c17 -Wall -Wextra -Wpedantic -Werror`) compiled via system `cc` (`clang`/`gcc`) into `.so` cell bundles.

### Planned Repository Layout

```text
agentlang/
├── README.md                  # Project overview & quickstart
├── DESIGN.md                  # This document (Authoritative Single Source of Truth)
├── AGENTS.md                  # Agent & swarm workflow rules + hard invariants
├── Makefile                   # Top-level build, test, ASan/UBSan & E2E targets
├── research/                  # Local copies of foundational papers + annotated index
├── .tickets/                  # Ordered Prototype v0.1 tickets (managed via agenticket)
├── compiler/                  # Rust workspace
│   ├── Cargo.toml
│   └── crates/
│       ├── al-syntax/         # Lexer, recursive-descent parser, AST, lossless formatter
│       ├── al-ir/             # Canonical typed IR, SHA-256/BLAKE3 hashing, Live Schema IDL
│       ├── al-check/          # Type checker, 2nd-class borrow/ownership, caps, patch/migrate verifier
│       ├── al-codegen-c/      # Deterministic C17 generator, _Static_asserts, serializer, bundle builder
│       └── al-cli/            # Unified `agentlang` binary (build/run/inspect/state/patch/rollback)
├── runtime/                   # Zero-dependency portable C17 host runtime
│   ├── Makefile
│   ├── include/
│   │   └── agentlang_rt.h     # Versioned ABI (AL_RT_ABI_VERSION), vtable, Arena/Handle API
│   ├── src/
│   │   ├── arena.c            # Generational Arena<T> + snapshot clone/destroy
│   │   ├── guard.c            # POSIX signal fault guard (sigsetjmp) + deadline watchdog
│   │   ├── host.c             # Cell runner, update_point, 6-step atomic swap & rollback ring
│   │   ├── rpc.c              # Non-blocking Unix socket NDJSON RPC server + registry sidecar
│   │   └── main.c             # Standalone `agentlang-host` runner binary
│   └── tests/                 # C17 unit tests run under ASan + UBSan
├── examples/
│   ├── counter/               # Minimal living cell + schema-migration patch demo
│   └── live_sim/              # Interactive real-time particle/physics simulation (optional SDL3 hook)
└── tests/
    └── e2e/                   # End-to-end tests against real running native processes
```

---

## 10. Long-Term Roadmap (User-Space to Self-Evolving Kernel Seed)

| Milestone | Scope | Key Unlock |
|-----------|-------|------------|
| **v0.1 — User-Space Living Prototype** *(current ticket backlog)* | Single-cell native apps, Rust verifier + C17 codegen + C17 host runtime, 2nd-class borrows, `Arena<T>`/`Handle<T>`, Live Schema IDL, atomic `migrate`, `invariant` + watchdog auto-rollback, agent CLI, E2E suite & living demos. | Proves zero-GC, statically verified, crash-resistant live code + state evolution in native binaries. |
| **v0.2 — Desktop, Multi-Cell & Rich Types** | Multiple cells communicating via typed contract channels (*Singularity* model), payload-carrying tagged `enum` + exhaustive `match`, automatic `Arena<OldT> -> Arena<NewT>` element migration, capability-gated SDL3/Vulkan/Wayland C-FFI bindings, global `SKILL.md` installer for AI harnesses. | Build real interactive desktop applications (editors, agent UIs, visual tools) directly in `agentlang` and evolve them live. |
| **v0.3 — Native Multi-Arch Backend (Cranelift)** | Replace external `cc`/`.so` compilation with in-process **Cranelift** native JIT/AOT codegen (x86_64, ARM64, RISC-V) and custom in-memory code page loading (`mmap` W^X + trampoline/vtable swap). | Sub-15 ms live-patch latency; zero external C compiler dependency; single standalone binary. |
| **v0.4+ — Proof-Carrying Patches & Bare-Metal Seed** | Standalone verifiable patch certificates (*PCC* / *TAL* inspired), tiny auditable TCB verifier, `no_std`/freestanding port of `runtime/` onto QEMU x86_64/RISC-V with hardware watchdog + IOMMU-isolated driver cells. | A minimal Ring-0 kernel seed whose drivers, scheduler, and subsystems can be live-synthesized, verified, swapped, and evolved by an agent safely. |
