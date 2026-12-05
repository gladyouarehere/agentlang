use std::io::{self, BufRead, BufReader, Write};
use std::os::fd::AsRawFd;
use std::os::unix::fs::DirBuilderExt;
use std::os::unix::net::{UnixListener, UnixStream};
use std::os::unix::process::CommandExt;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::thread;
use std::time::Duration;

use al_cli::managed_wire::{REQUEST_LINE_LIMIT, SubmitParams};
use serde_json::{Value, json};

fn cli(args: &[&str], fd: Option<&UnixStream>, params: &str, dir: Option<&Path>, exit: i32) -> Value {
    let mut cmd = Command::new(env!("CARGO_BIN_EXE_agentlang"));
    cmd.arg("--json").args(args).stdin(Stdio::piped()).stdout(Stdio::piped()).stderr(Stdio::piped());
    if let Some(dir) = dir { cmd.env("AGENTLANG_RUNTIME_DIR", dir); }
    if let Some(stream) = fd {
        let fd = stream.as_raw_fd();
        cmd.args(["--fd", &fd.to_string()]);
        // Clear CLOEXEC in the child only, on the one explicitly delegated descriptor.
        unsafe { cmd.pre_exec(move || {
            if libc::fcntl(fd, libc::F_SETFD, 0) < 0 { Err(io::Error::last_os_error()) } else { Ok(()) }
        }); }
    }
    let mut child = cmd.spawn().unwrap();
    // A CLI that rejects its arguments may exit before it reads stdin; the
    // exit code and envelope below decide the test, so a closed pipe is fine.
    if let Err(e) = child.stdin.take().unwrap().write_all(params.as_bytes()) {
        assert_eq!(e.kind(), io::ErrorKind::BrokenPipe, "{e}");
    }
    let out = child.wait_with_output().unwrap();
    assert_eq!(out.status.code(), Some(exit), "{} {}", String::from_utf8_lossy(&out.stdout), String::from_utf8_lossy(&out.stderr));
    let v: Value = serde_json::from_slice(&out.stdout).unwrap();
    assert_eq!(v["command"], args[0]);
    assert_eq!(v["ok"], exit == 0);
    assert!(v["diagnostics"].is_array());
    assert!(v.get(if exit == 0 { "error" } else { "result" }).is_none());
    v
}

fn pair() -> (UnixStream, BufReader<UnixStream>) {
    let (a, b) = UnixStream::pair().unwrap();
    for s in [&a, &b] { s.set_read_timeout(Some(Duration::from_secs(5))).unwrap(); }
    (a, BufReader::new(b))
}
fn read_req(server: &mut BufReader<UnixStream>, method: &str, params: &Value) -> Value {
    let mut line = String::new();
    server.read_line(&mut line).unwrap();
    let req: Value = serde_json::from_str(&line).unwrap();
    assert_eq!(req["v"], 2);
    assert_eq!(req["method"], method);
    assert_eq!(&req["params"], params);
    req["id"].clone()
}
fn respond(server: &mut BufReader<UnixStream>, id: Value, mut reply: Value) {
    reply["v"] = json!(2);
    reply["id"] = id;
    for chunk in format!("{reply}\n").as_bytes().chunks(7) { server.get_mut().write_all(chunk).unwrap(); }
}
fn inspect(server: &mut BufReader<UnixStream>) {
    let id = read_req(server, "inspect", &json!({}));
    respond(server, id, json!({"ok":true,"result":{"cell":"meter","status":"ready"}}));
}
fn params() -> Value {
    json!({"base_commit":7,"base_ir_hash":"a".repeat(64),"source":"// Grüße\n", "nonce":"1".repeat(32)})
}
fn proposal() -> String {
    serde_json::from_value::<SubmitParams>(params()).unwrap().proposal_id("meter").to_string()
}
fn denied() -> Value {
    json!({"status":"denied","proposal_id":proposal(),"error":{"code":"E_CAP_NOT_GRANTED","message":"denied","details":{}}})
}

