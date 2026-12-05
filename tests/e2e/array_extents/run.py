#!/usr/bin/env python3
"""Standalone v0.4 proof: a v0.3 store upgrade and a one-literal FIFO resize in a live cell.

DESIGN.md §§7.3, 7.5, 7.6, 7.8, 10.3 (A53). The store is written by the actual qualified
v0.3.0 release through the public interface of the compatibility runner
(tests/projects/work_queue/compat/run.py `write`); the candidate CLI and host reopen it and
continue on the same process:

  v03_control                the frozen v0.3.0 control (`run.py check`) passes with this candidate
  old_store                  v0.3.0 writes its store: generation 2, wrapped queue, checkpoint
  reopen_v03_store           the candidate restores it; the edited v0.3 code is still active
  adopt_same_layout          `apply` of the four-slot v0.4 project: code only, same state type
                             hash and state, source keeps `.len` and `[0; _]`
  resize_without_migration   the one-literal edit 4 -> 8 without `--migrate` is refused
  resize_wrong_source_hash   a migration bound to the wrong old state type is refused
  resize_trapping_migration  a migration that traps on the wrapped queue leaves gen and state
  resize_failed_probation    the resize with a trapping step is rolled back to gen and state
  resize_success             the canonical migration: old/new type hashes, old modulus on a
                             wrapped full queue, eight-slot source with `.len` and `_`
  snapshot_rollback          explicit `rollback --mode snapshot` restores the four-slot code and
                             state; the resize is then applied again
  fill_drain_reuse           eight slots fill, refuse a ninth job, drain and reuse freed slots
  checkpoint_restart         checkpoint, kill -9 and `--restore` of the resized generation
  inputs_unchanged           every shared fixture and the v0.3 oracle are byte-identical

Every expected FIFO state is in expectations.json, derived by hand; nothing is captured from a
run. Each case prints `PASS array-extents: <name>: ...`; the last line is one JSON object
{"name": "v04-array-extents-standalone", "ok": ..., "cases": {...}, "tools": {...}}. Exit 0 or 1.

Tools: the candidate is $AGENTLANG and $AGENTLANG_HOST (or --cli/--host), else this checkout's
build outputs. The frozen v0.3.0 tools are --old DIR or $AGENTLANG_COMPAT_OLD, prepared once with
`tests/projects/work_queue/compat/run.py prepare --old DIR`. A missing tool is a failure, never a
skip. See README.md.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / "tests/e2e/lib"))
from runtime_cleanup import clean, owned_host  # noqa: E402

NAME = "v04-array-extents-standalone"
COMPAT = ROOT / "tests/projects/work_queue/compat/run.py"
EXTENTS = ROOT / "tests/projects/work_queue/extents"
EXPECT = json.loads((HERE / "expectations.json").read_text(encoding="utf-8"))
X = json.loads((EXTENTS / "expectations.json").read_text(encoding="utf-8"))
V03 = json.loads((COMPAT.parent / "v0.3.0.json").read_text(encoding="utf-8"))
FOUR, EIGHT = X["four"], X["eight"]
WRITTEN = V03["fifo"]["written"]
V03_EDIT = V03["programs"]["edit"]
PROJECT = ROOT / X["project"]
MIGRATION = ROOT / X["migration"]

# Inputs this proof shares with other suites. They must be byte-identical after the run.
SHARED_INPUTS = [EXTENTS, COMPAT.parent, PROJECT.parent, ROOT / "tests/projects/work_queue/expected.al",
                 ROOT / "tests/projects/work_queue/expectations.json", ROOT / "tests/projects/work_queue/oracle.py",
                 HERE / "expectations.json", HERE / "migrate_unwrapped.al", HERE / "migrate_wrong_source.al"]


class Failure(Exception):
    def __init__(self, case, message):
        super().__init__(f"{case}: {message}")
        self.case = case


def fail(case, what, detail=None):
    if detail is not None:
        what = f"{what}: {json.dumps(detail, sort_keys=True, default=str)[:4000]}"
    raise Failure(case, what)


def check(case, cond, what, detail=None):
    if not cond:
        fail(case, what, detail)


def expect(case, what, actual, wanted):
    check(case, json.dumps(actual, sort_keys=True) == json.dumps(wanted, sort_keys=True),
          what, {"actual": actual, "expected": wanted})


def passed(name, detail):
    print(f"PASS array-extents: {name}: {detail}", flush=True)


def file_sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def tree_digest(path):
    path = Path(path)
    if path.is_file():
        return file_sha256(path)
    h = hashlib.sha256()
    for p in sorted(path.rglob("*")):
        if "__pycache__" in p.parts:
            continue
        h.update(p.relative_to(path).as_posix().encode() + b"\0")
        h.update((file_sha256(p) if p.is_file() else "dir").encode() + b"\n")
    return h.hexdigest()


# ---- tools --------------------------------------------------------------------------------------

def executable(case, path, what):
    path = Path(path)
    if not path.is_absolute():
        path = Path.cwd() / path
    check(case, path.is_file() and os.access(path, os.X_OK), f"{what} {path} is not an executable file; "
          "run `make build-compiler` (and `make -C runtime asan` for the sanitizer host)")
    real = path.resolve()
    return {"path": str(path), "realpath": str(real), "sha256": file_sha256(real)}


def select_tools(args):
    cli = args.cli or os.environ.get("AGENTLANG") or ROOT / "compiler/target/debug/agentlang"
    host = args.host or os.environ.get("AGENTLANG_HOST") or ROOT / "runtime/build/agentlang-host"
    return {"cli": executable("tools", cli, "candidate CLI"), "host": executable("tools", host, "candidate host")}


def compat(case, tools, old, *args):
    """Runs the v0.3.0 compatibility runner; returns its final JSON object."""
    env = dict(os.environ, AGENTLANG=tools["cli"]["realpath"], AGENTLANG_HOST=tools["host"]["realpath"])
    env.pop("AGENTLANG_COMPAT_OLD", None)
    proc = subprocess.run([sys.executable, "-B", str(COMPAT), *args, "--old", str(old)],
                          capture_output=True, text=True, env=env, timeout=1800)
    lines = proc.stdout.strip().splitlines()
    try:
        report = json.loads(lines[-1])
    except (IndexError, json.JSONDecodeError):
        fail(case, f"compat runner printed no final JSON object (exit {proc.returncode})",
             {"stdout": proc.stdout[-2000:], "stderr": proc.stderr[-2000:]})
    check(case, proc.returncode == 0 and report.get("ok") is True,
          f"`compat/run.py {' '.join(args)}` failed (exit {proc.returncode})",
          {"report": report, "stderr": proc.stderr[-2000:]})
    return report, [line for line in lines if line.startswith("PASS ")]


# ---- one host -----------------------------------------------------------------------------------

class Cell:
    """A detached candidate host in this run's private runtime directory."""

    def __init__(self, proof):
        self.proof = proof
        self.id = self.pid = None

    def al(self, case, *args, cwd=None):
        """Runs the candidate CLI with --json; returns (exit code, envelope)."""
        env = dict(os.environ, AGENTLANG_HOST=self.proof.tools["host"]["realpath"],
                   AGENTLANG_RUNTIME_DIR=str(self.proof.runtime))
        argv = [self.proof.tools["cli"]["realpath"], "--json", *map(str, args)]
        proc = subprocess.run(argv, capture_output=True, env=env, cwd=cwd or self.proof.tmp, timeout=300)
        try:
            envelope = json.loads(proc.stdout)
        except (json.JSONDecodeError, UnicodeDecodeError):
            fail(case, f"`agentlang {' '.join(map(str, args))}` printed no single JSON object (exit {proc.returncode})",
                 {"stdout": proc.stdout[-2000:].decode(errors="replace"),
                  "stderr": proc.stderr[-2000:].decode(errors="replace")})
        check(case, isinstance(envelope, dict) and isinstance(envelope.get("ok"), bool), "JSON envelope", envelope)
        return proc.returncode, envelope

    def ok(self, case, *args, **kw):
        rc, envelope = self.al(case, *args, **kw)
        check(case, rc == 0 and envelope["ok"] is True, f"`agentlang {' '.join(map(str, args))}` failed (exit {rc})",
              envelope)
        return envelope["result"]

    def refused(self, case, code, exit_code, *args, **kw):
        rc, envelope = self.al(case, *args, **kw)
        got = (envelope.get("error") or {}).get("code")
        check(case, rc == exit_code and envelope["ok"] is False and got == code,
              f"`agentlang {' '.join(map(str, args))}` must fail with {code} (exit {exit_code})",
              {"exit": rc, "envelope": envelope})
        return envelope

    def start(self, case, *args):
        result = self.ok(case, "run", *args, "--paused", "--detach")
        self.id, self.pid = result["id"], result["pid"]
        self.proof.started.add(self.pid)
        exe = Path(f"/proc/{self.pid}/exe")
        check(case, exe.resolve() == Path(self.proof.tools["host"]["realpath"]),
              "the cell runs on the selected candidate host", {"exe": str(exe.resolve()), "pid": self.pid})
        check(case, Path(result["runtime_dir"]) == self.proof.runtime, "the cell runs in this run's runtime", result)
        uid = int(next(l for l in Path(f"/proc/{self.pid}/status").read_text().splitlines()
                       if l.startswith("Uid:")).split()[2])
        check(case, uid == os.geteuid(), "the host runs under this test's effective uid", {"uid": uid})
        self.proof.observed.append({"case": case, "pid": self.pid, "exe": str(exe.resolve()), "euid": uid,
                                    "cell_name": result.get("cell_name"), "ir_hash": result.get("ir_hash")})
        return result

    def call(self, case, entry, *args):
        return self.ok(case, "call", self.id, entry, *[json.dumps(a) for a in args])["value"]

    def state(self, case, pin):
        result = self.ok(case, "state", self.id)
        expect(case, "state type hash", result["type_hash"], pin["state_type_hash"])
        return result["value"]

    def inspect(self, case):
        return self.ok(case, "inspect", self.id, "--brief")

    def history(self, case):
        return self.ok(case, "history", self.id)["entries"]

    def source(self, case):
        return self.ok(case, "source", self.id)

    def fingerprint(self, case, pin):
        live = self.inspect(case)
        return {"generation": live["generation"], "ir_hash": live["ir_hash"], "tick": live["tick"],
                "status": live["status"], "last_fault": live["last_fault"],
                "state_type_hash": live["state_type_hash"], "state": self.state(case, pin),
                "history": self.history(case)}

    def steps(self, case, steps, pin):
        for step in steps:
            if "state" in step:
                consistent(case, step, pin["capacity"])
                expect(case, "state", self.state(case, pin), step["state"])
            else:
                expect(case, f"call {step['call']}({', '.join(map(json.dumps, step['args']))})",
                       self.call(case, step["call"], *step["args"]), step["value"])

    def stop(self, case):
        result = self.ok(case, "stop", self.id)
        check(case, result.get("stopped") is True, "stop", result)
        wait_gone(case, self.pid)
        self.id = None

    def kill9(self, case):
        with owned_host(self.pid, self.proof.runtime) as fd:
            check(case, fd is not None, "the forced restart targets this run's own host", {"pid": self.pid})
            signal.pidfd_send_signal(fd, signal.SIGKILL)
        wait_gone(case, self.pid)
        self.id = None


