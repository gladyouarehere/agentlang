use super::*;

const CELL: &str = "unitcounter";
const SOURCE: &str = "unit_counter.al";

fn history(t: &Tmp) -> Vec<Value> {
    t.json(&["history", CELL], 0)["result"]["entries"].as_array().unwrap().clone()
}

#[test]
fn live_eval_file_doubles_41_and_exec_returns_typed_values() {
    let t = Tmp::new("units");
    let Some(_) = start(&t, SOURCE, &["--paused", "--grant", "log"]) else { return skip_note() };
    let initial_history = history(&t);
    let count = t.json(&["state", CELL, "--path", "count"], 0);
    assert_eq!(count["result"]["value"], json!(41));

    let expr = t.write("expr.al", "state.count * 2\n");
    let reply = t.json(&["eval", CELL, "-f", expr.to_str().unwrap()], 0);
    assert_eq!(reply["result"]["value"], json!(82));
    assert_eq!(reply["result"]["type"], json!("i64"));
    assert_eq!(reply["result"]["type_hash"], count["result"]["type_hash"]);
    assert_eq!(history(&t), initial_history);

    let reply = t.json(&["exec", CELL, "state.step_size = 5;"], 0);
    assert_eq!(reply["result"], json!({}));
    t.json(&["tick", CELL], 0);
    let reply = t.json(&["exec", CELL, "return state.count;", "--returns", "i64"], 0);
    assert_eq!(reply["result"]["value"], json!(46));
    assert_eq!(reply["result"]["type_hash"], count["result"]["type_hash"]);

    t.json(&["stop", CELL], 0);
    t.assert_clean();
}

#[test]
fn live_unit_traps_and_deadlines_exit_4_without_changing_the_cell() {
    let t = Tmp::new("unit-faults");
    let Some(_) = start(&t, SOURCE, &["--paused", "--grant", "log"]) else { return skip_note() };
    let initial_history = history(&t);
    let initial = t.json(&["inspect", CELL, "--brief"], 0);
    let state = || t.json(&["state", CELL], 0)["result"]["value"].clone();
    let initial_state = state();
    for (args, code, trap, phase) in [
        (&["eval", CELL, "checked_count(in state)"][..], "E_EVAL_TRAP", "TRAP_ASSERT", "eval"),
        (&["eval", CELL, "spin(in state)", "--deadline-ms", "30"], "E_EVAL_TIMEOUT", "TRAP_DEADLINE", "eval"),
        (&["exec", CELL, "state.count += 1; assert state.count == 41;"], "E_EXEC_TRAP", "TRAP_ASSERT", "exec"),
        (&["exec", CELL, "state.count += 1; while state.count != 0 { }", "--deadline-ms", "30"], "E_EXEC_TIMEOUT", "TRAP_DEADLINE", "exec"),
        (&["call", CELL, "stall", "--deadline-ms", "30"], "E_EXEC_TIMEOUT", "TRAP_DEADLINE", "exec"),
    ] {
        let reply = t.json(args, 4);
        assert_eq!(error_code(&reply), code, "{reply}");
        let details = &reply["error"]["details"];
        let fault = &details["fault"];
        assert_eq!(fault["trap"], json!(trap), "{reply}");
        assert_eq!(fault["phase"], json!(phase));
        assert!(fault["line"].as_u64().is_some_and(|n| n > 0), "{reply}");
        if phase == "exec" {
            assert_eq!(details["restored"], json!(true));
        }
        assert_eq!(state(), initial_state, "{args:?}");
        assert_eq!(history(&t), initial_history, "{args:?}");
        let after = t.json(&["inspect", CELL, "--brief"], 0);
        for field in ["generation", "status", "tick"] {
            assert_eq!(after["result"][field], initial["result"][field], "{args:?}: {field}");
        }
    }

    t.json(&["stop", CELL], 0);
    t.assert_clean();
}

