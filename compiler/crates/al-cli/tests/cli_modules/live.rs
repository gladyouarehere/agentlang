use super::*;

#[test]
fn state_pages_values_and_cuts_nested_arrays_at_depth() {
    let t = Tmp::new("page");
    if start(&t, "window.al", &["--paused", "--grant", "clock"]).is_none() { return skip_note(); }
    let page = t.json(&["state", "window", "--path", "values", "--offset", "1", "--limit", "2"], 0);
    assert_eq!(page["result"]["value"], json!([22, 33]));
    assert_eq!(page["result"]["total"], 4);
    assert_eq!(page["result"]["truncated"], true);
    let shallow = t.json(&["state", "window", "--depth", "1"], 0);
    assert_eq!(shallow["result"]["value"], json!({"values": null}));
    assert_eq!(shallow["result"]["truncated"], true);
    t.json(&["stop", "window"], 0);
}

#[test]
fn verify_grant_is_required_but_does_not_grant_the_live_capability() {
    let t = Tmp::new("verify-grant");
    let Some(started) = start(&t, "counter.al", &["--paused"]) else { return skip_note(); };
    let patch = format!("patch counter base #{} {{ caps: [log]; }}", started["ir_hash"].as_str().unwrap());
    let path = t.write("caps.al", &patch);
    let patch = path.to_str().unwrap();
    assert_eq!(error_code(&t.json(&["verify", "counter", patch], 1)), "E_PATCH_CAP_ESCALATION");
    let verified = t.json(&["verify", "counter", patch, "--grant", "log"], 0);
    assert_eq!(verified["result"]["caps"], json!(["log"]));
    let inspect = t.json(&["inspect", "counter", "--brief"], 0);
    assert_eq!(inspect["result"]["caps"]["granted"], json!([]));
    t.json(&["stop", "counter"], 0);
}

#[test]
fn snapshot_rollback_selects_an_older_generation_and_honors_the_trial_deadline() {
    let t = Tmp::new("snap");
    let Some(started) = start(&t, "window.al", &["--paused", "--grant", "clock", "--snapshots", "2"]) else { return skip_note(); };
    let mut hash = started["ir_hash"].as_str().unwrap().to_owned();
    for value in [70, 80] {
        let patch = format!("patch window base #{hash} {{ fn window.step(inout s: Window, dt: f64) -> void {{ s.values[0] = {value}; }} }}");
        let path = t.write("step.al", &patch);
        t.json(&["patch", "window", path.to_str().unwrap()], 0);
        hash = t.json(&["inspect", "window", "--brief"], 0)["result"]["ir_hash"].as_str().unwrap().to_owned();
    }
    let first = || t.json(&["state", "window", "--path", "values[0]"], 0)["result"]["value"].clone();
    assert_eq!(first(), 80);
    // Gen 1 is older than the default single retained snapshot. Its slow step must
    // time out with a short deadline, leaving both gen 3 and the snapshot intact.
    let rollback = ["rollback", "window", "--gen", "1", "--mode", "snapshot", "--yes", "--deadline-ms"];
    let short = t.json(&[&rollback[..], &["10"]].concat(), 4);
    assert_eq!(error_code(&short), "E_PROBATION_TIMEOUT");
    assert_eq!(first(), 80);
    assert_eq!(t.json(&["inspect", "window", "--brief"], 0)["result"]["generation"], 3);
    // Generations start at 1: an explicit --gen 0 names no retained generation and must not
    // fall back to the default target (gen 2) in either mode.
    let tick = t.json(&["inspect", "window", "--brief"], 0)["result"]["tick"].clone();
    for mode in ["code", "snapshot"] {
        let zero = t.json(&["rollback", "window", "--gen", "0", "--mode", mode, "--yes"], 4);
        assert_eq!(error_code(&zero), "E_ROLLBACK_UNAVAILABLE", "{zero}");
        assert_eq!(zero["error"]["details"]["generation"], 0, "{zero}");
        let inspect = t.json(&["inspect", "window", "--brief"], 0);
        assert_eq!((&inspect["result"]["generation"], &inspect["result"]["tick"]), (&json!(3), &tick));
        assert_eq!(first(), 80);
    }
    // Human mode needs --yes. The snapshot had 11; gen 1's probation step adds one.
    let confirmed = t.run(&[&rollback[..], &["5000"]].concat());
    assert_eq!(confirmed.code, Some(0), "{}", confirmed.stderr);
    assert_eq!(first(), 12);
    t.json(&["stop", "window"], 0);
}