def wait_gone(case, pid):
    deadline = time.monotonic() + 10
    while True:
        try:
            os.kill(pid, 0)
            gone = Path(f"/proc/{pid}/stat").read_text().split(") ", 1)[1][0] == "Z"
        except (ProcessLookupError, FileNotFoundError):
            gone = True
        if gone:
            return
        check(case, time.monotonic() < deadline, f"process {pid} is still running")
        time.sleep(0.05)


def consistent(case, step, capacity):
    """The hand-written order and free count agree with the hand-written full state."""
    s, order = step["state"], step["order"]
    items, head, n = s["items"], s["head"], s["len"]
    window = [(head + i) % capacity for i in range(n)]
    good = (len(items) == capacity and head < capacity and n <= capacity
            and [items[i] for i in window] == order
            and all(items[i] == 0 for i in range(capacity) if i not in window)
            and step["free"] == capacity - n)
    check(case, good, "expectations: state, order and free slots agree", step)


# ---- programs -----------------------------------------------------------------------------------

def replace_once(case, text, old, new):
    check(case, text.count(old) == 1, f"{old!r} occurs exactly once", text.count(old))
    return text.replace(old, new)


def project_copy(case, tmp, name, edits):
    """A private copy of the v0.4 project with `edits` = [(member, old, new)] applied."""
    copy = tmp / name
    shutil.copytree(PROJECT.parent, copy)
    for member, old, new in edits:
        path = copy / member
        path.write_text(replace_once(case, path.read_text(encoding="utf-8"), old, new), encoding="utf-8")
    return copy / PROJECT.name


