//! `agentlangd` end to end (DESIGN.md §8.5.1): the production daemon, the private native host,
//! confined bubblewrap build jobs and a private temporary store, driven over the real agent
//! stream and operator socket. A host without a working bubblewrap sandbox fails these tests
//! unless `AGENTLANG_MANAGED_SANDBOX_UNAVAILABLE=acknowledged` reports it as UNAVAILABLE.
#![cfg(target_os = "linux")]

#[path = "support/managed.rs"]
mod managed;

use std::fs::{self, DirBuilder};
use std::os::unix::fs::{DirBuilderExt, PermissionsExt};
use std::thread;
use std::time::{Duration, Instant};

use managed::*;
use serde_json::json;

const COUNTER: &str = include_str!("fixtures/counter.al");
const STEP3: &str = include_str!("fixtures/patch_step3.al");
const MIGRATE: &str = include_str!("fixtures/patch_v2.al");
const OVERFLOW: &str = include_str!("fixtures/patch_overflow.al");
const REJECTED: &str = include_str!("fixtures/patch_rejected.al");
const LOGGER: &str = include_str!("fixtures/logger.al");

/// A migration whose result violates the invariant before activation.
const BAD_MIGRATION: &str = "patch counter base #{{ir_hash}} {
    migrate CounterState#{{type_hash:CounterState}} -> CounterState (old) {
        return CounterState { step_size: 0, ..old };
    }
}
";

/// Resets the counter, then traps outside probation once it passes 20: the cell parks.
const PARKING: &str = "patch counter base #{{ir_hash}} {
    migrate CounterState#{{type_hash:CounterState}} -> CounterState (old) {
        return CounterState { count: 0, ..old };
    }

    fn counter.step(inout s: CounterState, dt: f64) -> void {
        if s.count > 20 {
            s.count = s.count + 9223372036854775807;
        } else {
            s.count = s.count + 1;
        }
    }
}
";

const REPAIR: &str = "patch counter base #{{ir_hash}} {
    migrate CounterState#{{type_hash:CounterState}} -> CounterState (old) {
        return CounterState { count: 0, ..old };
    }

    fn counter.step(inout s: CounterState, dt: f64) -> void {
        s.count = s.count + s.step_size;
    }
}
";

/// Changes state but keeps the program: same `ir_hash`, new commit.
const RESET: &str = "patch counter base #{{ir_hash}} {
    migrate CounterState#{{type_hash:CounterState}} -> CounterState (old) {
        return CounterState { count: 0, ..old };
    }
}
";

const LOG_PATCH: &str = "patch counter base #{{ir_hash}} {
    extern \"C\" fn al_log_i64(v: i64) caps [log] -> void;

    caps: [log];

    fn counter.step(inout s: CounterState, dt: f64) caps [log] -> void {
        al_log_i64(s.count);
        s.count = s.count + s.step_size;
    }
}
";

/// A state whose full projection is larger than one 16 MiB managed frame.
const BIG: &str = "struct Big {
    values: [i64; 1000000],
    n: i64,
}

cell big {
    state: Big;
    caps: [];
}

fn big.init() -> Big {
    return Big { values: [-9223372036854775807; 1000000], n: 0 };
}

fn big.step(inout s: Big, dt: f64) -> void {
    s.n = s.n + 1;
}
";

