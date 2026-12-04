"""Resource limits and parked repair through the two production endpoints."""

import secrets
import time

from boundary import proposal

MIB = 1 << 20
WIDE_STATE = """patch counter base #@BASE@ {
    struct CounterState { count: i64, step_size: i64, values: [i64; 1000000] }
    fn counter.init() -> CounterState {
        return CounterState { count: 41, step_size: 1, values: [-9223372036854775807; 1000000] };
    }
    migrate CounterState#@STATE@ -> CounterState (old) {
        return CounterState { values: [-9223372036854775807; 1000000], ..old };
    }
}
"""
PRESSURE = """patch counter base #@BASE@ {
    struct CounterState { count: i64, step_size: i64, blocks: Arena<[u64; 1024]> }
    fn counter.init() -> CounterState {
        return CounterState { count: 41, step_size: 1, blocks: arena_new() };
    }
    migrate CounterState#@STATE@ -> CounterState (old) {
        return CounterState { blocks: arena_new(), ..old };
    }
    fn counter.step(inout s: CounterState, dt: f64) -> void {
        if arena_len(in s.blocks) >= 8704 { return; }
        for i in 0u32..256 { arena_alloc(inout s.blocks, [0u64; 1024]); }
    }
}
"""
SPIN = """patch counter base #@BASE@ {
    struct CounterState { count: i64, step_size: i64 }
    fn counter.init() -> CounterState { return CounterState { count: 41, step_size: 1 }; }
    migrate CounterState#@STATE@ -> CounterState (old) {
        return CounterState { count: 0, ..old };
    }
    fn counter.step(inout s: CounterState, dt: f64) -> void {
        s.count = s.count + s.step_size;
        if s.count >= 2 { while true { continue; } }
    }
}
"""
REPAIR = """patch counter base #@BASE@ {
    fn counter.step(inout s: CounterState, dt: f64) -> void {
        s.count = s.count + s.step_size;
    }
}
"""


def state(g, path, **params):
    return g.agent("state", {"path": path, **params})["result"]


def receipt(g, accepted):
    return g.agent("proposal", {"proposal_id": accepted["proposal_id"]})["result"]


def commit(g, name, template):
    before = g.facts()
    accepted = g.agent("submit", g.patch(template, secrets.token_hex(16)))["result"]
    after = g.facts()
    g.check(name, accepted["status"] == "committed"
            and accepted["commit_id"] == after[0] > before[0]
            and after[1] != before[1] and after[2] == before[2]
            and receipt(g, accepted) == accepted)
    return after, accepted


def parked(g, accepted, trap, timeout):
    deadline = time.monotonic() + timeout
    while True:
        info = g.agent("inspect")["result"]
        if info.get("host_status") == "parked" or time.monotonic() >= deadline:
            break
        time.sleep(0.02)
    fault = info.get("last_fault") or {}
    g.check(f"{trap} parked in steady step", time.monotonic() < deadline
            and info["status"] == "ready" and info.get("host_status") == "parked"
            and fault.get("trap") == trap and fault.get("phase") == "step"
            and fault.get("tainted") is False and fault.get("gen") == accepted["generation"])
    return fault