def changed_lines(a, b):
    """(member, before, after) for every changed line of two project copies."""
    out = []
    for member in json.loads(a.read_text(encoding="utf-8"))["sources"]:
        before = (a.parent / member).read_text(encoding="utf-8").splitlines()
        after = (b.parent / member).read_text(encoding="utf-8").splitlines()
        if len(before) != len(after):
            out.append((member, f"{len(before)} lines", f"{len(after)} lines"))
        out += [(member, x, y) for x, y in zip(before, after) if x != y]
    return out


INT_LITERAL = re.compile(r"(?<![\w#])(\d+)(?:[iu](?:8|16|32|64|size))?(?![\w.])")


def source_checks(case, text, capacity):
    """The running canonical source keeps the extent reads and the contextual repeat."""
    for needle in ("state.items.len", "q.items.len", "[0; _]"):
        check(case, needle in text, f"running source keeps `{needle}`")
    check(case, f"[0; {capacity}]" not in text, f"`_` was not turned into the literal {capacity}")
    others = [(int(m.group(1)), line.strip()) for line in text.splitlines()
              for m in INT_LITERAL.finditer(line.split("//", 1)[0]) if int(m.group(1)) not in (0, 1)]
    expect(case, "the only capacity literal in the running source", others,
           [(capacity, f"items: [i64; {capacity}],")])