#[test]
fn sequential_commands_keep_the_delegated_stream_and_pending_is_not_committed() {
    let (client, mut server) = pair();
    let job = thread::spawn(move || {
        inspect(&mut server);
        let id = read_req(&mut server, "submit", &params());
        respond(&mut server, id, json!({"ok":true,"result":{"status":"pending","proposal_id":proposal()}}));
        let id = read_req(&mut server, "proposal", &json!({"proposal_id":proposal()}));
        respond(&mut server, id, json!({"ok":true,"result":denied()}));
    });
    let pending = cli(&["managed", "submit"], Some(&client), &params().to_string(), None, 0);
    assert_eq!(pending["result"], json!({"status":"pending","proposal_id":proposal()}));
    let known = cli(&["managed", "proposal"], Some(&client), &json!({"proposal_id":proposal()}).to_string(), None, 0);
    assert_eq!(known["result"], denied());
    job.join().unwrap();
}

#[test]
fn uncertain_submit_can_be_queried_without_resubmitting() {
    for corruption in ["EOF", "partial", "malformed", "wrong_id", "wrong_receipt", "wrong_error", "wrong_receipt_error"] {
        let (client, mut server) = pair();
        let (fresh, mut recovery) = pair();
        let job = thread::spawn(move || {
            inspect(&mut server);
            let id = read_req(&mut server, "submit", &params());
            match corruption {
                "EOF" => (),
                "partial" => server.get_mut().write_all(b"{\"ok\":true").unwrap(),
                "malformed" => server.get_mut().write_all(b"bad\n").unwrap(),
                "wrong_id" => respond(&mut server, json!("other"), json!({"ok":true,"result":denied()})),
                "wrong_receipt" => respond(&mut server, id, json!({"ok":true,"result":{"proposal_id":"0".repeat(64),"status":"pending"}})),
                "wrong_error" => respond(&mut server, id, json!({"ok":false,"error":{
                    "code":"E_STORE_WRITE","message":"not written","details":{"proposal_id":"0".repeat(64)}
                }})),
                _ => {
                    let mut receipt = denied();
                    receipt["error"]["details"]["proposal_id"] = json!("0".repeat(64));
                    respond(&mut server, id, json!({"ok":true,"result":receipt}));
                }
            }
            drop(server);
            let id = read_req(&mut recovery, "proposal", &json!({"proposal_id":proposal()}));
            respond(&mut recovery, id, json!({"ok":true,"result":{"status":"committed","proposal_id":proposal(),"generation":8,"commit_id":9}}));
        });
        let lost = cli(&["managed", "submit"], Some(&client), &params().to_string(), None, 3);
        assert_eq!(lost["error"]["code"], "E_TRANSPORT");
        assert_eq!(lost["error"]["details"], json!({"proposal_id":proposal()}));
        let guidance = lost["error"]["message"].as_str().unwrap();
        assert!(guidance.contains("managed proposal") && guidance.contains("fresh delegated channel") && guidance.contains("original params and nonce"));
        let found = cli(&["managed", "proposal"], Some(&fresh), &lost["error"]["details"].to_string(), None, 0);
        assert_eq!(found["result"]["commit_id"], 9);
        job.join().unwrap();
    }
}

#[test]
fn failed_preliminary_inspect_does_not_report_a_possible_submission() {
    let (client, mut server) = pair();
    let job = thread::spawn(move || {
        read_req(&mut server, "inspect", &json!({}));
    });
    let lost = cli(&["managed", "submit"], Some(&client), &params().to_string(), None, 3);
    assert_eq!(lost["error"]["code"], "E_TRANSPORT");
    assert!(lost["error"]["details"].get("proposal_id").is_none());
    assert!(lost["error"]["message"].as_str().unwrap().contains("submit was not sent"));
    job.join().unwrap();
}

#[test]
fn uncertain_operator_mutation_guides_inspection_without_a_receipt() {
    let dir = al_cli::pipeline::Scratch::new("managed-cli-operator").unwrap();
    let path = dir.0.join("operator.sock");
    let listener = UnixListener::bind(&path).unwrap();
    let job = thread::spawn(move || {
        for method in ["checkpoint", "resume"] {
            let (stream, _) = listener.accept().unwrap();
            read_req(&mut BufReader::new(stream), method, &json!({}));
        }
    });
    for method in ["checkpoint", "resume"] {
        let lost = cli(&["operator", "--socket", path.to_str().unwrap(), method], None, "{}", None, 3);
        assert_eq!(lost["error"]["code"], "E_TRANSPORT");
        assert!(lost["error"]["details"].get("proposal_id").is_none());
        assert!(lost["error"]["message"].as_str().unwrap().contains("inspect the service before repeating"));
    }
    job.join().unwrap();
}

