#!/usr/bin/env python3
"""Frozen v0.3.0 compatibility control for the work queue (DESIGN.md §§3, 7.8, 10.3, A53).

The old writer is the actual qualified v0.3.0 release, built from its own commit; it is never
the candidate compiler under another name. It produces a durable store of the four-slot FIFO,
which the reader under test then reopens. Every expected value is frozen in v0.3.0.json and
was observed with the old tools; nothing here rewrites it.

  python3 -B run.py prepare --old DIR     build v0.3.0 from its commit into DIR (once, offline)
  python3 -B run.py [check] --old DIR     run the control and the upgrade check, print the result
  python3 -B run.py write --old DIR --out STORE
                                          write only the old-writer store (for later v0.4 suites)

`--old` defaults to $AGENTLANG_COMPAT_OLD. The candidate defaults to $AGENTLANG and
$AGENTLANG_HOST, then to this checkout's build outputs; `--cli` and `--host` override them. A
missing or unidentified old tool is a failure, never a skip. See README.md in this directory.

check runs two cases on copies of one old-writer store:
  old_writer_old_reader        the control: the v0.3.0 tools reopen their own store
  old_writer_candidate_reader  the candidate CLI and host reopen the same bytes
Before them it pins, with independently computed SHA-256 digests, the canonical source and IR,
the function, signature and type hashes, the state layout, and on the pinned target the
generated C (`bundle_hash`) for both v0.3.0 programs, and the bytes of the old checkpoint.

Each passing step prints `PASS compat: <name>: ...`; the last line is one JSON object
{"name": "v03-fifo-compat", "ok": ..., ...} for the release gate. Exit status 0 or 1.
"""

import argparse
import hashlib
import json
import os
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(ROOT / "tests/e2e/lib"))
from runtime_cleanup import clean  # noqa: E402

NAME = "v03-fifo-compat"
FIXTURE = json.loads((HERE / "v0.3.0.json").read_text(encoding="utf-8"))
RELEASE = FIXTURE["release"]
PROGRAMS = FIXTURE["programs"]
PROFILE = FIXTURE["profile"]
FIFO = FIXTURE["fifo"]
PROVENANCE = "provenance.json"
OLD_CLI = "src/compiler/target/debug/agentlang"
OLD_HOST = "src/runtime/build/agentlang-host"


class Failure(Exception):
    def __init__(self, case, message):
        super().__init__(f"{case}: {message}")
        self.case = case


def fail(case, what, detail=None):
    raise Failure(case, what if detail is None else f"{what}: {json.dumps(detail, sort_keys=True, default=str)}")


def check(case, cond, what, detail=None):
    if not cond:
        fail(case, what, detail)


def expect(case, what, actual, pinned):
    check(case, json.dumps(actual, sort_keys=True) == json.dumps(pinned, sort_keys=True),
          what, {"actual": actual, "pinned": pinned})


def passed(name, detail):
    print(f"PASS compat: {name}: {detail}", flush=True)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def file_sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


# ---- tools --------------------------------------------------------------------------------------

class Tools:
    """One CLI and the host it starts, identified by path and SHA-256."""

    def __init__(self, role, cli, host):
        self.role, self.cli, self.host = role, Path(cli).absolute(), Path(host).absolute()
        for kind, path in (("CLI", self.cli), ("host", self.host)):
            check("tools", path.is_file() and os.access(path, os.X_OK), f"{role} {kind} {path} is not an executable file")
        self.identity = {"cli": str(self.cli), "cli_sha256": file_sha256(self.cli),
                         "host": str(self.host), "host_sha256": file_sha256(self.host)}

    def al(self, case, *args, runtime=None, cwd=None):
        """Runs the CLI with --json; returns (exit code, envelope)."""
        env = dict(os.environ, AGENTLANG_HOST=str(self.host))
        if runtime is not None:
            env["AGENTLANG_RUNTIME_DIR"] = str(runtime)
        argv = [str(self.cli), "--json"] + [str(a) for a in args]
        proc = subprocess.run(argv, capture_output=True, env=env, cwd=cwd, timeout=300)
        try:
            envelope = json.loads(proc.stdout)
        except (json.JSONDecodeError, UnicodeDecodeError) as err:
            fail(case, f"{self.role} `agentlang {' '.join(map(str, args))}` printed no single JSON object "
                       f"(exit {proc.returncode}): {err}", {"stdout": proc.stdout[-2000:], "stderr": proc.stderr[-2000:]})
        check(case, isinstance(envelope, dict) and envelope.get("command"), "JSON envelope", envelope)
        return proc.returncode, envelope

    def ok(self, case, *args, **kw):
        rc, envelope = self.al(case, *args, **kw)
        check(case, rc == 0 and envelope.get("ok") is True,
              f"{self.role} `agentlang {' '.join(map(str, args))}` failed (exit {rc})", envelope)
        return envelope["result"]