# ---- the proof ----------------------------------------------------------------------------------

class Proof:
    def __init__(self, tools, old, tmp):
        self.tools, self.old, self.tmp = tools, old, tmp
        self.runtime = tmp / "rt"
        self.runtime.mkdir(mode=0o700)
        self.store = tmp / "store"
        self.started = set()
        self.observed = []
        self.cases = {}
        self.cell = Cell(self)
        self.p4 = project_copy("setup", tmp, "p4", [])
        edit = X["capacity_edit"]
        self.p8 = project_copy("setup", tmp, "p8", [(edit["member"], edit["old"] + "\n", edit["new"] + "\n")])
        trap = EXPECT["probation_trap_edit"]
        self.p8_trap = project_copy("setup", tmp, "p8trap", [(edit["member"], edit["old"] + "\n", edit["new"] + "\n"),
                                                              (trap["member"], trap["old"], trap["new"])])
        self.texts = {cap: (EXTENTS / X[cap]["program"]).read_text(encoding="utf-8") for cap in ("four", "eight")}
        self.gen = None

    def case(self, name, fn):
        self.cases[name] = {"ok": False}
        detail, info = fn(name)
        self.cases[name] = {"ok": True, **(info or {})}
        passed(name, detail)

    def head(self):
        return (self.store / "HEAD").read_text(encoding="ascii")

    def journal(self):
        return (self.store / "journal.ndjson").read_bytes()

    # -- v0.3 --

    def v03_control(self, case):
        report, lines = compat(case, self.tools, self.old, "check")
        expect(case, "control cases", sorted(report["cases"]), ["old_writer_candidate_reader", "old_writer_old_reader"])
        check(case, all(c["ok"] for c in report["cases"].values()), "both control cases pass", report["cases"])
        expect(case, "the control used this candidate host", report["candidate"]["host_sha256"],
               self.tools["host"]["sha256"])
        self.old_identity = report["old"]
        return (f"{len(lines)} PASS lines; old v0.3.0 {report['old']['commit'][:12]}, candidate generated C "
                f"{report['static']['candidate']['generated_c']}"), {"old": report["old"]}

    def old_store(self, case):
        report, _ = compat(case, self.tools, self.old, "write", "--out", str(self.store))
        expect(case, "old writer observation", report["written"], WRITTEN)
        expect(case, "old tools", report["old"]["host_sha256"], self.old_identity["host_sha256"])
        ckpt = self.store / "checkpoints" / V03["fifo"]["checkpoint"]["file"]
        expect(case, "old checkpoint bytes", file_sha256(ckpt), V03["profile"]["checkpoint_sha256"])
        expect(case, "store HEAD", self.head(), f"{WRITTEN['commit_id']}\n")
        return (f"v0.3.0 wrote gen {WRITTEN['generation']} commit {WRITTEN['commit_id']}, queue "
                f"{WRITTEN['state']['items']} head {WRITTEN['state']['head']}"), None

    def reopen_v03_store(self, case):
        c = self.cell
        st = c.start(case, X["cell"], "--store", self.store, "--restore")["store"]
        got = {k: st.get(k) for k in ("new", "restored", "gen", "commit_id", "replayed", "skipped_exec")}
        expect(case, "restored from the v0.3.0 checkpoint", got,
               {"new": False, "restored": True, "gen": WRITTEN["generation"], "commit_id": WRITTEN["commit_id"],
                "replayed": [], "skipped_exec": []})
        live = c.source(case)
        expect(case, "running ir_hash is the edited v0.3 program", live["ir_hash"], V03_EDIT["ir_hash"])
        expect(case, "running source digest", hashlib.sha256(live["text"].encode()).hexdigest(),
               V03_EDIT["source_sha256"])
        brief = c.inspect(case)
        expect(case, "state type hash", brief["state_type_hash"], V03_EDIT["state_type_hash"])
        c.steps(case, EXPECT["reopened"], FOUR)
        self.gen = brief["generation"]
        return f"candidate restored gen {self.gen}; the edited v0.3 code still refuses -7", None

    # -- adoption --

    def adopt_same_layout(self, case):
        c = self.cell
        head = self.head()
        before = c.state(case, FOUR)
        check(case, V03_EDIT["state_type_hash"] == FOUR["state_type_hash"],
              "the v0.3 programs and the four-slot v0.4 program declare the same state type")
        result = c.ok(case, "apply", c.id, self.p4, "--base", V03_EDIT["ir_hash"], "--probation-ticks", "0")
        got = {k: result.get(k) for k in ("migrated", "new_gen", "ir_hash", "state_type_hash")}
        expect(case, "code-only adoption", got, {"migrated": False, "new_gen": self.gen + 1,
                                                 "ir_hash": FOUR["ir_hash"], "state_type_hash": FOUR["state_type_hash"]})
        self.gen += 1
        expect(case, "adoption keeps the state", c.state(case, FOUR), before)
        live = c.source(case)
        expect(case, "running ir_hash", live["ir_hash"], FOUR["ir_hash"])
        expect(case, "running source is four.al", live["text"], self.texts["four"])
        source_checks(case, live["text"], 4)
        check(case, self.head() != head, "the adoption is a durable commit")
        c.steps(case, EXPECT["adopted"], FOUR)
        return (f"gen {self.gen} runs {FOUR['ir_hash'][:12]} with the v0.3 state type "
                f"{FOUR['state_type_hash'][:12]}; -7 accepted, wrapped queue full"), {"gen": self.gen}

    # -- refused resizes --

    def unchanged(self, case, before, head, journal=None):
        after = self.cell.fingerprint(case, FOUR)
        for key in ("generation", "ir_hash", "state_type_hash", "status", "state"):
            expect(case, f"{key} unchanged", after[key], before[key])
        expect(case, "state is the four-slot queue", after["state"], EXPECT["unchanged_four"])
        expect(case, "store HEAD unchanged", self.head(), head)
        if journal is not None:
            expect(case, "journal unchanged", self.journal() == journal, True)
        check(case, self.cell.source(case)["text"] == self.texts["four"], "the four-slot source still runs")
        return after

    def resize_without_migration(self, case):
        edit = X["capacity_edit"]
        expect(case, "the resize is a one-line edit of the whole project", changed_lines(self.p4, self.p8),
               [(edit["member"], edit["old"], edit["new"])])
        c = self.cell
        before, head, journal = c.fingerprint(case, FOUR), self.head(), self.journal()
        env = c.refused(case, "E_MIGRATE_UNDERIVABLE", 1, "apply", c.id, self.p8, "--base", FOUR["ir_hash"],
                        "--probation-ticks", "0")
        check(case, any(f"migrate QueueState#{FOUR['state_type_hash']} -> QueueState" in f.get("replacement", "")
                        for d in env.get("diagnostics", []) for f in d.get("fixes", [])),
              "the refusal offers a migration skeleton bound to the four-slot state type", env.get("diagnostics"))
        self.unchanged(case, before, head, journal)
        expect(case, "no history entry", c.history(case), before["history"])
        return "E_MIGRATE_UNDERIVABLE; nothing sent, journal byte-identical", None

    def resize_wrong_source_hash(self, case):
        c = self.cell
        before, head, journal = c.fingerprint(case, FOUR), self.head(), self.journal()
        # DESIGN.md §4.9: `old` names the base program's type of that name by its exact hash.
        c.refused(case, "E_PATCH_HASH_MISMATCH", 1, "apply", c.id, self.p8, "--base", FOUR["ir_hash"], "--migrate",
                  HERE / "migrate_wrong_source.al", "--probation-ticks", "0")
        self.unchanged(case, before, head, journal)
        expect(case, "no history entry", c.history(case), before["history"])
        return "E_PATCH_HASH_MISMATCH (exit 1); nothing sent, journal byte-identical", None

    def resize_trapping_migration(self, case):
        c = self.cell
        before, head = c.fingerprint(case, FOUR), self.head()
        env = c.refused(case, "E_MIGRATION_TRAP", 4, "apply", c.id, self.p8, "--base", FOUR["ir_hash"], "--migrate",
                        HERE / "migrate_unwrapped.al", "--probation-ticks", "0")
        expect(case, "rolled_back", env["error"].get("details", {}).get("rolled_back"), False)
        after = self.unchanged(case, before, head)
        last = after["history"][-1]
        check(case, len(after["history"]) == len(before["history"]) + 1 and last["status"] == "rejected"
              and last["gen"] is None, "the refused patch is recorded as rejected without a generation", last)
        trap = env["error"]["details"].get("fault", {}).get("trap")
        expect(case, "the migration trapped on the out-of-range old slot", trap, "TRAP_INDEX_OOB")
        return f"E_MIGRATION_TRAP ({trap}) on the wrapped queue; gen {self.gen} and state kept", {"trap": trap}

    def resize_failed_probation(self, case):
        c = self.cell
        before, head = c.fingerprint(case, FOUR), self.head()
        env = c.refused(case, "E_PROBATION_TRAP", 4, "apply", c.id, self.p8_trap, "--base", FOUR["ir_hash"],
                        "--migrate", MIGRATION, "--probation-ticks", "1")
        details = env["error"].get("details", {})
        expect(case, "rolled_back", details.get("rolled_back"), True)
        expect(case, "the probation step trapped", details.get("fault", {}).get("trap"), "TRAP_INDEX_OOB")
        after = self.unchanged(case, before, head)
        last = after["history"][-1]
        check(case, last["status"] == "rolled_back" and isinstance(last["gen"], int) and last["gen"] > self.gen,
              "the attempt is recorded as rolled_back under a consumed generation number", last)
        self.burnt = last["gen"]
        return f"E_PROBATION_TRAP rolled back gen {last['gen']}; gen {self.gen} and state kept", {"burnt_gen": last["gen"]}

    # -- resize --

    def apply_resize(self, case):
        c = self.cell
        head = self.head()
        old_gen = self.gen
        result = c.ok(case, "apply", c.id, self.p8, "--base", FOUR["ir_hash"], "--migrate", MIGRATION,
                      "--probation-ticks", "0")
        got = {k: result.get(k) for k in ("migrated", "ir_hash", "state_type_hash")}
        expect(case, "migrating resize", got, {"migrated": True, "ir_hash": EIGHT["ir_hash"],
                                               "state_type_hash": EIGHT["state_type_hash"]})
        mig = result.get("migration") or {}
        expect(case, "migration binds the old and new state types",
               {k: mig.get(k) for k in ("from_state_hash", "to_state_hash")},
               {"from_state_hash": FOUR["state_type_hash"], "to_state_hash": EIGHT["state_type_hash"]})
        check(case, result["new_gen"] > old_gen, "a new generation", result)
        self.gen = result["new_gen"]
        check(case, self.head() != head, "the resize is a durable commit")
        brief = c.inspect(case)
        expect(case, "live generation and state type", {k: brief[k] for k in ("generation", "state_type_hash")},
               {"generation": self.gen, "state_type_hash": EIGHT["state_type_hash"]})
        live = c.source(case)
        expect(case, "running ir_hash", live["ir_hash"], EIGHT["ir_hash"])
        expect(case, "running source is eight.al", live["text"], self.texts["eight"])
        source_checks(case, live["text"], 8)
        hist = c.history(case)
        commit = next(e for e in reversed(hist) if e.get("gen") == self.gen)
        parent = next(e for e in reversed(hist) if e.get("gen") == commit["parent_gen"])
        expect(case, "history: old and new state type hashes",
               {"parent": parent["state_type_hash"], "commit": commit["state_type_hash"], "status": commit["status"]},
               {"parent": FOUR["state_type_hash"], "commit": EIGHT["state_type_hash"], "status": "active"})
        c.steps(case, EXPECT["resized"], EIGHT)
        return old_gen

    def resize_success(self, case):
        old_gen = self.apply_resize(case)
        self.cell.steps(case, EXPECT["before_rollback"], EIGHT)
        return (f"gen {old_gen} -> {self.gen}: {FOUR['state_type_hash'][:12]} -> {EIGHT['state_type_hash'][:12]}, "
                f"wrapped [55, 66, -7, 44] head 3 -> [44, 55, 66, -7, ...] head 0"), {"gen": self.gen}

    def snapshot_rollback(self, case):
        c = self.cell
        resized = self.gen
        result = c.ok(case, "rollback", c.id, "--mode", "snapshot")
        expect(case, "rollback mode", result.get("mode"), "snapshot")
        check(case, result["new_gen"] > resized and isinstance(result.get("discarded_ticks"), int),
              "the rollback is a new generation and reports discarded ticks", result)
        self.gen = result["new_gen"]
        brief = c.inspect(case)
        expect(case, "four-slot code and state type", {k: brief[k] for k in ("generation", "ir_hash", "state_type_hash")},
               {"generation": self.gen, "ir_hash": FOUR["ir_hash"], "state_type_hash": FOUR["state_type_hash"]})
        expect(case, "running source is four.al", c.source(case)["text"], self.texts["four"])
        c.steps(case, EXPECT["rolled_back"], FOUR)
        rolled = self.gen
        self.apply_resize(case)
        return (f"gen {resized} -> {rolled} restored the pre-resize snapshot (job 88 discarded); "
                f"resized again at gen {self.gen}"), {"rollback_gen": rolled, "gen": self.gen}

    def fill_drain_reuse(self, case):
        self.cell.steps(case, EXPECT["fill_drain_reuse"], EIGHT)
        return "eight jobs queued, the ninth refused, two drained, freed slots 0 and 1 reused", None

    def checkpoint_restart(self, case):
        c = self.cell
        ckpt = c.ok(case, "checkpoint", c.id)
        check(case, Path(ckpt["path"]).is_file() and Path(ckpt["path"]).parent == self.store / "checkpoints",
              "checkpoint written to this store", ckpt)
        before = c.fingerprint(case, EIGHT)
        old_pid = c.pid
        c.kill9(case)
        st = c.start(case, X["cell"], "--store", self.store, "--restore")["store"]
        got = {k: st.get(k) for k in ("new", "restored", "gen", "replayed", "skipped_exec")}
        expect(case, "restored from the checkpoint", got,
               {"new": False, "restored": True, "gen": self.gen, "replayed": [], "skipped_exec": []})
        expect(case, "restored checkpoint", st["checkpoint"]["path"], ckpt["path"])
        check(case, c.pid != old_pid, "a new host process")
        after = c.fingerprint(case, EIGHT)
        expect(case, "generation, program, tick, state and history survive kill -9", after, before)
        live = c.source(case)
        expect(case, "running source is eight.al", live["text"], self.texts["eight"])
        source_checks(case, live["text"], 8)
        c.steps(case, EXPECT["after_restart"], EIGHT)
        restored_pid = c.pid
        final = c.inspect(case)
        check(case, final["last_fault"] is None and final["status"] == "paused" and final["generation"] == self.gen,
              "no fault and no new generation after the restart", final)
        c.stop(case)
        return (f"checkpoint {Path(ckpt['path']).name} at gen {self.gen}, kill -9 pid {old_pid}, restored on pid "
                f"{restored_pid}; drained in FIFO order, slot 2 reused"), {"checkpoint": Path(ckpt["path"]).name}


