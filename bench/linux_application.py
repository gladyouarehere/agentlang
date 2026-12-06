#!/usr/bin/env python3
"""Measure the shipped Linux applications against fixed, independently checked outputs."""
import concurrent.futures
from collections import Counter
from contextlib import contextmanager
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import select
import socket
import subprocess
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[1]
TMP = Path(os.environ["E2E_TMP"])
CLI = Path(os.environ["AGENTLANG"])
HOST = Path(os.environ["AGENTLANG_HOST"])
HELPER = TMP / "game-x11"
SAMPLES = 5
FRAMES = 24
ROUNDS = 3
REQUESTS = 8
EDITS = 3
BUDGETS = {
    "game_input_to_present_p95_ms": 50.0,
    "server_throughput_median_requests_s": 100.0,
    "server_request_p95_ms": 100.0,
    "cli_startup_p95_ms": 100.0,
    "word_count_elapsed_p95_ms": 3000.0,
    "word_count_peak_rss_kib": 131072,
    "edit_to_visible_p95_ms": 3000.0,
}


def command(*args):
    p = subprocess.run([str(CLI), "--json", *map(str, args)], capture_output=True, timeout=120)
    if p.returncode:
        raise RuntimeError(f"agentlang {args}: {p.returncode}: {p.stdout!r} {p.stderr!r}")
    reply = json.loads(p.stdout)
    if not reply["ok"]:
        raise RuntimeError(f"agentlang {args}: {reply}")
    return reply["result"]


def rpc(path, method, params=None):
    request = {"v": 1, "id": "perf", "method": method, "params": params or {}}
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as conn:
        conn.settimeout(10)
        conn.connect(str(path))
        conn.sendall(json.dumps(request).encode() + b"\n")
        with conn.makefile("rb") as stream:
            reply = json.loads(stream.readline())
    if not reply["ok"]:
        raise RuntimeError(f"{method}: {reply}")
    return reply["result"]


@contextmanager
def cell(source, *options):
    started = command("run", source, *options, "--detach")
    try:
        yield started
    finally:
        stopped = command("stop", started["id"])
        if not stopped["stopped"]:
            raise RuntimeError(f"host did not stop: {stopped}")