#[test]
fn seed_inspect_verify_and_commit_ordinary_and_layout_changing_patches() {
    if !sandbox() { return; }
    let mut f = Fixture::new();
    let seed = f.write("counter.al", COUNTER);
    let mut d = start(&f, "counter", "store", "run", &["--initial", seed.to_str().unwrap()]);
    let scratch = f.dir.0.display().to_string();

    // The operator endpoint is private; the agent sees no native path.
    let mode = fs::metadata(&d.operator).unwrap().permissions().mode() & 0o777;
    assert_eq!(mode, 0o600);
    let info = d.inspect();
    assert_eq!((info["cell"].as_str(), info["status"].as_str(), info["host_status"].as_str()), (Some("counter"), Some("ready"), Some("running")));
    assert_eq!(info["granted"], json!([]));
    assert!(!info.to_string().contains(&scratch), "{info}");
    let root = info["commit_id"].as_u64().unwrap();

    let source = d.ok("source", json!({}));
    assert_eq!((&source["ir_hash"], &source["commit_id"]), (&info["ir_hash"], &info["commit_id"]));
    assert!(source["text"].as_str().unwrap().contains("cell counter"));

    // Read-only queries and verify advance neither journal and record nothing.
    let (ledger, journal) = (f.ledger("store"), f.journal("store"));
    let step3 = d.proposal(&mut f, STEP3);
    let mut verify = step3.clone();
    verify.as_object_mut().unwrap().remove("nonce");
    let checked = d.ok("verify", verify.clone());
    assert_eq!(checked["added_caps"], json!([]));
    assert_ne!(checked["ir_hash"], info["ir_hash"]);
    assert!(d.count() >= 0);
    let id = proposal_id(&step3, "counter");
    let unknown = d.agent("proposal", json!({"proposal_id": id}));
    assert_eq!((error_code(&unknown), &unknown["error"]["details"]["reason"]), ("E_BAD_REQUEST", &json!("unknown_proposal")));
    assert_eq!(d.inspect()["commit_id"], root);
    assert_eq!((f.ledger("store"), f.journal("store")), (ledger, journal), "a read-only query wrote a journal");

    // Ordinary code-only submit: committed with the host-authored note as the receipt.
    let receipt = d.ok("submit", step3.clone());
    assert_eq!((receipt["status"].as_str(), receipt["proposal_id"].as_str()), (Some("committed"), Some(id.as_str())), "{receipt}");
    let c1 = receipt["commit_id"].as_u64().unwrap();
    assert!(c1 > root);
    assert_eq!(receipt["generation"], 2);
    let host = records(&f.journal("store"));
    let commit = host_commit(&host, &format!("managed:{id}")).expect("host-authored managed commit");
    assert_eq!((commit["seq"].as_u64(), commit["parent"].as_u64(), &commit["ir_hash"], &commit["grants"]),
        (Some(c1), Some(root), &checked["ir_hash"], &json!([])));
    let (commit_id, ir, granted, _) = head(&mut d);
    assert_eq!((commit_id, ir, granted), (json!(c1), checked["ir_hash"].clone(), json!([])));
    let before = d.count();
    thread::sleep(Duration::from_millis(100));
    let after = d.count();
    assert!(after > before && (after - before) % 3 == 0, "step3 is not live: {before} -> {after}");

    // A repeated ID answers with its receipt and never reruns the patch.
    assert_eq!(d.ok("submit", step3.clone()), receipt);
    assert_eq!(d.ok("proposal", json!({"proposal_id": id})), receipt);
    assert_eq!(d.inspect()["commit_id"], c1);

    // Another proposal on the consumed base is stale, even with the same program hash.
    let mut competing = step3.clone();
    competing["nonce"] = json!(f.nonce());
    assert_eq!(error_code(&d.agent("submit", competing)), "E_PATCH_STALE_BASE");
    let repair = d.proposal(&mut f, RESET);
    let same = d.ok("submit", repair.clone());
    assert_eq!(same["status"], "committed", "{same}");
    let c2 = same["commit_id"].as_u64().unwrap();
    assert_eq!(d.inspect()["ir_hash"], checked["ir_hash"], "an A→A repair keeps the program hash");
    // Repeating the repair's ID must not reset the counter a second time.
    let deadline = Instant::now() + Duration::from_secs(5);
    while d.count() < 30 { assert!(Instant::now() < deadline, "the cell does not tick"); thread::sleep(Duration::from_millis(10)); }
    assert_eq!(d.ok("submit", repair.clone()), same);
    assert!(d.count() >= 30, "a repeated repair ID was dispatched again");
    assert_eq!(d.inspect()["commit_id"], c2);
    let mut stale = repair.clone();
    stale["nonce"] = json!(f.nonce());
    let refused = d.agent("submit", stale);
    assert_eq!(error_code(&refused), "E_PATCH_STALE_BASE", "same IR, older commit: {refused}");
    assert_eq!(refused["error"]["details"]["commit_id"], c2);

    // Layout-changing submit with migration.
    let migrate = d.proposal(&mut f, MIGRATE);
    let migrated = d.ok("submit", migrate);
    assert_eq!(migrated["status"], "committed", "{migrated}");
    let c3 = migrated["commit_id"].as_u64().unwrap();
    let state = d.ok("state", json!({}));
    assert_eq!(state["value"]["multiplier"], 2, "{state}");
    let (commit_id, _, granted, _) = head(&mut d);
    assert_eq!((commit_id, granted), (json!(c3), json!([])));
    assert_eq!(migrated["generation"], 4);

    // Operator review of a grant-free proposal: exact text, not-required decision; a repeated
    // decision reports the recorded outcome.
    let review = d.operator("review", json!({"proposal_id": id}));
    assert_eq!(review["ok"], true, "{review}");
    assert_eq!((&review["result"]["source"], &review["result"]["decision"], &review["result"]["base_commit"]),
        (&step3["source"], &json!("not_required"), &json!(root)));
    assert_eq!(d.operator("approve", json!({"proposal_id": id}))["result"], receipt);

    // A definite checkpoint I/O veto is not recovery and does not lose the private stream.
    let checkpoints = f.path("store/cell/checkpoints");
    let anchors = f.path("saved-checkpoints");
    fs::rename(&checkpoints, &anchors).unwrap();
    fs::write(&checkpoints, b"not a directory").unwrap();
    let veto = d.operator("checkpoint", json!({}));
    fs::remove_file(&checkpoints).unwrap();
    fs::rename(&anchors, &checkpoints).unwrap();
    assert_eq!(error_code(&veto), "E_STORE_WRITE", "{veto}");
    assert_eq!(d.inspect()["status"], "ready");
    let checkpoint = d.operator("checkpoint", json!({}));
    assert_eq!(checkpoint["ok"], true, "{checkpoint}");

    // Roles are fixed by endpoint.
    assert_eq!(error_code(&d.agent("review", json!({"proposal_id": id}))), "E_UNKNOWN_METHOD");
    assert_eq!(error_code(&d.agent("restart", json!({}))), "E_UNKNOWN_METHOD");
    assert_eq!(error_code(&d.operator("submit", step3.clone())), "E_UNKNOWN_METHOD");
    let v1 = exchange(&mut d.agent, "x", b"{\"v\":1,\"id\":\"x\",\"method\":\"inspect\",\"params\":{}}\n");
    assert_eq!(error_code(&v1), "E_BAD_REQUEST");
    let extra = d.agent("verify", json!({"base_commit": c3, "base_ir_hash": checked["ir_hash"], "source": "", "grant": ["log"]}));
    assert_eq!(error_code(&extra), "E_BAD_REQUEST");
    d.stop();

    // A second daemon refuses a live store; a reopened daemon continues from the durable head.
    let mut first = start(&f, "counter", "store", "run", &[]);
    let info = first.inspect();
    assert_eq!((&info["commit_id"], &info["granted"], &info["status"]), (&json!(c3), &json!([]), &json!("ready")));
    assert!(info["restored_tick"].is_u64(), "{info}");
    assert_eq!(first.ok("state", json!({}))["value"]["multiplier"], 2);
    assert_eq!(first.ok("proposal", json!({"proposal_id": id})), receipt);
    let (error, code) = launch(&f, "counter", "store", "run2", &[]).err().expect("second daemon on one store");
    assert_eq!((error["error"]["code"].as_str(), code), (Some("E_STORE_LOCKED"), 4), "{error}");
    assert_eq!(first.inspect()["status"], "ready");
    first.stop();
}