def old_tools(old_dir):
    """The v0.3.0 tools prepared in old_dir, checked against their provenance record."""
    hint = f"build them with `python3 -B {Path(__file__).relative_to(ROOT)} prepare --old DIR`"
    if not old_dir:
        fail("tools", f"no old v0.3.0 tools selected: pass --old DIR or set AGENTLANG_COMPAT_OLD; {hint}")
    old_dir = Path(old_dir).absolute()
    record = old_dir / PROVENANCE
    check("tools", record.is_file(), f"{record} is missing; {hint}")
    prov = json.loads(record.read_text(encoding="utf-8"))
    expect("tools", "old tools were built from the qualified v0.3.0 commit", prov.get("commit"), RELEASE["commit"])
    expect("tools", "old tools were built from the qualified v0.3.0 tree", prov.get("tree"), RELEASE["tree"])
    tools = Tools("old", old_dir / OLD_CLI, old_dir / OLD_HOST)
    for key in ("cli_sha256", "host_sha256"):
        expect("tools", f"old {key} equals the digest recorded when it was built", tools.identity[key], prov.get(key))
    files = verify_source_tree(old_dir / "src")
    tools.identity.update(commit=prov["commit"], tree=prov["tree"], dir=str(old_dir), source_files_verified=files)
    return tools


def verify_source_tree(src):
    """Every file of the qualified commit is present in src with its exact blob hash."""
    listing = git("ls-tree", "-r", "-z", RELEASE["commit"])
    entries = []
    for item in listing.split(b"\0"):
        if item:
            meta, path = item.split(b"\t", 1)
            mode, kind, blob = meta.split(b" ")
            check("tools", kind == b"blob" and mode in (b"100644", b"100755"), "plain files only", item.decode())
            entries.append((os.fsdecode(path), blob.decode()))
    missing = [p for p, _ in entries if not (src / p).is_file() or (src / p).is_symlink()]
    check("tools", not missing, f"old source tree {src} lacks files of {RELEASE['commit'][:12]}", missing[:10])
    paths = "\n".join(str(src / p) for p, _ in entries) + "\n"
    hashes = subprocess.run(["git", "-C", str(ROOT), "hash-object", "--no-filters", "--stdin-paths"], input=paths,
                            capture_output=True, text=True, check=True).stdout.split()
    changed = [p for (p, blob), h in zip(entries, hashes) if blob != h]
    check("tools", len(hashes) == len(entries) and not changed,
          f"old source tree {src} differs from {RELEASE['commit'][:12]}", changed[:10])
    return len(entries)


def candidate_tools(cli, host):
    cli = cli or os.environ.get("AGENTLANG") or ROOT / "compiler/target/debug/agentlang"
    host = host or os.environ.get("AGENTLANG_HOST") or ROOT / "runtime/build/agentlang-host"
    return Tools("candidate", cli, host)


def git(*args, **kw):
    return subprocess.run(["git", "-C", str(ROOT)] + list(args), check=True, capture_output=True, **kw).stdout


