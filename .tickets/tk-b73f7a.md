---
id: tk-b73f7a
type: bug
status: done
priority: medium
title: Honor the CLI end-of-options marker for global flags
created_at: 2026-12-04T18:20:15Z
updated_at: 2026-12-04T18:23:13Z
created_by: codex
model: openai-codex/gpt-6.2-sol
tags: cli
depends_on:
---

## Evidence
`compiler/crates/al-cli/src/args.rs` already handles `--` in command argument parsing, but the earlier global pass still strips `--json` and `--socket-dir` after it, and `main.rs` selects JSON mode from the same suffix. A source file literally named `--json` cannot be opened with `agentlang fmt -- --json` as a positional argument. The same applies to `--socket-dir` and its `=` form.

## Acceptance
- For `fmt -- <filename>`, preserve literal filenames matching either global option, including the `--socket-dir=...` spelling; do not activate JSON from a positional argument.
- An actual `--json` before `--` still yields exactly one object on success and usage error, and existing pre-delimiter global-option positions still work.
- Cover with a CLI integration regression without a host.

## Owned Files
`compiler/crates/al-cli/src/{args,main}.rs`, `compiler/crates/al-cli/tests/cli.rs`, the CLI contract in `DESIGN.md` §8.3 and §11.

## Log
- 2026-12-04T18:20:15Z [codex] created
- 2026-12-04T18:20:15Z [codex] claimed (ttl=30m, pid=3671456)
- 2026-12-04T18:20:15Z [codex] note: DESIGN §8.3 does not specify the existing `--` marker. Keep it as the boundary for global options as well as command options; an option-looking filename after it is positional. No new flags or language semantics.
- 2026-12-04T18:23:13Z [codex] done: Implemented in 4e7f3daa7f. Five targeted CLI integration tests passed: fmt_, usage_errors_exit_2, socket_dir_option_selects_the_runtime_directory.