#[test]
fn refused_and_rolled_back_submissions_leave_head_and_grants_untouched() {
    if !sandbox() { return; }
    let mut f = Fixture::new();
    let seed = f.write("counter.al", COUNTER);
    let mut d = start(&f, "counter", "store", "run", &["--initial", seed.to_str().unwrap()]);
    let original = head(&mut d);

    let unchanged = |d: &mut Daemon, what: &str| {
        assert_eq!(head(d), original, "{what} changed the durable head or grants");
    };

    // Wrong bases and compiler diagnostics never create a proposal.
    let mut wrong = d.proposal(&mut f, STEP3);
    wrong["base_ir_hash"] = json!("0".repeat(64));
    assert_eq!(error_code(&d.agent("submit", wrong.clone())), "E_PATCH_STALE_BASE");
    let mut wrong_commit = d.proposal(&mut f, STEP3);
    wrong_commit["base_commit"] = json!(original.0.as_u64().unwrap() + 7);
    assert_eq!(error_code(&d.agent("submit", wrong_commit)), "E_PATCH_STALE_BASE");
    unchanged(&mut d, "a stale base");

    let rejected = d.proposal(&mut f, REJECTED);
    let reply = d.agent("submit", rejected.clone());
    error_code(&reply);
    let diagnostics = reply["error"]["details"]["diagnostics"].as_array().expect("compiler diagnostics");
    assert!(diagnostics.iter().any(|d| d["severity"] == "error"), "{reply}");
    let lookup = d.agent("proposal", json!({"proposal_id": proposal_id(&rejected, "counter")}));
    assert_eq!(lookup["error"]["details"]["reason"], "unknown_proposal");
    unchanged(&mut d, "a rejected patch");

    let log = d.proposal(&mut f, LOG_PATCH);
    let verified = { let mut v = log.clone(); v.as_object_mut().unwrap().remove("nonce"); d.ok("verify", v) };
    assert_eq!(verified["added_caps"], json!(["log"]));
    let receipt = d.ok("submit", log.clone());
    let id = proposal_id(&log, "counter");
    assert_eq!(receipt, json!({"status": "pending", "proposal_id": id}));
    assert_eq!(d.ok("proposal", json!({"proposal_id": id})), receipt);
    unchanged(&mut d, "a capability request");

    // Invalid migration (invariant gate) and failed probation: terminal failed receipts.
    let bad = d.proposal(&mut f, BAD_MIGRATION);
    let receipt = d.ok("submit", bad.clone());
    assert_eq!((receipt["status"].as_str(), receipt["error"]["code"].as_str()), (Some("failed"), Some("E_INVARIANT_VIOLATION")), "{receipt}");
    assert_eq!(receipt["error"]["details"]["rolled_back"], false);
    unchanged(&mut d, "an invalid migration");
    let overflow = d.proposal(&mut f, OVERFLOW);
    let receipt = d.ok("submit", overflow.clone());
    assert_eq!((receipt["status"].as_str(), receipt["error"]["code"].as_str()), (Some("failed"), Some("E_PROBATION_TRAP")), "{receipt}");
    assert_eq!(receipt["error"]["details"]["rolled_back"], true);
    assert!(!receipt.to_string().contains(&f.dir.0.display().to_string()), "{receipt}");
    unchanged(&mut d, "a probation rollback");
    assert_eq!(d.ok("proposal", json!({"proposal_id": proposal_id(&overflow, "counter")})), receipt);
    assert_eq!(d.ok("submit", overflow), receipt, "a repeated failed ID is not dispatched again");
    let state = d.inspect();
    assert_eq!(state["host_status"], "running", "{state}");
    assert!(!records(&f.journal("store")).iter().any(|r| r["type"] == "commit" && r["note"] != ""), "no managed commit");
    d.stop();
}