#[test]
fn live_calls_route_by_signature_and_preserve_exact_integers() {
    let t = Tmp::new("unit-call");
    let Some(_) = start(&t, SOURCE, &["--paused", "--grant", "log"]) else { return skip_note() };
    let initial = history(&t);
    assert_eq!(t.json(&["call", CELL, "read"], 0)["result"]["value"], json!(41));
    assert_eq!(t.json(&["call", CELL, "local", "1"], 0)["result"]["value"], json!(42));
    let ends = t.json(&["call", CELL, "ends", "-9223372036854775808", "18446744073709551615"], 0);
    assert_eq!(ends["result"]["value"], json!({"low": i64::MIN, "high": u64::MAX}));
    assert_eq!(history(&t), initial);

    let add = t.json(&["call", CELL, "unitcounter.add", "5"], 0);
    assert_eq!(add["result"]["value"], json!(46));
    assert_eq!(t.json(&["state", CELL, "--path", "count"], 0)["result"]["value"], json!(46));
    assert_eq!(t.json(&["call", CELL, "logged"], 0)["result"]["value"], json!(46));
    assert_eq!(t.json(&["call", CELL, "quiet"], 0)["result"], json!({}));
    let after = history(&t);
    assert_eq!(&after[..initial.len()], initial.as_slice());
    let execs = &after[initial.len()..];
    assert_eq!(execs.len(), 3, "{after:?}");
    for (row, name) in execs.iter().zip(["unitcounter.add(", "unitcounter.logged(", "unitcounter.quiet("]) {
        assert_eq!(row["kind"], json!("exec"));
        assert_eq!(row["status"], json!("applied"));
        assert!(row["source"].as_str().unwrap().contains(name), "{row}");
    }
    t.json(&["stop", CELL], 0);
    t.assert_clean();
}

// The scripted peer observes requests the CLI may send even on machines without a qualified host.
fn scripted_units(t: &Tmp, unit_handler: Handler) {
    let ir = t.json(&["ir", fixture(SOURCE).to_str().unwrap()], 0)["result"].clone();
    let inspect = json!({"ir_hash": ir["ir_hash"], "generation": 1, "caps": {"granted": ["log"]}});
    let source = json!({"ir_hash": ir["ir_hash"], "text": ir["ir"].to_string()});
    scripted_host(t, CELL, Box::new(move |method, params| match method {
        "inspect" => ok(inspect.clone()),
        "source" => ok(source.clone()),
        _ => unit_handler(method, params),
    }));
}

#[test]
fn unit_deadline_overrides_reach_the_rpc_for_eval_exec_and_call() {
    let t = Tmp::new("unit-ms");
    scripted_units(&t, Box::new(|method, params| match method {
        "eval" => err("E_EVAL_TIMEOUT", json!({"deadline": params["deadline_ms"]})),
        "exec" => err("E_EXEC_TIMEOUT", json!({"deadline": params["deadline_ms"]})),
        _ => None,
    }));
    for (args, code, ms) in [
        (["eval", CELL, "spin(in state)", "--deadline-ms", "17"], "E_EVAL_TIMEOUT", 17),
        (["exec", CELL, "while state.count != 0 { }", "--deadline-ms", "29"], "E_EXEC_TIMEOUT", 29),
        (["call", CELL, "stall", "--deadline-ms", "43"], "E_EXEC_TIMEOUT", 43),
    ] {
        let reply = t.json(&args, 4);
        assert_eq!(error_code(&reply), code);
        assert_eq!(reply["error"]["details"]["deadline"], json!(ms), "{reply}");
    }
}

#[test]
fn invalid_call_arguments_are_rejected_without_dispatch() {
    let t = Tmp::new("unit-refuse");
    let (sent, requests) = std::sync::mpsc::channel();
    scripted_units(&t, Box::new(move |method, _| {
        sent.send(method.to_owned()).unwrap();
        None
    }));
    let rejected = t.json(&["call", CELL, "handle", r#"{"items":[null]}"#], 1);
    assert_eq!(error_code(&rejected), "E_CALL_ARG_UNSUPPORTED");
    assert_eq!(rejected["error"]["details"]["parameter"], json!("handles_"));
    assert_eq!(rejected["error"]["details"]["expected"], json!("HandleArgs"));
    for (low, high, parameter, ty) in [
        ("-9223372036854775809", "0", "low", "i64"),
        ("9223372036854775808", "0", "low", "i64"),
        ("0", "-1", "high", "u64"),
        ("0", "18446744073709551616", "high", "u64"),
    ] {
        let reply = t.json(&["call", CELL, "ends", low, high], 1);
        assert_eq!(error_code(&reply), "E_CALL_ARG");
        assert_eq!(reply["error"]["details"]["parameter"], json!(parameter));
        assert_eq!(reply["error"]["details"]["expected"], json!(ty));
    }
    assert!(matches!(requests.try_recv(), Err(std::sync::mpsc::TryRecvError::Empty)));
}
