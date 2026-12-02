# `agentlang` — Agent & Swarm Instructions

`agentlang` is a statically verified, zero-GC, agent-native systems language for living software:
- **Compiler, Verifier & CLI (`compiler/`)**: Rust Cargo workspace (`al-syntax`, `al-ir`, `al-check`, `al-codegen-c`, `al-cli`).
- **Target Runtime (`runtime/`)**: Pure portable C17 (`-std=c17 -Wall -Wextra -Wpedantic -Werror`) with **zero external library dependencies**.
- **Research Archive (`research/`)**: Local copies of the foundational papers informing the design.

---

## Single Source of Truth & Feature Admission Gate

Before writing or changing any code, **read [`DESIGN.md`](DESIGN.md)**.

Every language feature, IR field, ABI struct, CLI flag, and runtime behavior MUST match `DESIGN.md` and pass its **Section 2.3 Feature Admission Rubric**:
1. Zero-GC & deterministic quiescence/migration?
2. Preserves strictly non-escaping second-class borrows?
3. Canonical content-addressed IR representation + explicit Live Schema IDL layout?
4. Explicit capability tracking (`caps`) for all effects and FFI?
5. Unambiguous, agent-friendly structured JSON diagnostics?

If a proposed feature violates any of the 7 Core Principles or touches an Explicit Non-Goal in `DESIGN.md`, **stop and do not add it** without an explicit design amendment.

---

## Hard Invariants (Never Violate)

1. **Zero Garbage Collection:** Never introduce a tracing GC or stop-the-world collector into generated code or `runtime/`.
2. **Zero External Dependencies in `runtime/`:** `runtime/` must compile strictly with standard C17 + POSIX (for v0.1 user-space socket/dlopen/signal support) and zero third-party C libraries, with `-Wall -Wextra -Wpedantic -Werror` and clean ASan/UBSan test runs.
3. **Never Trust Unverified Layouts:** Every generated C struct MUST emit `_Static_assert` checks for `sizeof`, `_Alignof`, and `offsetof` matching `manifest.json`. Every runtime swap MUST re-verify `abi_version` and `expected_state_hash == active->state_type_hash`.
4. **Never Allow Escaping Borrows:** `in` and `inout` must remain strictly second-class; zero borrows may cross an `update_point`.
5. **Never Crash the Host on a Bad Patch:** Migration faults, post-migration invariant violations, probation crashes (`SIGSEGV`/`SIGFPE`/`SIGABRT`/`SIGILL`), and deadline timeouts MUST cleanly roll back to the previous generation and state snapshot.
6. **Respect `UNIX_PATH_MAX` (108 bytes)** on Linux Unix domain sockets and enforce `0600` permissions on runtime sockets.
7. **Structured JSON Everywhere:** Every `agentlang` CLI subcommand MUST support `--json` and output valid JSON on both success and failure paths (never panic with raw unstructured tracebacks on expected user/compile errors).

---

## Working with `agenticket`

This repository coordinates sequential and parallel work through `agenticket` (`.tickets/*.md`):

1. Inspect open tickets:
   ```bash
   agenticket stats --json
   agenticket list --available --json
   ```
2. Respect phase dependencies (`[P0]` → `[P1]` → `[P2]` → `[P3]` → `[P4]`) documented in each ticket's `## Dependencies` section. Tickets within the same phase have non-overlapping file ownership and may be executed in parallel once prior phases are done.
3. Claim atomically with an honest TTL and your PID:
   ```bash
   agenticket claim <id> --by <your-agent-name> --ttl 45m --pid $$ --json
   ```
4. Stay within the ticket's owned files unless a small interface fix is strictly required (document any shared touch in a ticket comment).
5. Run all relevant verification commands before closing:
   - Rust compiler/CLI: `cargo test --workspace` (inside `compiler/`)
   - C17 runtime: `make -C runtime test asan`
   - Top-level E2E (once P4 lands): `make test`
6. Commit cleanly (never commit `target/`, `build/`, `.so`, `.o`, or temp sockets), then close the ticket with the commit hash:
   ```bash
   agenticket done <id> --by <your-agent-name> --token <claim_token> --note "Implemented in <commit>; tests pass" --json
   ```
7. If blocked or interrupted, ALWAYS release cleanly with `agenticket release`.