#[test]
fn parked_fault_is_projected_repaired_and_resumed_by_the_operator() {
    if !sandbox() { return; }
    let mut f = Fixture::new();
    let seed = f.write("counter.al", COUNTER);
    let mut d = start(&f, "counter", "store", "run", &["--initial", seed.to_str().unwrap()]);

    let parking = d.proposal(&mut f, PARKING);
    let receipt = d.ok("submit", parking);
    assert_eq!(receipt["status"], "committed", "{receipt}");
    let deadline = Instant::now() + Duration::from_secs(10);
    let fault = loop {
        let info = d.inspect();
        if info["host_status"] == "parked" { break info["last_fault"].clone(); }
        assert!(Instant::now() < deadline, "the cell did not park: {info}");
        thread::sleep(Duration::from_millis(20));
    };
    assert_eq!((fault["kind"].as_str(), fault["phase"].as_str()), (Some("trap"), Some("step")), "{fault}");
    assert_eq!(d.inspect()["status"], "ready", "a parked language fault keeps the service ready");

    // Operator resume re-checks invariants; the unrepaired step parks the cell again.
    let resumed = d.operator("resume", json!({}));
    assert_eq!(resumed["result"]["status"], "running", "{resumed}");

    // The agent repairs the parked cell; a successful patch resumes it.
    let repair = d.proposal(&mut f, REPAIR);
    let receipt = d.ok("submit", repair);
    assert_eq!(receipt["status"], "committed", "{receipt}");
    let before = d.count();
    thread::sleep(Duration::from_millis(100));
    assert!(d.count() > before);
    assert_eq!(d.inspect()["host_status"], "running");
    assert_eq!(error_code(&d.operator("resume", json!({}))), "E_NOT_PARKED");

    // Explicit restart: the durable head comes back with its restored tick.
    let commit = d.inspect()["commit_id"].clone();
    let restarted = d.operator("restart", json!({}));
    assert_eq!(restarted["result"]["status"], "ready", "{restarted}");
    let info = d.inspect();
    assert_eq!((&info["commit_id"], &info["host_status"]), (&commit, &json!("running")), "{info}");
    assert!(info["restored_tick"].is_u64(), "{info}");
    assert!(info["skipped_exec"].is_array(), "{info}");
    d.stop();
}