def distribution(values):
    values = sorted(values)
    return {"samples": len(values), "min": values[0], "median": values[len(values) // 2],
            "p95": values[math.ceil(0.95 * len(values)) - 1], "max": values[-1]}


def x11(display, server_pid, *args):
    return subprocess.check_output([str(HELPER), display, str(server_pid), *map(str, args)],
                                   timeout=10).decode().strip()


def measure_game(display, server_pid):
    with cell(ROOT / "examples/grid-runner/game.al", "--paused", "--grant", "window,sound") as game:
        path = game["socket"]
        rpc(path, "tick", {"count": 1})
        try:
            window = x11(display, server_pid, "find")
        except subprocess.CalledProcessError as error:
            state = rpc(path, "state")["value"]
            raise RuntimeError(f"game window not found; display_error={state['display_error']}, "
                               f"closed={state['closed']}, window={state['window']}") from error
        x11(display, server_pid, "pixel", window, 2, 6, "green")
        frames = []
        for i in range(FRAMES + 2):
            key, x, previous = ("Right", 3, 2) if i % 2 == 0 else ("Left", 2, 3)
            start = time.monotonic_ns()
            x11(display, server_pid, "key", window, key)
            deadline = time.monotonic() + 5
            while True:
                rpc(path, "tick", {"count": 1})
                state = rpc(path, "state")["value"]
                if state["input_count"] == i + 1:
                    break
                if state["input_count"] > i + 1 or time.monotonic() >= deadline:
                    raise RuntimeError(f"game did not process exactly one input: {state}")
                time.sleep(0.001)
            if (state["player"], state["score"], state["last_key"], state["display_error"],
                    state["sound_error"], state["closed"]) != (
                    {"x": x, "y": 6}, 0, 79 if key == "Right" else 80, 0, 0, False):
                raise RuntimeError(f"game state differs from the recorded movement: {state}")
            x11(display, server_pid, "pixel", window, x, 6, "green")
            elapsed = (time.monotonic_ns() - start) / 1e6
            x11(display, server_pid, "pixel", window, previous, 6, "black")
            if i >= 2:
                frames.append(elapsed)
        return distribution(frames)


def response(body):
    return (f"HTTP/1.1 200 OK\r\nContent-Length: {len(body)}\r\n"
            "Connection: close\r\n\r\n").encode() + body


def exchange(address, expected):
    start = time.monotonic_ns()
    with socket.create_connection(address, timeout=10) as conn:
        conn.sendall(b"GET / HTTP/1.1\r\nHost: perf\r\n\r\n")
        chunks = []
        while True:
            chunk = conn.recv(4096)
            if not chunk:
                break
            chunks.append(chunk)
    elapsed = (time.monotonic_ns() - start) / 1e6
    actual = b"".join(chunks)
    if actual != expected:
        raise RuntimeError(f"HTTP response differs: {actual!r}")
    return elapsed


def traffic(address, expected):
    barrier = threading.Barrier(2)

    def client():
        barrier.wait(timeout=10)
        return [exchange(address, expected) for _ in range(REQUESTS)]

    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        start = time.monotonic_ns()
        jobs = [pool.submit(client) for _ in range(2)]
        timings = [t for job in jobs for t in job.result()]
        seconds = (time.monotonic_ns() - start) / 1e9
    return len(timings) / seconds, timings


def measure_server():
    with cell(ROOT / "examples/http-server.alproj", "--grant", "poll,tcp") as server:
        path = server["socket"]
        initial = rpc(path, "state")["value"]
        if initial["requests"] != 0 or not 0 < initial["port"] <= 65535:
            raise RuntimeError(f"unexpected initial server state: {initial}")
        address = ("127.0.0.1", initial["port"])
        rates, latencies = [], []
        for i in range(ROUNDS + 1):
            rate, timing = traffic(address, response(b"ok\n"))
            if i:
                rates.append(rate)
                latencies.extend(timing)
        after = rpc(path, "state")["value"]
        count = (ROUNDS + 1) * 2 * REQUESTS
        if (after["requests"], after["accepted"], after["completed"], after["active"]) != (count, count, count, 0):
            raise RuntimeError(f"server did not account for all requests: {after}")

        template = (ROOT / "examples/http-server/handler.al").read_text()
        if template.count("Content-Length: 5") != 1 or template.count(r"live\n") != 1:
            raise RuntimeError("the recorded handler patch changed")
        old = template.replace("Content-Length: 5", "Content-Length: 3").replace(r"live\n", r"ok\n")
        patch = TMP / "handler.al"
        edits = []
        for i in range(EDITS + 1):
            live = i % 2 == 0
            current = rpc(path, "inspect", {"brief": True})
            patch.write_text((template if live else old).replace("{{ir_hash}}", current["ir_hash"]))
            start = time.monotonic_ns()
            result = command("patch", server["id"], patch, "--probation-ticks", "0")
            if result["migrated"]:
                raise RuntimeError(f"handler-only edit unexpectedly migrated state: {result}")
            exchange(address, response(b"live\n" if live else b"ok\n"))
            elapsed = (time.monotonic_ns() - start) / 1e6
            state = rpc(path, "state")["value"]
            if (state["port"], state["listener"]) != (initial["port"], initial["listener"]):
                raise RuntimeError("live edit replaced the server listener")
            os.kill(server["pid"], 0)
            if i:
                edits.append(elapsed)
        return distribution(rates), distribution(latencies), distribution(edits)


def timed_process(args, data=b""):
    with tempfile.TemporaryFile() as stdin, tempfile.TemporaryFile() as stdout, tempfile.TemporaryFile() as stderr:
        stdin.write(data)
        stdin.seek(0)
        start = time.monotonic_ns()
        process = subprocess.Popen(args, stdin=stdin, stdout=stdout, stderr=stderr)
        deadline = time.monotonic() + 60
        while True:
            pid, status, usage = os.wait4(process.pid, os.WNOHANG)
            if pid:
                break
            if time.monotonic() >= deadline:
                process.kill()
                process.wait()
                raise RuntimeError(f"timed command exceeded 60 seconds: {args}")
            time.sleep(0.001)
        elapsed = (time.monotonic_ns() - start) / 1e6
        process.returncode = os.waitstatus_to_exitcode(status)
        stdout.seek(0)
        stderr.seek(0)
        out, err = stdout.read(), stderr.read()
        if process.returncode or err:
            raise RuntimeError(f"timed command failed: {args}: {process.returncode} {out!r} {err!r}")
        return elapsed, usage.ru_maxrss, out


def measure_cli():
    bundle = TMP / "word-count.albundle"
    command("build", ROOT / "examples/word-count/word-count.alproj", "-o", bundle)
    text = "alpha café β delta café\n" * 256
    data = text.encode()
    counts = Counter(text.split())
    expected = "".join(f"{word}\t{counts[word]}\n" for word in sorted(counts)).encode()
    startup, elapsed, rss = [], [], []
    explain = None
    for i in range(SAMPLES + 1):
        t, _, output = timed_process([str(CLI), "--json", "explain", "E_USAGE"])
        reply = json.loads(output)
        if not reply["ok"] or reply["result"]["code"] != "E_USAGE" or (explain is not None and output != explain):
            raise RuntimeError(f"CLI startup result changed: {reply}")
        explain = output
        duration, memory, actual = timed_process([str(CLI), "run", str(bundle), "--"], data)
        if actual != expected:
            raise RuntimeError(f"word-count output differs: {actual!r}")
        if i:
            startup.append(t)
            elapsed.append(duration)
            rss.append(memory)
    return distribution(startup), distribution(elapsed), distribution(rss), {
        "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest(),
        "output_sha256": hashlib.sha256(expected).hexdigest(),
    }


def first_line(*args):
    return subprocess.check_output(args, text=True).splitlines()[0]


def start_process(args, name, processes, **kwargs):
    with (TMP / f"{name}.log").open("wb") as log:
        proc = subprocess.Popen(args, stdout=log, stderr=log, **kwargs)
    processes.append(proc)
    return proc


def wait_socket(path, process):
    deadline = time.monotonic() + 10
    while not path.is_socket():
        if process.poll() is not None or time.monotonic() >= deadline:
            raise RuntimeError(f"provider did not create {path}")
        time.sleep(0.01)


def main():
    available = sorted(os.sched_getaffinity(0))
    cpu = available[0]
    os.sched_setaffinity(0, {cpu})
    cpuinfo = Path("/proc/cpuinfo").read_text()
    model = next(line.split(":", 1)[1].strip() for line in cpuinfo.splitlines() if line.startswith("model name"))
    machine = {"system": platform.platform(), "cpu_model": model, "cpu": cpu,
               "original_affinity": available, "cc": first_line("cc", "--version"),
               "rustc": first_line("rustc", "--version"), "python": platform.python_version(),
               "revision": first_line("git", "-C", str(ROOT), "rev-parse", "HEAD"),
               "cli_sha256": hashlib.sha256(CLI.read_bytes()).hexdigest(),
               "host_sha256": hashlib.sha256(HOST.read_bytes()).hexdigest(),
               "build": "Cargo --release; runtime/providers C17 -O2; generated C17 -O2"}
    processes = []
    try:
        read_fd, write_fd = os.pipe()
        try:
            xvfb = start_process(["Xvfb", "-displayfd", str(write_fd), "-screen", "0", "640x480x24",
                                  "-nolisten", "tcp", "-noreset"], "xvfb", processes, pass_fds=(write_fd,))
            os.close(write_fd)
            write_fd = -1
            deadline = time.monotonic() + 10
            line = b""
            while not line.endswith(b"\n"):
                if len(line) >= 64 or not select.select([read_fd], [], [], max(0, deadline - time.monotonic()))[0]:
                    raise RuntimeError("Xvfb did not select a display")
                chunk = os.read(read_fd, 64 - len(line))
                if not chunk:
                    raise RuntimeError("Xvfb exited before selecting a display")
                line += chunk
            number = line.strip().decode("ascii")
            if not number.isdigit():
                raise RuntimeError(f"invalid Xvfb display: {number!r}")
        finally:
            os.close(read_fd)
            if write_fd >= 0:
                os.close(write_fd)
        display = f":{number}"
        os.environ.update({"DISPLAY": display, "SDL_VIDEODRIVER": "x11", "XAUTHORITY": str(TMP / "Xauthority"),
                           "AGENTLANG_WINDOW_SOCKET": str(TMP / "window.sock"),
                           "AGENTLANG_SOUND_SOCKET": str(TMP / "sound.sock")})
        window = start_process([str(TMP / "agentlang-window")], "window", processes)
        sound = start_process([str(TMP / "agentlang-sound"), "--capture", str(TMP / "sound.pcm")], "sound", processes)
        wait_socket(TMP / "window.sock", window)
        wait_socket(TMP / "sound.sock", sound)
        game = measure_game(display, xvfb.pid)
        throughput, latency, edit = measure_server()
        startup, elapsed, rss, dataset = measure_cli()
    except Exception as error:
        logs = "\n".join(f"{name}: {(TMP / f'{name}.log').read_text(errors='replace')}"
                         for name in ("xvfb", "window", "sound") if (TMP / f"{name}.log").exists())
        raise RuntimeError(f"{error}\n{logs}") from error
    finally:
        for process in reversed(processes):
            if process.poll() is None:
                process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()

    observed = {"game_input_to_present_p95_ms": game["p95"],
                "server_throughput_median_requests_s": throughput["median"],
                "server_request_p95_ms": latency["p95"], "cli_startup_p95_ms": startup["p95"],
                "word_count_elapsed_p95_ms": elapsed["p95"], "word_count_peak_rss_kib": rss["max"],
                "edit_to_visible_p95_ms": edit["p95"]}
    within = {key: (value >= BUDGETS[key] if key == "server_throughput_median_requests_s"
                    else value <= BUDGETS[key]) for key, value in observed.items()}
    print(json.dumps({"machine": machine, "dataset": dataset, "budgets": BUDGETS,
                      "observed": observed, "within_budget": within,
                      "game_input_to_present_ms": game, "server_requests_per_s": throughput,
                      "server_request_ms": latency, "cli_startup_ms": startup,
                      "word_count_elapsed_ms": elapsed, "word_count_peak_rss_kib": rss,
                      "edit_to_visible_ms": edit}, sort_keys=True))


if __name__ == "__main__":
    main()
