# v0.3.0 work-queue compatibility control

`run.py` freezes the qualified v0.3.0 FIFO and its durable store as a control for later
releases ([DESIGN.md §10.3](../../../../DESIGN.md#103-v04-fixed-array-extents), A53). The old
writer is the actual v0.3.0 release, built from its qualified commit
`fa021db2da866c12898079836ba100ee7e507989`
([record](../../../verification/README.md#v030-release--qualified)). The runner never uses the
candidate as the old writer, and it has no mode that rewrites its expected values.

## Selecting the binaries

Build the old tools once, offline, from this clone:

```sh
python3 -B tests/projects/work_queue/compat/run.py prepare --old "$OLD"
```

This extracts `git archive fa021db…` into `$OLD/src` and runs
`CARGO_NET_OFFLINE=true make build-compiler` there. It then writes `$OLD/provenance.json`
with the commit, its tree `e7a2ef48…` and the SHA-256 of the CLI and host. `$OLD` must be new
or empty. Each later run uses these tools only if three checks pass. The commit and tree must
equal the pins. Every one of the commit's 1,161 files must be present in `$OLD/src` with its
exact git blob hash. Both binaries must still have their recorded digests. Then:

```sh
python3 -B tests/projects/work_queue/compat/run.py --old "$OLD"      # or AGENTLANG_COMPAT_OLD=$OLD
```

The candidate is `--cli`/`--host`, else `$AGENTLANG`/`$AGENTLANG_HOST`, else this checkout's
`compiler/target/debug/agentlang` and `runtime/build/agentlang-host`. Run `make build-compiler`
first. To check the sanitizer host, pass
`AGENTLANG_HOST=runtime/build/asan/agentlang-host`. The JSON result records the path and
SHA-256 of all four binaries. A missing, modified or unidentified old tool is a `FAIL`, never a
skip.

## What it checks

`v0.3.0.json` holds the pins. The toolchain-independent pins, under `programs`, cover the
oracle `../expected.al` and its documented `queue_push` edit. They give the SHA-256 of the
canonical source, `ir_hash` (the SHA-256 of `ir.json`), the state type hash, and the manifest
schema. The schema includes every function's `sig`/`sig_hash`/`body_hash`, the type hashes,
sizes, alignments and field offsets, and the invariants. The pins for the x86-64 Linux profile,
under `profile`, cover the target, the generated C (equal to `bundle_hash`; seed `2b9f4eeb…`,
as in the v0.3.0 record) and the bytes of the old checkpoint. The digest of `cell-*.so`
depends on the C compiler and is reported, not pinned. The runner recomputes every digest from
the written files and does not trust the CLI's report.

| Output line | Meaning |
|---|---|
| `tools` | Identities of the old and candidate binaries |
| `old_static`, `candidate_static` | Both programs built by each CLI; the candidate must keep the old source, IR and schema identities; its generated C is reported as `unchanged` or `changed` |
| `old_writer` | v0.3.0 runs the seed with `--store`, fills and wraps the four-slot queue, refuses a fifth job, applies the edit with `apply --base` (generation 2), then enqueues and dequeues more jobs. It ends with `items [55, 66, 0, 44]`, `head 3`, `len 3`, a checkpoint and `stop`. `16.alstate` is decoded here as `ALSTATE1` (§7.8) and its SHA-256 is compared |
| `old_writer_old_reader` | Control: v0.3.0 reopens a copy with `run work_queue --store … --restore` |
| `old_writer_candidate_reader` | The candidate reopens a byte-identical copy |

Each reader must report the old checkpoint, commit 12 and generation 2, with nothing replayed
or skipped. The running source must be the edited program with its pinned hash and the state
must equal the pin. The journal history must be the one the old writer recorded. The reader
then refuses `-7` (the edited code is active) and fills slot 2. It refuses `88` when full,
dequeues `44, 55, 66, 77` and reuses a freed slot. The FIFO values were derived by hand from
the ring-buffer semantics and confirmed by the old tools. Hashes and checkpoint bytes were
observed once with the v0.3.0 tools and cross-checked against `../expectations.json` and the
v0.3.0 record.

The last line is one JSON object, `{"name": "v03-fifo-compat", "ok": true|false, "cases":
{...}, ...}`. On failure it names the failed step. Exit status is 0 or 1. Each run uses its own
temporary directory and private runtime directory, and stops its hosts on every exit path. It
needs no network, root or managed endpoint.

## Reusing the old store

`run.py write --old "$OLD" --out DIR` writes only the verified old-writer store to the new
directory `DIR`. It prints the observation a reader must reproduce (`written`, `checkpoint`,
the source digests). Later suites start from this store instead of writing their own.