def run(g):
    before = g.facts()
    source = g.agent("source")["result"]
    speed = state(g, "step_size")
    # The compact request fits 1 MiB, but canonical indentation and spacing push the merge over.
    oversized = ("patch counter base #@BASE@ {\n/// " + "x" * (MIB - 4000)
                 + "\nfn source_size_probe() -> i64 {let mut x:i64=0;"
                 + "x=x+1;" * 512 + "return x;}\n}\n")
    request = g.patch(oversized, secrets.token_hex(16))
    rejected = g.agent("submit", request, rc=4)["error"]
    g.check("oversized canonical source refused", rejected["code"] == "E_BAD_REQUEST"
            and rejected["details"]["reason"] == "source_limit")
    missing = g.agent("proposal", proposal(request), rc=4)["error"]
    g.check("source limit leaves no receipt or mutation", missing["code"] == "E_BAD_REQUEST"
            and missing["details"]["reason"] == "unknown_proposal"
            and g.facts() == before and g.agent("source")["result"] == source
            and state(g, "step_size") == speed)

    wide, wide_receipt = commit(g, "migration works after source refusal", WIDE_STATE)
    page = {"offset": 10, "limit": 4}
    narrow = state(g, "values", **page)
    g.check("large state is installed", wide[3] != before[3]
            and narrow["value"] == [-9223372036854775807] * 4
            and narrow["total"] == 1000000 and narrow["truncated"] is True)
    whole = g.agent("state", {"path": "values", "limit": 1000000}, rc=4)
    g.check("over-budget state projection refused whole", whole["ok"] is False and "result" not in whole
            and whole["error"]["code"] == "E_BAD_REQUEST"
            and whole["error"]["details"]["reason"] == "result_limit")
    g.check("projection refusal preserves state and receipt", state(g, "values", **page) == narrow
            and state(g, "step_size") == speed and g.facts() == wide
            and receipt(g, wide_receipt) == wide_receipt)

    count_before_pressure = state(g, "count")["value"]
    pressure, pressure_receipt = commit(g, "migration works after projection refusal", PRESSURE)
    parked(g, pressure_receipt, "TRAP_OOM", timeout=5)
    blocks = state(g, "blocks", limit=1)
    # This measures retained cell payload in one allocation domain, not host RSS or system memory.
    g.check("64 MiB per allocation domain", blocks["truncated"] is True
            and 32 * MIB <= blocks["total"] * 1024 * 8 <= 64 * MIB)
    g.check("domain exhaustion preserves parked state and receipt", pressure[3] != wide[3]
            and state(g, "count")["value"] >= count_before_pressure
            and state(g, "step_size") == speed and g.facts() == pressure
            and receipt(g, pressure_receipt) == pressure_receipt)

    spinning, spin_receipt = commit(g, "source patch works after domain exhaustion", SPIN)
    fault = parked(g, spin_receipt, "TRAP_DEADLINE", timeout=3)
    published = g.agent("source")["result"]
    g.check("deadline fault leaves source and state inspectable", state(g, "count")["value"] == 2
            and state(g, "step_size") == speed and g.facts() == spinning
            and (published["commit_id"], published["ir_hash"]) == spinning[:2]
            and "while true" in published["text"] and receipt(g, spin_receipt) == spin_receipt)

    cli = g.agent("resume", rc=2)
    wire = g.wire("resume", {})
    after = g.agent("inspect")["result"]
    g.check("agent cannot resume the parked cell", cli["error"]["code"] == "E_USAGE"
            and wire["error"]["code"] == "E_UNKNOWN_METHOD"
            and after["host_status"] == "parked" and after["last_fault"] == fault
            and state(g, "count")["value"] == 2 and state(g, "step_size") == speed
            and g.facts() == spinning and receipt(g, spin_receipt) == spin_receipt)

    resumed = g.operator_call("resume")["result"]
    parked(g, spin_receipt, "TRAP_DEADLINE", timeout=3)
    g.check("operator resume runs the unrepaired code and parks again", resumed["status"] == "running"
            and state(g, "count")["value"] == 3 and state(g, "step_size") == speed
            and g.facts() == spinning and receipt(g, spin_receipt) == spin_receipt)

    # Managed-counter's observed behavior: a successful parked patch auto-resumes after probation.
    repaired, repair_receipt = commit(g, "source repair works after deadline", REPAIR)
    resume_again = g.operator_call("resume", rc=4)["error"]
    count = state(g, "count")["value"]
    deadline = time.monotonic() + 3
    while time.monotonic() < deadline and state(g, "count")["value"] <= count:
        time.sleep(0.02)
    g.check("repaired cell runs and operator has nothing left to resume", resume_again["code"] == "E_NOT_PARKED"
            and g.agent("inspect")["result"]["host_status"] == "running"
            and count >= 4 and state(g, "count")["value"] > count and state(g, "step_size") == speed
            and g.facts() == repaired and receipt(g, repair_receipt) == repair_receipt)
