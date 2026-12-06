#!/usr/bin/env python3
"""Time complete, oracle-checked AWFY kernels on one Linux CPU."""
import argparse
import hashlib
import json
import os
import platform
import statistics
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "bench/steady"))
import steady

UPSTREAM = "715573ac44d59a449eea593ceb3709fcb6b0cbf1"
# Size, upstream verification result, complete benchmark invocations per sample.
CASES = {"sieve": (5000, 669, 256), "queens": (8, 1, 32), "mandelbrot": (130, 232154, 8)}
LANGUAGES = ["agentlang", "C++", "Rust", "Python"]
WARMUP = 3


def output(*args, **kwargs):
    return subprocess.check_output(args, text=True, **kwargs).strip()


def python_sample(upstream, name):
    from importlib import import_module
    sys.path.insert(0, str(upstream / "benchmarks/Python"))
    size, _, steps = CASES[name]
    obj = getattr(import_module(name), name.title())()
    # Mandelbrot's generic benchmark() is a stub. This is the kernel its own verifier calls.
    kernel = (lambda: obj._mandelbrot(size)) if name == "mandelbrot" else obj.benchmark
    before = kernel()
    for _ in range(WARMUP):
        kernel()
    start = time.perf_counter_ns()
    for _ in range(steps):
        after = kernel()
    elapsed = time.perf_counter_ns() - start
    return {"result": int(before), "result_final": int(after), "ns_per_step": [elapsed / steps]}


def build(out, upstream, cli):
    include = ROOT / "runtime/include"
    host = out / "bench_host"
    sources = [ROOT / "runtime/src" / (src + ".c") for src in steady.HOST_SOURCES]
    providers = [ROOT / "providers" / src for src in steady.PROVIDER_SOURCES]
    output("gcc", *steady.HOST_FLAGS, "-I", include, "-I", ROOT / "bench/ref",
           ROOT / "bench/harness/bench_host.c", *sources, *providers, "-o", host, "-pthread", "-ldl", "-lm")
    commands, artifacts = {}, {}
    for name, (size, expected, steps) in CASES.items():
        bundle = out / (name + ".albundle")
        output(cli, "--json", "build", HERE / (name + ".al"), "-o", bundle, env={**os.environ, "CC": "gcc"})
        manifest = json.loads((bundle / "manifest.json").read_text())
        artifacts[name] = {k: manifest[k] for k in ("ir_hash", "bundle_hash", "compiler_version", "build")}
        native = {"agentlang": ("step", bundle / manifest["binary"])}
        rust = out / (name + "-kernel.so")
        output("rustc", "--edition=2024", "-C", "opt-level=2", "--crate-type=cdylib", HERE / (name + ".rs"), "-o", rust)
        for language in ("C++", "Rust"):
            so = out / (name + ("-cpp.so" if language == "C++" else "-rust.so"))
            flags = (["-DAWFY_" + name.upper()] if language == "C++" else
                     ["-DAWFY_RUST", "-L", str(out), "-l:" + rust.name, "-Wl,-rpath,$ORIGIN"])
            output("g++", "-std=c++17", "-O2", "-ffp-contract=off", "-fPIC", "-shared",
                   "-I", ROOT / "bench/ref", "-I", upstream / "benchmarks/C++/src",
                   "-DAWFY_SIZE=" + str(size), "-DAWFY_EXPECTED=" + str(expected),
                   HERE / "reference.cpp", *flags, "-o", so)
            native[language] = ("ref", so)
        commands[name] = {language: [host, mode, so, "--steps", str(steps), "--samples", "1",
                                     "--warmup", str(WARMUP), "--validate", "1"]
                          for language, (mode, so) in native.items()}
        commands[name]["Python"] = [sys.executable, "-IB", __file__, "--python-sample", str(upstream), name]
    return commands, artifacts


def conditions(cpu):
    data = steady.guard_conditions(cpu)
    data.pop("operator_confirmed")
    profile = Path("/sys/firmware/acpi/platform_profile")
    data["platform_profile"] = profile.read_text().strip() if profile.is_file() else None
    return data


def run():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("upstream", type=Path, help="local Are We Fast Yet? checkout")
    p.add_argument("--agentlang", type=Path, default=ROOT / "compiler/target/release/agentlang")
    p.add_argument("--cpu", type=int, default=min(os.sched_getaffinity(0)))
    p.add_argument("--rounds", type=int, default=8)
    args = p.parse_args()
    if args.rounds < 4 or args.rounds % 4:
        p.error("--rounds must be a positive multiple of four for balanced ordering")
    affinity = sorted(os.sched_getaffinity(0))
    if args.cpu not in affinity:
        p.error(f"CPU {args.cpu} is outside the available set {affinity}")
    upstream = args.upstream.resolve()
    if output("git", "-C", upstream, "rev-parse", "HEAD") != UPSTREAM:
        p.error("checkout must be at " + UPSTREAM)
    source_dirs = ["benchmarks/C++/src", "benchmarks/Python"]
    if output("git", "-C", upstream, "status", "--porcelain", "--", *source_dirs):
        p.error("upstream source directories have local changes")

    data = {"upstream": UPSTREAM, "project_revision": output("git", "-C", ROOT, "rev-parse", "HEAD"),
            "started_utc": datetime.now(timezone.utc).isoformat(), "kernel": platform.release(),
            "initial_affinity": affinity, "rounds": args.rounds, "warmup": WARMUP, "validation_steps": 1,
            "tools": {name: output(name, "--version").splitlines()[0] for name in ("gcc", "g++", "rustc")},
            "python": platform.python_implementation() + " " + platform.python_version(),
            "sha256": {f.name: hashlib.sha256(f.read_bytes()).hexdigest() for f in sorted(HERE.iterdir())
                       if f.suffix in (".rs", ".al", ".cpp", ".py")}, "workloads": {}}
    with tempfile.TemporaryDirectory(prefix="al-awfy-") as tmp:
        commands, data["bundles"] = build(Path(tmp), upstream, args.agentlang.resolve())
        os.sched_setaffinity(0, {args.cpu})
        data["conditions_before"] = conditions(args.cpu)
        for name, (size, expected, steps) in CASES.items():
            samples = {lang: [] for lang in LANGUAGES}
            orders = []
            for i in range(args.rounds):
                order = LANGUAGES if (i // 4) % 2 == 0 else LANGUAGES[::-1]
                order = order[i % 4:] + order[:i % 4]
                orders.append(order)
                for lang in order:
                    sample = json.loads(output(*commands[name][lang]))
                    if sample.get("result") != expected or sample.get("result_final") != expected:
                        raise ValueError(f"{name} {lang}: expected {expected}, got {sample}")
                    samples[lang].append(sample["ns_per_step"][0])
            data["workloads"][name] = {"size": size, "expected": expected, "steps_per_sample": steps,
                                       "order": orders, "ns_per_invocation": samples,
                                       "median_ns": {lang: statistics.median(xs) for lang, xs in samples.items()}}
        data["conditions_after"] = conditions(args.cpu)
        if data["conditions_before"] != data["conditions_after"]:
            raise RuntimeError("machine settings changed during the timed runs")
    data["finished_utc"] = datetime.now(timezone.utc).isoformat()
    print(json.dumps(data, indent=2, sort_keys=True))


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "--python-sample":
        print(json.dumps(python_sample(Path(sys.argv[2]), sys.argv[3])))
    else:
        run()
