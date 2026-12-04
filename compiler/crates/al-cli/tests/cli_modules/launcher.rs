use std::os::unix::fs::FileTypeExt;

use super::*;

#[test]
fn live_run_bundle_without_recompiling() {
    let t = Tmp::new("bundle-run");
    let bundle = t.path("counter.albundle");
    let bundle = bundle.to_str().unwrap();
    let built = t.json(&["build", fixture("counter.al").to_str().unwrap(), "-o", bundle], 0);
    // A source build cannot succeed with this compiler, but the existing bundle can run.
    let no_cc = t.path("no-compiler");
    let run = t.run_env(&["--json", "run", bundle, "--paused", "--detach"], &[("CC", no_cc.to_str().unwrap())]);
    let v = run.envelope("run");
    if error_code(&v) == "E_TARGET_UNSUPPORTED" {
        assert_eq!(run.code, Some(4), "{v}\nstderr: {}", run.stderr);
        return skip_note();
    }
    assert_eq!(run.code, Some(0), "{v}\nstderr: {}", run.stderr);
    assert_eq!(v["result"]["ir_hash"], built["result"]["ir_hash"]);
    t.json(&["tick", "counter", "3"], 0);
    assert_eq!(t.json(&["state", "counter", "--path", "count"], 0)["result"]["value"], json!(3));
    t.json(&["stop", "counter"], 0);
}

#[test]
fn live_run_uses_runtime_env_and_explicit_socket_dir() {
    let env = Tmp::new("env-rt");
    let explicit = Tmp::new("flag-rt");
    let env_dir = env.rt();
    let explicit_dir = explicit.rt();
    let flag = explicit_dir.to_str().unwrap();
    let Some(from_env) = start(&env, "counter.al", &["--paused"]) else { return skip_note() };
    let from_flag = start(&env, "counter.al", &["--paused", "--socket-dir", flag]).expect("the same host already started");

    for (dir, started, list) in [
        (&env_dir, from_env, env.json(&["list"], 0)),
        (&explicit_dir, from_flag, env.json(&["list", "--socket-dir", flag], 0)),
    ] {
        let id = started["id"].as_str().unwrap();
        let socket = dir.join(format!("{id}.sock"));
        let path = dir.join(format!("{id}.json"));
        assert_eq!(started["socket"], json!(socket));
        assert!(std::fs::metadata(&socket).unwrap().file_type().is_socket(), "{socket:?}");
        let sidecar: Value = serde_json::from_slice(&std::fs::read(&path).unwrap()).unwrap();
        assert_eq!(sidecar["pid"], started["pid"], "{sidecar}");
        assert_eq!(sidecar["socket"], json!(socket), "{sidecar}");
        let listed = list["result"]["processes"].as_array().unwrap();
        assert_eq!(listed.len(), 1, "{list}");
        assert_eq!(listed[0]["id"], json!(id), "{list}");
        assert_eq!(listed[0]["sidecar"], json!(path), "{list}");
    }
    env.json(&["stop", "counter"], 0);
    env.json(&["stop", "counter", "--socket-dir", flag], 0);
}

#[test]
fn live_run_measured_dt_reaches_the_cell() {
    let t = Tmp::new("measured");
    let Some(_) = start(&t, "launch_flags.al", &["--paused", "--tick-ms", "10", "--dt", "measured"])
        else { return skip_note() };
    // DESIGN §7.2: a manual tick uses nominal dt and does not consume the first scheduled
    // step, which also uses nominal dt even though the manual tick started long before it.
    t.json(&["tick", "flags"], 0);
    std::thread::sleep(Duration::from_millis(125));
    t.json(&["resume", "flags"], 0);
    let poll = |path: &str, done: &dyn Fn(f64) -> bool, what: &str| {
        let deadline = Instant::now() + Duration::from_secs(5);
        loop {
            let v = t.json(&["state", "flags", "--path", path], 0);
            let dt = v["result"]["value"].as_f64().unwrap();
            if done(dt) { break dt; }
            assert!(Instant::now() < deadline, "{what}: {v}");
            std::thread::sleep(Duration::from_millis(10));
        }
    };
    let first = poll("second_dt", &|dt| dt != 0.0, "the resumed cell didn't record dt");
    assert_eq!(first, 0.01, "expected the nominal dt (0.01 s) for the first scheduled step");
    // Later scheduled steps see the measured interval since the previous step started. A pause
    // longer than 10 × nominal makes the next interval clamp to 100 ms; waiting for commands can
    // only make it longer. The clamp also bounds every other step, so the maximum is exactly it.
    t.json(&["pause", "flags"], 0);
    std::thread::sleep(Duration::from_millis(125));
    t.json(&["resume", "flags"], 0);
    poll("max_dt", &|dt| (dt - 0.1).abs() < 1e-12, "expected a clamped measured dt (0.1 s)");
    t.json(&["stop", "flags"], 0);
}

#[test]
fn live_run_mem_limit_traps_an_arena_allocation() {
    for (tag, flags, expected_len) in [
        ("unlimited", &["--paused"][..], 1),
        // The empty arena's state fits, but its first allocation does not.
        ("limited", &["--paused", "--mem-limit", "64"][..], 0),
    ] {
        let t = Tmp::new(tag);
        let Some(_) = start(&t, "launch_flags.al", flags) else { return skip_note() };
        if expected_len == 0 {
            let v = t.json(&["tick", "flags"], 4);
            assert_eq!(error_code(&v), "E_STEP_TRAP", "{v}");
            assert_eq!(v["error"]["details"]["fault"]["trap"], json!("TRAP_OOM"), "{v}");
            let v = t.json(&["inspect", "flags", "--brief"], 0);
            assert_eq!(v["result"]["status"], json!("parked"), "{v}");
        } else {
            t.json(&["tick", "flags"], 0);
        }
        let v = t.json(&["state", "flags", "--path", "values"], 0);
        assert_eq!(v["result"]["value"]["len"], json!(expected_len), "{v}");
        t.json(&["stop", "flags"], 0);
    }
}