def short_tmpdir():
    # Socket paths must stay below UNIX_PATH_MAX (108 bytes).
    path = os.path.abspath(tempfile.mkdtemp(prefix="al-ext."))
    if len(path) > 40:
        os.rmdir(path)
        path = tempfile.mkdtemp(prefix="al-ext.", dir="/tmp")
    return Path(path)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--old", default=os.environ.get("AGENTLANG_COMPAT_OLD"),
                        help="v0.3.0 tools prepared by compat/run.py prepare (default $AGENTLANG_COMPAT_OLD)")
    parser.add_argument("--cli", help="candidate CLI (default $AGENTLANG, then compiler/target/debug/agentlang)")
    parser.add_argument("--host", help="candidate host (default $AGENTLANG_HOST, then runtime/build/agentlang-host)")
    args = parser.parse_args(argv)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(130))
    report = {"name": NAME, "ok": False, "cases": {}}
    digests = {str(p.relative_to(ROOT)): tree_digest(p) for p in SHARED_INPUTS}
    tmp = proof = None
    try:
        if not args.old:
            fail("tools", "no frozen v0.3.0 tools selected: pass --old DIR or set AGENTLANG_COMPAT_OLD (prepare it "
                          "once with `python3 -B tests/projects/work_queue/compat/run.py prepare --old DIR`)")
        tools = select_tools(args)
        report["tools"] = {**tools, "old": str(Path(args.old).absolute())}
        passed("tools", f"cli {tools['cli']['realpath']} ({tools['cli']['sha256'][:12]}), host "
                        f"{tools['host']['realpath']} ({tools['host']['sha256'][:12]})")
        tmp = short_tmpdir()
        proof = Proof(tools, Path(args.old).absolute(), tmp)
        report["cases"] = proof.cases
        for name in ("v03_control", "old_store", "reopen_v03_store", "adopt_same_layout", "resize_without_migration",
                     "resize_wrong_source_hash", "resize_trapping_migration", "resize_failed_probation",
                     "resize_success", "snapshot_rollback", "fill_drain_reuse", "checkpoint_restart"):
            proof.case(name, getattr(proof, name))

        def inputs_unchanged(case):
            after = {str(p.relative_to(ROOT)): tree_digest(p) for p in SHARED_INPUTS}
            changed = [k for k in digests if digests[k] != after[k]]
            check(case, not changed, "shared inputs changed during the run", changed)
            return f"{len(digests)} shared inputs byte-identical", None

        proof.case("inputs_unchanged", inputs_unchanged)
        report["observed"] = proof.observed
        report["ok"] = True
    except Failure as err:
        report["failed"] = err.case
        report["error"] = str(err)
        print(f"FAIL array-extents: {err}", file=sys.stderr, flush=True)
    finally:
        if proof is not None:
            report["observed"] = proof.observed
            clean(proof.tools["cli"]["realpath"], proof.runtime)
        if tmp is not None:
            shutil.rmtree(tmp, ignore_errors=True)
    print(json.dumps(report, sort_keys=True), flush=True)
    return 0 if report["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