#[test]
fn a_large_state_is_refused_whole_and_served_by_a_narrower_projection() {
    if !sandbox() { return; }
    let f = Fixture::new();
    let seed = f.write("big.al", BIG);
    let mut d = start(&f, "big", "store", "run", &["--initial", seed.to_str().unwrap()]);
    let commit = d.inspect()["commit_id"].clone();
    let journal = f.journal("store");

    let whole = d.agent("state", json!({"path": "values", "limit": 1000000}));
    assert_eq!((error_code(&whole), &whole["error"]["details"]["reason"]), ("E_BAD_REQUEST", &json!("result_limit")), "{}", whole["error"]);
    let narrow = d.ok("state", json!({"path": "values", "offset": 10, "limit": 4}));
    assert_eq!(narrow["value"], json!(vec![-9223372036854775807i64; 4]));
    assert_eq!((&narrow["truncated"], &narrow["total"]), (&json!(true), &json!(1000000)));
    assert_eq!(d.ok("state", json!({"path": "values", "offset": 10, "limit": 4})), narrow, "repeatable projection");
    let info = d.inspect();
    assert_eq!((&info["status"], &info["commit_id"]), (&json!("ready"), &commit), "the private host stream survived");
    assert_eq!(f.journal("store"), journal);
    d.stop();
}

#[test]
fn launch_refuses_unsafe_or_inconsistent_stores_and_flags() {
    if !sandbox() { return; }
    let f = Fixture::new();
    let seed = f.write("counter.al", COUNTER);
    let seed = seed.to_str().unwrap();

    let usage = launch(&f, "counter", "store", "run", &["--grant", "log"]).err().unwrap();
    assert_eq!((usage.0["error"]["code"].as_str(), usage.1), (Some("E_USAGE"), 2), "{}", usage.0);
    let unknown = launch(&f, "counter", "store", "run", &["--socket", "x"]).err().unwrap();
    assert_eq!(unknown.1, 2);

    // Reopen without a bootstrapped store.
    DirBuilder::new().mode(0o700).create(f.path("empty")).unwrap();
    let missing = launch(&f, "counter", "empty", "run", &[]).err().unwrap();
    assert_eq!(missing.0["error"]["code"], "E_NO_STORE", "{}", missing.0);

    // Never import an unmarked nonempty store.
    DirBuilder::new().mode(0o700).create(f.path("foreign")).unwrap();
    fs::write(f.path("foreign/journal.ndjson"), b"").unwrap();
    let foreign = launch(&f, "counter", "foreign", "run", &["--initial", seed]).err().unwrap();
    assert_eq!((foreign.0["error"]["code"].as_str(), foreign.1), (Some("E_STORE_MISMATCH"), 4), "{}", foreign.0);
    assert_eq!(fs::read_dir(f.path("foreign")).unwrap().count(), 1, "the foreign store was modified");

    // Seed grants must cover the declared caps; the seed must define --cell.
    let logger = f.write("logger.al", LOGGER);
    let caps = launch(&f, "logger", "logger", "run", &["--initial", logger.to_str().unwrap()]).err().unwrap();
    assert_eq!(caps.0["error"]["code"], "E_CAP_NOT_GRANTED", "{}", caps.0);
    let wrong = launch(&f, "other", "other", "run", &["--initial", seed]).err().unwrap();
    assert_eq!(wrong.0["error"]["code"], "E_CELL_MISMATCH", "{}", wrong.0);

    // The limit concerns canonical source, not whitespace in the operator's seed file.
    let padded = f.write("padded.al", &format!("{LOGGER}\n{}", " ".repeat(1 << 20)));
    let mut d = start(&f, "logger", "logger", "run", &["--initial", padded.to_str().unwrap(), "--grant", "log"]);
    assert!(d.ok("source", json!({}))["text"].as_str().unwrap().len() < 1 << 20);
    assert_eq!(d.inspect()["granted"], json!(["log"]));
    // A competing daemon must not touch the live daemon's output or bootstrap another store.
    let output = f.write("run/builds/in-flight", "first daemon's build");
    let conflict = launch(&f, "counter", "competing", "run", &["--initial", seed]).err().unwrap();
    assert_eq!((conflict.0["error"]["code"].as_str(), conflict.1), (Some("E_STORE_LOCKED"), 4));
    assert_eq!(fs::read_to_string(output).unwrap(), "first daemon's build");
    assert!(!f.path("competing").exists());
    assert_eq!(d.inspect()["status"], "ready");
    d.stop();
    let regrant = launch(&f, "logger", "logger", "run", &["--initial", logger.to_str().unwrap(), "--grant", "clock,log"]).err().unwrap();
    assert_eq!((regrant.0["error"]["code"].as_str(), regrant.1), (Some("E_STORE_MISMATCH"), 4), "{}", regrant.0);
    let mut again = start(&f, "logger", "logger", "run", &[]);
    assert_eq!(again.inspect()["granted"], json!(["log"]));
    again.stop();
}
