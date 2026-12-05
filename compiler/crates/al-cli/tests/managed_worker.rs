use std::fs;
use std::os::unix::fs::{PermissionsExt, symlink};
use std::path::Path;
use std::process::{Command, Stdio};

use al_cli::managed_wire::SOURCE_LIMIT;
use al_cli::output::Ctx;
use al_cli::pipeline::{self, Scratch};
use al_syntax::FileKind;
use serde_json::{Value, json};

const SEED: &str = include_str!("fixtures/counter.al");
const CLEAN: &str = include_str!("fixtures/patch_step3.al");
const MIGRATE: &str = include_str!("fixtures/patch_v2.al");
const REPAIR: &str = "patch counter base #{{ir_hash}} { migrate CounterState#{{type_hash:CounterState}} -> CounterState (old) { return CounterState { count: 7, ..old }; } }";

fn job(dir: &Path, request: Value, env: &[(&str, &str)]) -> Value {
    let mut child = Command::new(env!("CARGO_BIN_EXE_agentlang-build-worker")).current_dir(dir)
        .envs(env.iter().copied()).stdin(Stdio::piped()).stdout(Stdio::piped()).spawn().unwrap();
    serde_json::to_writer(child.stdin.as_mut().unwrap(), &request).unwrap();
    drop(child.stdin.take());
    let out = child.wait_with_output().unwrap();
    let reply: Value = serde_json::from_slice(&out.stdout).unwrap();
    assert_eq!(out.status.success(), reply["ok"].as_bool().unwrap(), "{reply}");
    assert_eq!(dir.join("candidate.albundle").exists(), out.status.success() && request["build"] == true, "{reply}");
    assert!(!dir.join("candidate.tmp").exists());
    reply
}

fn seed(src: &str, build: bool) -> Value { json!({"kind":"seed", "granted":[], "source":src, "build":build}) }
fn patch(base: &str, hash: &str, src: &str, build: bool) -> Value {
    json!({"kind":"patch", "base_source":base, "base_ir_hash":hash, "granted":[], "source":src, "build":build})
}
fn standalone(src: &str) -> (al_ir::ProgramIr, al_ir::FinalIr) {
    let mut ctx = Ctx::new(true, None);
    let ast = pipeline::parse_bytes(&mut ctx, src.as_bytes(), "<seed>").unwrap();
    let ir = pipeline::check(&mut ctx, ast).unwrap();
    let finalized = pipeline::finalize(&ir).unwrap();
    (ir, finalized)
}
fn template(text: &str, base: &al_ir::FinalIr) -> String {
    text.replace("{{ir_hash}}", &base.ir_hash).replace("{{type_hash:CounterState}}", &base.manifest.state_type_hash)
}
fn forbid_cc(dir: &Path) -> &str {
    let path = dir.join("cc-probe");
    fs::write(&path, "#!/bin/sh\ntouch cc-called\nexit 1\n").unwrap();
    fs::set_permissions(path, fs::Permissions::from_mode(0o700)).unwrap();
    "./cc-probe"
}

#[test]
fn seed_and_patch_artifacts_match_standalone_verification() {
    let (ir, base) = standalone(SEED);
    for input in [None, Some(CLEAN), Some(MIGRATE), Some(REPAIR)] {
        let t = Scratch::new("worker-bundle").unwrap();
        let (mut req, wanted) = if let Some(text) = input {
            let text = template(text, &base);
            let (ast, _) = al_syntax::parse_program(text.as_bytes(), "<patch>");
            let FileKind::Patch(decl) = ast.unwrap().kind else { unreachable!() };
            let checked = al_check::verify_patch(&ir, &[], &[], &decl, al_check::Platform::base(), &Default::default());
            (patch(&base.source, &base.ir_hash, &text, false), checked.merged.unwrap().ir_hash)
        } else { (seed(SEED, false), base.ir_hash.clone()) };
        let r = job(&t.0, req.clone(), &[("CC", forbid_cc(&t.0))]);
        assert_eq!(r["result"]["ir_hash"], wanted, "{r}");
        assert_eq!(r["result"]["added_caps"], json!([]));
        assert!(!t.0.join("cc-called").exists());
        req["build"] = true.into();
        let built = job(&t.0, req, &[]);
        assert_eq!(built, r);
        let dir = t.0.join("candidate.albundle");
        let m: Value = serde_json::from_slice(&fs::read(dir.join("manifest.json")).unwrap()).unwrap();
        assert_eq!(m["ir_hash"], wanted);
        if input.is_some() { assert_eq!(m["base_ir_hash"], base.ir_hash); }
        if input == Some(REPAIR) { assert_eq!(wanted, base.ir_hash); }
        assert!(dir.join(m["binary"].as_str().unwrap()).is_file());
    }
}