def prepare(old_dir):
    """Builds the qualified v0.3.0 CLI and host from its commit, offline, into old_dir."""
    dest = Path(old_dir).absolute()
    check("prepare", not dest.exists() or not any(dest.iterdir()), f"{dest} exists and is not empty")
    commit = RELEASE["commit"]
    try:
        resolved = git("rev-parse", "--verify", f"{commit}^{{commit}}", text=True).strip()
        tree = git("rev-parse", f"{commit}^{{tree}}", text=True).strip()
    except subprocess.CalledProcessError as err:
        fail("prepare", f"commit {commit} is not in this clone", err.stderr.decode(errors="replace"))
    expect("prepare", "commit", resolved, commit)
    expect("prepare", "tree of the qualified commit", tree, RELEASE["tree"])
    src = dest / "src"
    src.mkdir(parents=True)
    archive = subprocess.Popen(["git", "-C", str(ROOT), "archive", "--format=tar", commit], stdout=subprocess.PIPE)
    untar = subprocess.run(["tar", "-x", "-C", str(src)], stdin=archive.stdout)
    archive.stdout.close()
    check("prepare", archive.wait() == 0 and untar.returncode == 0, f"extracting {commit}")
    log = dest / "build.log"
    env = dict(os.environ, CARGO_NET_OFFLINE="true")
    with open(log, "wb") as out:
        built = subprocess.run(["make", "-C", str(src), "build-compiler"], stdout=out, stderr=subprocess.STDOUT, env=env)
    check("prepare", built.returncode == 0, f"building v0.3.0 failed; see {log}")
    tools = Tools("old", dest / OLD_CLI, dest / OLD_HOST)
    prov = {"release": RELEASE["version"], "commit": commit, "tree": tree,
            "cli": OLD_CLI, "cli_sha256": tools.identity["cli_sha256"],
            "host": OLD_HOST, "host_sha256": tools.identity["host_sha256"],
            "procedure": "git archive <commit> | tar -x; CARGO_NET_OFFLINE=true make build-compiler"}
    tmp = dest / (PROVENANCE + ".tmp")
    tmp.write_text(json.dumps(prov, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    os.replace(tmp, dest / PROVENANCE)
    print(json.dumps({"name": NAME, "ok": True, "prepared": str(dest), **prov}, sort_keys=True))
    return 0


# ---- programs and their static identities -------------------------------------------------------

def program_texts():
    """The two v0.3.0 programs: the frozen oracle and its documented edit, both pinned."""
    seed = (ROOT / PROGRAMS["seed"]["path"]).read_text(encoding="utf-8")
    expect("programs", f"sha256 of {PROGRAMS['seed']['path']}", sha256(seed.encode()), PROGRAMS["seed"]["source_sha256"])
    old, new = "\n".join(FIFO["edit"]["old"]), "\n".join(FIFO["edit"]["new"])
    check("programs", seed.count(old) == 1, "the documented edit applies at exactly one place")
    edit = seed.replace(old, new)
    expect("programs", "sha256 of the edited program", sha256(edit.encode()), PROGRAMS["edit"]["source_sha256"])
    return {"seed": seed, "edit": edit}


def schema(manifest):
    """The toolchain-independent projection of a manifest: functions, types, layout, invariants."""
    types = {}
    for h, t in manifest["types"].items():
        entry = {k: t[k] for k in ("name", "kind", "size", "align") if k in t}
        for k in ("elem", "count", "payload_offset"):
            if k in t:
                entry[k] = t[k]
        if "fields" in t:
            entry["fields"] = [{k: f[k] for k in ("name", "type", "type_hash", "offset", "size")} for f in t["fields"]]
        types[h] = entry
    return {
        "abi_version": manifest["abi_version"],
        "cell_name": manifest["cell_name"],
        "state_type": manifest["state_type"],
        "state_type_hash": manifest["state_type_hash"],
        "state_size": manifest["state_size"],
        "state_align": manifest["state_align"],
        "caps": manifest["caps"],
        "imports": manifest["imports"],
        "functions": {n: {k: f[k] for k in ("sig", "sig_hash", "body_hash", "caps")}
                      for n, f in manifest["functions"].items()},
        "types": types,
        "invariants": manifest["invariants"],
    }


def static_identity(tools, texts, tmp):
    """Builds both programs; every identity is recomputed from the written bytes."""
    case = f"{tools.role}_static"
    report = {}
    for which, text in texts.items():
        pin = PROGRAMS[which]
        work = tmp / f"{tools.role}-{which}"
        work.mkdir()
        path = work / "work_queue.al"
        path.write_text(text, encoding="utf-8")
        ir = tools.ok(case, "ir", path)
        for key in ("ir_hash", "state_type", "state_type_hash", "cell_name"):
            expect(case, f"{which}: ir {key}", ir[key], pin[key])
        built = tools.ok(case, "build", path, "-o", work / "b.albundle")
        bundle = work / "b.albundle"
        expect(case, f"{which}: sha256(source.al)", file_sha256(bundle / "source.al"), pin["source_sha256"])
        expect(case, f"{which}: source.al is the program text", (bundle / "source.al").read_text(encoding="utf-8"), text)
        expect(case, f"{which}: sha256(ir.json)", file_sha256(bundle / "ir.json"), pin["ir_hash"])
        manifest = json.loads((bundle / "manifest.json").read_text(encoding="utf-8"))
        expect(case, f"{which}: manifest ir_hash", manifest["ir_hash"], pin["ir_hash"])
        expect(case, f"{which}: schema (functions, signatures, types, layout, invariants)", schema(manifest), pin["schema"])
        target = manifest["target"]
        check(case, target == PROFILE["target"], f"{which}: not on the pinned target profile; generated C and "
              "checkpoint bytes are pinned only there", {"actual": target, "pinned": PROFILE["target"]})
        generated = file_sha256(bundle / "generated.c")
        artifact = {"generated_c_sha256": generated, "bundle_hash": built["bundle_hash"],
                    "manifest_bundle_hash": manifest["bundle_hash"], "compiler_version": manifest["compiler_version"],
                    "cc": built.get("cc"), "so_sha256": file_sha256(bundle / manifest["binary"])}
        check(case, generated == built["bundle_hash"] == manifest["bundle_hash"],
              f"{which}: bundle_hash is sha256(generated.c)", artifact)
        if tools.role == "old":
            expect(case, f"{which}: generated C on the pinned profile", generated, PROFILE["generated_c_sha256"][which])
            expect(case, f"{which}: compiler_version", manifest["compiler_version"], RELEASE["version"])
        report[which] = {"ir_hash": pin["ir_hash"], **artifact}
    if tools.role == "old":
        detail = "; ".join(f"{w} ir {r['ir_hash'][:12]} bundle {r['bundle_hash'][:12]}" for w, r in report.items())
    else:
        same = all(report[w]["generated_c_sha256"] == PROFILE["generated_c_sha256"][w] for w in report)
        report["generated_c"] = "unchanged" if same else "changed"
        detail = f"source, IR, schema identical for both v0.3.0 programs; generated C {report['generated_c']}"
    passed(case, detail)
    return report


# ---- checkpoint (ALSTATE1, DESIGN.md §7.8) ------------------------------------------------------

PRIMITIVES = {"i8": "<b", "u8": "<B", "i16": "<h", "u16": "<H", "i32": "<i", "u32": "<I",
              "i64": "<q", "u64": "<Q", "usize": "<Q", "f32": "<f", "f64": "<d"}


def decode_checkpoint(data, schema_):
    """Decodes an ALSTATE1 file of this program independently of any agentlang tool."""
    case = "checkpoint"
    pos = 0

    def take(n):
        nonlocal pos
        check(case, n <= len(data) - pos, "checkpoint truncated", {"at": pos, "need": n})
        pos += n
        return data[pos - n:pos]

    check(case, take(8) == b"ALSTATE1", "magic")
    (n,) = struct.unpack("<H", take(2))
    header = {"triple": take(n).decode("utf-8")}
    header["commit_id"], header["gen"], header["tick"] = struct.unpack("<QQQ", take(24))
    header["ir_hash"] = take(64).decode("ascii")
    header["state_type_hash"] = take(64).decode("ascii")
    (m,) = struct.unpack("<Q", take(8))
    payload = take(m)
    (crc,) = struct.unpack("<I", take(4))
    check(case, pos == len(data), "trailing bytes after the CRC")
    check(case, crc == zlib.crc32(data[:-4]), "CRC-32 over all preceding bytes")
    types = schema_["types"]
    by_name = {t["name"]: h for h, t in types.items()}
    ppos = 0

    def value(h):
        nonlocal ppos
        t = types[h]
        if t["kind"] == "struct":
            return {f["name"]: value(f["type_hash"]) for f in t["fields"]}
        if t["kind"] == "array":
            return [value(by_name[t["elem"]]) for _ in range(t["count"])]
        if t["kind"] == "primitive" and t["name"] in PRIMITIVES:
            fmt = PRIMITIVES[t["name"]]
            size = struct.calcsize(fmt)
            check(case, ppos + size <= len(payload), "payload truncated")
            (v,) = struct.unpack_from(fmt, payload, ppos)
            ppos += size
            return v
        fail(case, f"type {t['name']} is outside this decoder")

    state = value(schema_["state_type_hash"])
    check(case, ppos == len(payload), "payload consumed exactly", {"used": ppos, "length": len(payload)})
    return header, state


# ---- live cells ---------------------------------------------------------------------------------

class Cell:
    """One detached host in its own private runtime directory."""

    def __init__(self, tools, case, runtime):
        self.tools, self.case, self.runtime = tools, case, runtime
        runtime.mkdir(mode=0o700)
        self.id = self.pid = None

    def al(self, *args):
        return self.tools.ok(self.case, *args, runtime=self.runtime, cwd=self.runtime.parent)

    def start(self, *args):
        result = self.al("run", *args, "--paused", "--detach")
        self.id, self.pid = result["id"], result["pid"]
        check(self.case, Path(f"/proc/{self.pid}/exe").samefile(self.tools.host),
              f"cell runs on the selected {self.tools.role} host", {"pid": self.pid, "host": str(self.tools.host)})
        check(self.case, Path(result["runtime_dir"]) == self.runtime, "cell runs in this private runtime", result)
        return result

    def stop(self):
        result = self.al("stop", self.id)
        check(self.case, result.get("stopped") is True, "stop", result)
        self.id = None

    def cleanup(self):
        clean(str(self.tools.cli), self.runtime)

    def state(self):
        result = self.al("state", self.id)
        expect(self.case, "state type hash", result["type_hash"], PROGRAMS["seed"]["state_type_hash"])
        return result["value"]

    def inspect(self):
        return self.al("inspect", self.id, "--brief")

    def history(self):
        keys = FIFO["history_keys"]
        return [{k: e.get(k) for k in keys} for e in self.al("history", self.id)["entries"]]

    def steps(self, steps, texts, tmp):
        for step in steps:
            if "call" in step:
                args = [json.dumps(a) for a in step["args"]]
                result = self.al("call", self.id, step["call"], *args)
                expect(self.case, f"call {step['call']}({', '.join(args)})", result["value"], step["value"])
            elif "state" in step:
                expect(self.case, "state", self.state(), step["state"])
            elif "apply" in step:
                live = self.al("source", self.id)
                path = tmp / "edited.al"
                path.write_text(texts[step["apply"]], encoding="utf-8")
                result = self.al("apply", self.id, path, "--base", live["ir_hash"], "--probation-ticks", "0")
                got = {k: result.get(k) for k in step["result"]}
                expect(self.case, "apply result", got, step["result"])
            elif "checkpoint" in step:
                result = self.al("checkpoint", self.id)
                expect(self.case, "checkpoint file", Path(result["path"]).name, step["checkpoint"])
            else:
                fail(self.case, f"unknown step {step}")


def write_old_store(old, texts, tmp, store):
    """The old writer: seed, mutate, patch to generation 2, mutate, checkpoint, stop."""
    case = "old_writer"
    cell = Cell(old, case, tmp / "rt-writer")
    try:
        program = tmp / "work_queue.al"
        program.write_text(texts["seed"], encoding="utf-8")
        started = cell.start(program, "--store", store)
        check(case, started["store"]["new"] is True and started["store"]["gen"] == 1, "new store at gen 1", started["store"])
        expect(case, "seed ir_hash", started["ir_hash"], PROGRAMS["seed"]["ir_hash"])
        cell.steps(FIFO["writer"], texts, tmp)
        live = cell.inspect()
        written = FIFO["written"]
        got = {"generation": live["generation"], "ir_hash": live["ir_hash"], "status": live["status"],
               "last_fault": live["last_fault"], "state": cell.state()}
        expect(case, "written cell", got, {k: written[k] for k in got})
        history = cell.history()
        cell.stop()
    finally:
        cell.cleanup()
    head = (store / "HEAD").read_text(encoding="ascii")
    expect(case, "store HEAD", head, f"{written['commit_id']}\n")
    ckpt = store / "checkpoints" / FIFO["checkpoint"]["file"]
    data = ckpt.read_bytes()
    header, state = decode_checkpoint(data, PROGRAMS["edit"]["schema"])
    expect(case, "decoded checkpoint header", header, FIFO["checkpoint"]["header"])
    expect(case, "decoded checkpoint state", state, written["state"])
    expect(case, "checkpoint bytes on the pinned profile", sha256(data), PROFILE["checkpoint_sha256"])
    passed(case, f"v0.3.0 wrote gen {written['generation']} ({written['ir_hash'][:12]}), wrapped queue "
                 f"{written['state']['items']} head {written['state']['head']} len {written['state']['len']}; "
                 f"checkpoint {ckpt.name} decoded, sha256 {sha256(data)[:12]}")
    return {"history": history, "checkpoint": str(ckpt), "checkpoint_sha256": sha256(data)}


def tree_digest(root):
    h = hashlib.sha256()
    for path in sorted(root.rglob("*")):
        rel = path.relative_to(root).as_posix()
        h.update(rel.encode() + b"\0" + (file_sha256(path).encode() if path.is_file() else b"dir") + b"\n")
    return h.hexdigest()


def reopen(reader, texts, tmp, store, writer):
    """Reopens a copy of the old store with `reader` and continues the FIFO."""
    case = f"old_writer_{reader.role}_reader"
    cell = Cell(reader, case, tmp / f"rt-{reader.role}")
    written = FIFO["written"]
    try:
        started = cell.start(PROGRAMS["seed"]["cell_name"], "--store", store, "--restore")
        st = started["store"]
        got = {k: st.get(k) for k in ("new", "restored", "gen", "commit_id", "replayed", "skipped_exec")}
        expect(case, "store reopened from the old checkpoint", got,
               {"new": False, "restored": True, "gen": written["generation"], "commit_id": written["commit_id"],
                "replayed": [], "skipped_exec": []})
        expect(case, "restored checkpoint", Path(st["checkpoint"]["path"]).name, FIFO["checkpoint"]["file"])
        live = cell.al("source", cell.id)
        expect(case, "running ir_hash", live["ir_hash"], written["ir_hash"])
        expect(case, "sha256 of the running source", sha256(live["text"].encode()), PROGRAMS["edit"]["source_sha256"])
        expect(case, "running source is the edited program", live["text"], texts["edit"])
        brief = cell.inspect()
        got = {"generation": brief["generation"], "ir_hash": brief["ir_hash"], "status": brief["status"],
               "last_fault": brief["last_fault"], "state_type_hash": brief["state_type_hash"], "state": cell.state()}
        expect(case, "reopened cell", got, {**{k: written[k] for k in got if k in written},
                                             "state_type_hash": PROGRAMS["edit"]["state_type_hash"]})
        expect(case, "journal history as the old writer recorded it", cell.history(), writer["history"])
        cell.steps(FIFO["reader"], texts, tmp)
        final = cell.inspect()
        check(case, final["generation"] == written["generation"] and final["last_fault"] is None
              and final["status"] == "paused", "no fault and no new generation after the reader steps", final)
        cell.stop()
    finally:
        cell.cleanup()
    order = [s["value"]["some"] for s in FIFO["reader"] if s.get("call") == "dequeue" and s["value"]]
    passed(case, f"{reader.role} reader restored gen {written['generation']} from {FIFO['checkpoint']['file']}: "
                 f"source and state equal, dequeue order {order}")
    return {"dequeue_order": order}


# ---- entry points -------------------------------------------------------------------------------

def short_tmpdir():
    # Socket paths must stay below UNIX_PATH_MAX (108 bytes).
    path = os.path.abspath(tempfile.mkdtemp(prefix="al-compat."))
    if len(path) > 40:
        os.rmdir(path)
        path = tempfile.mkdtemp(prefix="al-compat.", dir="/tmp")
    return Path(path)


def run_check(args):
    report = {"name": NAME, "ok": False, "release": RELEASE, "cases": {}}
    tmp = short_tmpdir()
    try:
        old = old_tools(args.old)
        report["old"] = old.identity
        cand = candidate_tools(args.cli, args.host)
        report["candidate"] = cand.identity
        passed("tools", f"old v0.3.0 {old.identity['commit'][:12]} cli {old.identity['cli_sha256'][:12]} "
                        f"host {old.identity['host_sha256'][:12]}; candidate cli {cand.identity['cli_sha256'][:12]} "
                        f"host {cand.identity['host_sha256'][:12]}")
        texts = program_texts()
        report["static"] = {"old": static_identity(old, texts, tmp)}
        report["static"]["candidate"] = static_identity(cand, texts, tmp)
        store = tmp / "store"
        writer = write_old_store(old, texts, tmp, store)
        report["checkpoint_sha256"] = writer["checkpoint_sha256"]
        digest = tree_digest(store)
        for reader in (old, cand):
            copy = tmp / f"store-{reader.role}"
            shutil.copytree(store, copy)
            expect("store", f"copy for the {reader.role} reader", tree_digest(copy), digest)
            name = f"old_writer_{reader.role}_reader"
            report["cases"][name] = {"ok": False}
            report["cases"][name] = {"ok": True, **reopen(reader, texts, tmp, copy, writer)}
        report["ok"] = True
    except Failure as err:
        report["failed"] = err.case
        report["error"] = str(err)
        print(f"FAIL compat: {err}", file=sys.stderr, flush=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print(json.dumps(report, sort_keys=True), flush=True)
    return 0 if report["ok"] else 1


def run_write(args):
    """Writes the old-writer store to --out and prints what a reader must observe."""
    out = Path(args.out).absolute()
    tmp = short_tmpdir()
    try:
        check("write", not out.exists(), f"{out} already exists")
        old = old_tools(args.old)
        texts = program_texts()
        static_identity(old, texts, tmp)
        write_old_store(old, texts, tmp, tmp / "store")
        shutil.copytree(tmp / "store", out)
    except Failure as err:
        print(f"FAIL compat: {err}", file=sys.stderr, flush=True)
        print(json.dumps({"name": NAME, "ok": False, "error": str(err)}, sort_keys=True))
        return 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print(json.dumps({"name": NAME, "ok": True, "store": str(out), "old": old.identity, "written": FIFO["written"],
                      "checkpoint": FIFO["checkpoint"]["file"], "texts": {k: PROGRAMS[k]["source_sha256"] for k in texts}},
                     sort_keys=True))
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("command", nargs="?", default="check", choices=("check", "prepare", "write"))
    parser.add_argument("--old", default=os.environ.get("AGENTLANG_COMPAT_OLD"),
                        help="directory prepared by `run.py prepare` (default $AGENTLANG_COMPAT_OLD)")
    parser.add_argument("--cli", help="candidate CLI (default $AGENTLANG, then this checkout's debug build)")
    parser.add_argument("--host", help="candidate host (default $AGENTLANG_HOST, then runtime/build/agentlang-host)")
    parser.add_argument("--out", help="write: new directory for the old-writer store")
    args = parser.parse_args(argv)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(130))
    try:
        if args.command == "prepare":
            if not args.old:
                fail("prepare", "pass --old DIR (or set AGENTLANG_COMPAT_OLD)")
            return prepare(args.old)
        if args.command == "write":
            if not args.out:
                fail("write", "pass --out DIR")
            return run_write(args)
    except Failure as err:
        print(f"FAIL compat: {err}", file=sys.stderr, flush=True)
        print(json.dumps({"name": NAME, "ok": False, "error": str(err)}, sort_keys=True))
        return 1
    return run_check(args)


if __name__ == "__main__":
    sys.exit(main())