#[test]
fn rejected_submission_is_not_a_successful_query() {
    let (client, mut server) = pair();
    let job = thread::spawn(move || {
        inspect(&mut server);
        let id = read_req(&mut server, "submit", &params());
        respond(&mut server, id, json!({"ok":true,"result":denied()}));
    });
    let rejected = cli(&["managed", "submit"], Some(&client), &params().to_string(), None, 4);
    assert_eq!(rejected["error"]["code"], "E_CAP_NOT_GRANTED");
    assert_eq!(rejected["error"]["details"]["proposal_id"], proposal());
    job.join().unwrap();
}

#[test]
fn compiler_diagnostics_survive_remote_verification() {
    let (client, mut server) = pair();
    let mut verify = params();
    verify.as_object_mut().unwrap().remove("nonce");
    let input = verify.to_string();
    let diagnostics = json!([{"code":"E_PARSE_TOO_DEEP","severity":"error","message":"too deep","span":{"file":"patch.al","start":1,"end":2,"line":1,"col":2,"end_line":1,"end_col":3},"details":{}}]);
    let ds = diagnostics.clone();
    let job = thread::spawn(move || {
        let id = read_req(&mut server, "verify", &verify);
        respond(&mut server, id, json!({"ok":false,"error":{"code":"E_PARSE_TOO_DEEP","message":"too deep","details":{"diagnostics":ds}}}));
    });
    let invalid = cli(&["managed", "verify"], Some(&client), &input, None, 1);
    assert_eq!(invalid["diagnostics"], diagnostics);
    job.join().unwrap();
}

struct Dir(PathBuf);
impl Drop for Dir { fn drop(&mut self) { let _ = std::fs::remove_dir_all(&self.0); } }

#[test]
fn roles_and_explicit_addresses_never_fall_back_to_discovery() {
    let pid = std::process::id();
    let dir = Dir(PathBuf::from(format!("/tmp/al-managed-cli-{pid}")));
    std::fs::DirBuilder::new().mode(0o700).create(&dir.0).unwrap();
    let path = dir.0.join(format!("meter-{pid}.sock"));
    let legacy = UnixListener::bind(&path).unwrap();
    legacy.set_nonblocking(true).unwrap();
    std::fs::write(dir.0.join(format!("meter-{pid}.json")), json!({"pid":pid,"cell_name":"meter","socket":path,"started_at":0,"project_dir":dir.0,"store_dir":null}).to_string()).unwrap();
    let op = dir.0.join("operator.sock");
    let listener = UnixListener::bind(&op).unwrap();
    let socket = op.to_str().unwrap();
    for (args, input, exit) in [
        (vec!["managed", "inspect"], "{}", 2),
        // Rejected before stdin is read: more input than a pipe buffer holds.
        (vec!["managed", "inspect"], &" ".repeat(2 * REQUEST_LINE_LIMIT), 2),
        (vec!["managed", "--fd", "2", "inspect"], "{}", 2),
        (vec!["managed", "--fd", "999999", "inspect"], "{}", 3),
        (vec!["managed", "--fd", "999999", "approve"], "{}", 2),
        (vec!["operator", "--socket", socket, "submit"], "{}", 2),
        (vec!["operator", "--socket", socket, "checkpoint"], "{} {}", 2),
        (vec!["managed", "--fd", "999999", "inspect"], &" ".repeat(REQUEST_LINE_LIMIT + 1), 2),
    ] { cli(&args, None, input, Some(&dir.0), exit); }
    assert_eq!(legacy.accept().unwrap_err().kind(), io::ErrorKind::WouldBlock);
    let job = thread::spawn(move || {
        let mut server = BufReader::new(listener.accept().unwrap().0);
        let id = read_req(&mut server, "restart", &json!({}));
        respond(&mut server, id, json!({"ok":true,"result":{"status":"starting"}}));
    });
    let reply = cli(&["operator", "--socket", socket, "restart"], None, "{}", Some(&dir.0), 0);
    assert_eq!(reply["result"]["status"], "starting");
    job.join().unwrap();
}