#[test]
fn grants_are_facts_not_authority_and_invalid_patches_keep_diagnostics() {
    let t = Scratch::new("worker-grants").unwrap();
    let (ir, base) = standalone(SEED);
    let caps = "patch counter base #{{ir_hash}} { caps: [log, clock]; }";
    let text = template(caps, &base);
    let mut req = patch(SEED, &base.ir_hash, &text, false);
    let env = [("CC", forbid_cc(&t.0))];
    assert_eq!(job(&t.0, req.clone(), &env)["result"]["added_caps"], json!(["clock", "log"]));
    req["granted"] = json!(["clock"]);
    assert_eq!(job(&t.0, req, &env)["result"]["added_caps"], json!(["log"]));
    for text in [caps.replace("{{ir_hash}}", "00000000"), MIGRATE.replace("{{type_hash:CounterState}}", "00000000"),
        caps.replace("; }", "; extern \"C\" fn unknown() -> i64; }"),
        MIGRATE.replace("invariant: state.step_size", "caps: [log]; invariant: state.step_size").replace("multiplier: 2, ..old", "multiplier: false, ..old")] {
        let src = template(&text, &base);
        let (ast, _) = al_syntax::parse_program(src.as_bytes(), "<patch>");
        let FileKind::Patch(p) = ast.unwrap().kind else { unreachable!() };
        let expected = al_check::verify_patch(&ir, &[], &["clock".into(), "log".into()], &p, al_check::Platform::base(), &Default::default());
        let r = job(&t.0, patch(SEED, &base.ir_hash, &src, true), &env);
        assert_eq!(r["ok"], false, "{r}");
        assert_eq!(r["diagnostics"], json!(expected.diagnostics));
    }
    let bad = job(&t.0, patch(SEED, &"0".repeat(64), &text, true), &env);
    assert_eq!(bad["error"]["code"], "E_PATCH_STALE_BASE");
    let bad = job(&t.0, seed(&SEED.replace("caps: [];", "caps: [log];"), true), &env);
    assert_eq!(bad["error"]["code"], "E_CAP_NOT_GRANTED");
    assert_eq!(job(&t.0, seed("struct", true), &env)["ok"], false);
    let mut paths = seed(SEED, true);
    paths["output"] = json!("client.albundle");
    assert_eq!(job(&t.0, paths, &env)["error"]["code"], "E_BAD_REQUEST");
    assert!(!t.0.join("cc-called").exists());
}

#[test]
fn canonical_size_gate_precedes_native_build_for_seed_and_merge() {
    let t = Scratch::new("worker-limit").unwrap();
    let (_, base) = standalone(SEED);
    let exact = base.source.replacen("Persistent", &"x".repeat(SOURCE_LIMIT - base.source.len() + "Persistent".len()), 1);
    let env = [("CC", forbid_cc(&t.0))];
    let padded = format!("{}{}", SEED, " ".repeat(SOURCE_LIMIT));
    let r = job(&t.0, seed(&padded, false), &env);
    assert_eq!(r["result"]["ir_hash"], base.ir_hash, "{r}");
    let r = job(&t.0, seed(&exact, false), &env);
    assert_eq!(r["ok"], true, "{r}");
    let hash = r["result"]["ir_hash"].as_str().unwrap();
    let longer = exact.replacen("/// ", "/// x", 1);
    let grow = format!("patch counter base #{hash} {{ fn extra() -> i64 {{ return 1; }} }}");
    for req in [seed(&longer, true), patch(&exact, hash, &grow, true)] {
        let r = job(&t.0, req, &env);
        assert_eq!(r["error"]["code"], "E_BAD_REQUEST", "{r}");
        assert_eq!(r["error"]["details"]["reason"], "source_limit");
    }
    assert!(!t.0.join("cc-called").exists());
}

#[test]
fn missing_symbol_qualification_never_publishes() {
    let t = Scratch::new("worker-no-nm").unwrap();
    let path = std::env::var_os("PATH").unwrap();
    for tool in ["gcc", "as", "ld", "objdump"] {
        let src = std::env::split_paths(&path).map(|p| p.join(tool)).find(|p| p.is_file()).unwrap();
        symlink(src, t.0.join(tool)).unwrap();
    }
    let r = job(&t.0, seed(SEED, true), &[("CC", "gcc"), ("PATH", t.0.to_str().unwrap())]);
    assert_eq!(r["error"]["code"], "E_CC_FAILED", "{r}");
    assert_eq!(r["error"]["details"]["tool"], "nm");
}
