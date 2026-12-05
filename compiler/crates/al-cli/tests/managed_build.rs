//! Confined managed build jobs (DESIGN.md §8.5.1). These tests run real bubblewrap namespaces and
//! the production C compiler. A host without a working bubblewrap sandbox fails them: the sandbox
//! is a deployment prerequisite of the managed release, and its absence is not a passing result.
//! Set `AGENTLANG_MANAGED_SANDBOX_UNAVAILABLE=acknowledged` to report such a host as UNAVAILABLE
//! (printed on stderr, never counted as an isolation pass) instead of failing.

use std::fs;
use std::os::fd::AsRawFd;
use std::os::unix::fs::{PermissionsExt, symlink};
use std::path::{Path, PathBuf};
use std::process::Command;
use std::time::{Duration, Instant};

use al_cli::managed_build::{Job, Limits, Profile, run};
use al_cli::managed_wire::RESPONSE_FRAME_LIMIT;
use al_cli::output::Ctx;
use al_cli::pipeline::{self, Scratch};
use al_syntax::FileKind;
use serde_json::{Value, json};

const SEED: &str = include_str!("fixtures/counter.al");
const MIGRATE: &str = include_str!("fixtures/patch_v2.al");
const BWRAP: &str = "/usr/bin/bwrap";

fn release_profile() -> Profile {
    Profile::system(BWRAP, env!("CARGO_BIN_EXE_agentlang-build-job"), env!("CARGO_BIN_EXE_agentlang-build-worker"))
}

/// The release profile, or `None` after printing why the deployment prerequisite is unavailable
/// on this host (only when explicitly acknowledged).
fn profile() -> Option<Profile> {
    let p = release_profile();
    let mut probe = Command::new(BWRAP);
    probe.args(["--unshare-all", "--unshare-user", "--disable-userns", "--die-with-parent"]);
    for root in &p.roots { probe.arg("--ro-bind").arg(root).arg(root); }
    for (link, target) in &p.links { probe.arg("--symlink").arg(target).arg(link); }
    let probe = probe.args(["--size", "65536", "--tmpfs", "/job", "/usr/bin/true"]).output();
    let problem = match (&probe, p.validate(&[])) {
        (Ok(out), Ok(())) if out.status.success() => return Some(p),
        (Err(e), _) => format!("cannot run {BWRAP}: {e}"),
        (Ok(out), Ok(())) => format!("bubblewrap cannot create the sandbox: {}", String::from_utf8_lossy(&out.stderr)),
        (_, Err(f)) => format!("{}: {}", f.message, f.details),
    };
    if std::env::var("AGENTLANG_MANAGED_SANDBOX_UNAVAILABLE").as_deref() == Ok("acknowledged") {
        eprintln!("UNAVAILABLE (deployment prerequisite, not an isolation pass): {problem}");
        return None;
    }
    panic!("managed build sandbox unavailable: {problem}");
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

fn seed() -> Job { Job::Seed { source: SEED.into(), granted: vec![] } }

fn patch(base: &al_ir::FinalIr, text: &str) -> Job {
    Job::Patch { base_source: base.source.clone(), base_ir_hash: serde_json::from_value(json!(base.ir_hash)).unwrap(),
        granted: vec![], source: template(text, base) }
}

fn script(dir: &Path, name: &str, body: &str) -> PathBuf {
    let path = dir.join(name);
    fs::write(&path, format!("#!/bin/bash\n{body}\n")).unwrap();
    fs::set_permissions(&path, fs::Permissions::from_mode(0o755)).unwrap();
    path
}

/// Host processes whose command line contains `marker`.
fn survivors(marker: &str) -> Vec<String> {
    let me = std::process::id().to_string();
    fs::read_dir("/proc").unwrap().filter_map(Result::ok).filter_map(|e| {
        let pid = e.file_name().to_string_lossy().into_owned();
        if !pid.bytes().all(|b| b.is_ascii_digit()) || pid == me { return None; }
        let cmd = fs::read(e.path().join("cmdline")).ok()?;
        String::from_utf8_lossy(&cmd).contains(marker).then(|| format!("{pid}: {}", String::from_utf8_lossy(&cmd)))
    }).collect()
}

/// Nothing at or beside `dest`: neither the bundle nor a partial publication.
fn nothing_published(dest: &Path) {
    assert!(fs::symlink_metadata(dest).is_err(), "{dest:?} exists");
    let name = dest.file_name().unwrap().to_string_lossy().into_owned();
    let partial: Vec<_> = fs::read_dir(dest.parent().unwrap()).unwrap().filter_map(Result::ok)
        .filter(|e| e.file_name().to_string_lossy().contains(&name)).collect();
    assert!(partial.is_empty(), "{partial:?}");
}

fn reason(r: &al_cli::managed_build::Rejected) -> (&str, &str, &str) {
    let d = &r.failure.details;
    (r.failure.code.as_str(), d["reason"].as_str().unwrap_or(""), d["limit"].as_str().unwrap_or(""))
}

#[test]
fn real_migration_builds_in_the_release_profile() {
    let Some(p) = profile() else { return };
    assert_eq!(p.limits, Limits::default());
    let out = Scratch::new("mb-real").unwrap();
    let (ir, base) = standalone(SEED);

    let verified = run(&p, &seed(), None, &[]).unwrap();
    assert_eq!(verified.facts["ir_hash"], base.ir_hash);
    assert!(verified.bundle.is_none());

    let seed_dir = out.0.join("seed.albundle");
    let built = run(&p, &seed(), Some(&seed_dir), &[]).unwrap();
    assert_eq!(built.facts, verified.facts);
    assert_eq!(built.bundle.as_deref(), Some(seed_dir.as_path()));

    let text = template(MIGRATE, &base);
    let (ast, _) = al_syntax::parse_program(text.as_bytes(), "<patch>");
    let FileKind::Patch(decl) = ast.unwrap().kind else { unreachable!() };
    let expected = al_check::verify_patch(&ir, &[], &[], &decl, al_check::Platform::base(), &Default::default())
        .merged.unwrap();
    let dest = out.0.join("migration.albundle");
    let built = run(&p, &patch(&base, MIGRATE), Some(&dest), &[]).unwrap();
    assert_eq!(built.facts["ir_hash"], expected.ir_hash);
    assert_eq!(built.facts["added_caps"], json!([]));
    assert_ne!(expected.manifest.state_type_hash, base.manifest.state_type_hash, "the fixture migrates");
    let m: Value = serde_json::from_slice(&fs::read(dest.join("manifest.json")).unwrap()).unwrap();
    assert_eq!(m["ir_hash"], expected.ir_hash);
    assert_eq!(m["base_ir_hash"], base.ir_hash);
    let so = dest.join(m["binary"].as_str().unwrap());
    let elf = fs::read(&so).unwrap();
    assert_eq!(&elf[..4], b"\x7fELF");
    assert_eq!(fs::read_to_string(dest.join("source.al")).unwrap(), expected.source);
    assert_eq!(fs::metadata(&dest).unwrap().permissions().mode() & 0o777, 0o700);
    let nm = Command::new("nm").args(["-D", "--defined-only"]).arg(&so).output().unwrap();
    assert!(String::from_utf8_lossy(&nm.stdout).contains("al_cell_describe"));
    let names: Vec<_> = fs::read_dir(&out.0).unwrap().map(|e| e.unwrap().file_name()).collect();
    assert_eq!(names.len(), 2, "{names:?}");

    // An existing destination is never replaced.
    let r = run(&p, &seed(), Some(&dest), &[]).unwrap_err();
    assert_eq!(r.failure.code, "E_IO");
}

#[test]
fn compiler_rejections_keep_their_diagnostics_and_publish_nothing() {
    let Some(p) = profile() else { return };
    let out = Scratch::new("mb-reject").unwrap();
    let (_, base) = standalone(SEED);
    let dest = out.0.join("x.albundle");
    let bad = MIGRATE.replace("multiplier: 2, ..old", "multiplier: false, ..old");
    let r = run(&p, &patch(&base, &bad), Some(&dest), &[]).unwrap_err();
    assert_eq!(r.failure.exit, 1);
    assert!(!r.diagnostics.is_empty());
    assert_eq!(r.diagnostics[0]["code"], r.failure.code.as_str());
    nothing_published(&dest);
    let stale = Job::Patch { base_source: base.source.clone(), base_ir_hash: serde_json::from_value(json!("0".repeat(64))).unwrap(),
        granted: vec![], source: template(MIGRATE, &base) };
    let r = run(&p, &stale, Some(&dest), &[]).unwrap_err();
    assert_eq!((r.failure.code.as_str(), r.failure.exit), ("E_PATCH_STALE_BASE", 4));
    nothing_published(&dest);
}

#[test]
fn a_probe_under_the_same_launcher_sees_no_store_descriptors_or_network() {
    let Some(mut p) = profile() else { return };
    let t = Scratch::new("mb-probe").unwrap();
    let store = t.0.join("store");
    fs::create_dir(&store).unwrap();
    fs::write(store.join("journal"), "secret").unwrap();
    let home = std::env::var("HOME").unwrap_or_else(|_| "/home".into());
    let (_, base) = standalone(SEED);

    // An inherited agent channel: a connected socket without FD_CLOEXEC, as `--agent-fd` is.
    let (agent, _peer) = std::os::unix::net::UnixStream::pair().unwrap();
    // SAFETY: clearing FD_CLOEXEC on a descriptor this test owns.
    unsafe { libc::fcntl(agent.as_raw_fd(), libc::F_SETFD, 0) };
    let listener = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
    let port = listener.local_addr().unwrap().port();
    let abstract_name = format!("agentlang-probe-{}", std::process::id());
    let addr = <std::os::unix::net::SocketAddr as std::os::linux::net::SocketAddrExt>::from_abstract_name(abstract_name.as_bytes()).unwrap();
    let _unix = std::os::unix::net::UnixListener::bind_addr(&addr).unwrap();

    let body = format!(r#"
fds=$(ls /proc/self/fd | tr '\n' ' ')
env=$(tr '\0' '\n' < /proc/$$/environ | cut -d= -f1 | sort | tr '\n' ' ')
seen=""
for x in "{store}" "{store}/journal" "{home}" /tmp /run/user /etc/passwd "{root}"; do [ -e "$x" ] && seen="$seen $x"; done
tcp=refused; (exec 3<>/dev/tcp/127.0.0.1/{port}) 2>/dev/null && tcp=open
ifaces=$(tail -n +3 /proc/net/dev | cut -d: -f1 | tr -d ' ' | tr '\n' ' ')
abstract=$(grep -c "{abstract_name}" /proc/net/unix)
writable=""
for d in / /usr /usr/bin /dev /dev/shm /run /run/agentlang /proc/self /job /job/work /job/tmp; do
  touch "$d/.w" 2>/dev/null && writable="$writable $d"
done
proc=$(awk '$2 == "/proc" {{ split($4, opts, ","); print opts[1] }}' /proc/mounts)
printf '{{"ok":true,"result":{{"cell":"counter","ir_hash":"{ir_hash}","state_type_hash":"{state_hash}","added_caps":[],"fds":"%s","env":"%s","seen":"%s","tcp":"%s","ifaces":"%s","abstract":"%s","writable":"%s","as":"%s","fsize":"%s","uidmap":"%s","proc":"%s"}},"diagnostics":[]}}' \
  "$fds" "$env" "$seen" "$tcp" "$ifaces" "$abstract" "$writable" "$(ulimit -v)" "$(ulimit -f)" "$(head -c 200 /proc/self/uid_map | tr -s ' ' | tr -d '\n')" "$proc"
"#, store = store.display(), home = home, root = t.0.display(), ir_hash = base.ir_hash, state_hash = base.manifest.state_type_hash);
    p.worker = script(&t.0, "probe", &body);
    let built = run(&p, &seed(), None, &[&store]).unwrap();
    let f = &built.facts;
    // 0-2 are stdio; 3 is the directory `ls` reads. Nothing else is inherited.
    assert_eq!(f["fds"], "0 1 2 3 ", "{f}");
    assert_eq!(f["env"], "CC HOME LANG LC_ALL PATH PWD TMPDIR ", "{f}");
    assert_eq!(f["seen"], "", "{f}");
    assert_eq!(f["tcp"], "refused", "{f}");
    assert_eq!(f["ifaces"], "lo ", "{f}");
    assert_eq!(f["abstract"], "0", "{f}");
    assert_eq!(f["writable"], " /job /job/work /job/tmp", "{f}");
    assert_eq!(f["proc"], "ro", "{f}");
    assert_eq!(f["as"], ((1u64 << 30) / 1024).to_string(), "{f}");
    assert_eq!(f["fsize"], ((64u64 << 20) / 1024).to_string(), "{f}");
    assert!(listener.set_nonblocking(true).is_ok() && listener.accept().is_err(), "the probe reached the host network");
    drop(agent);
}

#[test]
fn wall_deadline_kills_and_reaps_the_whole_job() {
    let Some(mut p) = profile() else { return };
    let t = Scratch::new("mb-wall").unwrap();
    let marker = format!("agentlang-wall-{}", std::process::id());
    p.worker = script(&t.0, "probe", &format!("(exec -a {marker} sleep 1000) & setsid bash -c 'exec -a {marker} sleep 1000' & exec -a {marker} sleep 1000"));
    p.limits.wall = Duration::from_millis(1500);
    let dest = t.0.join("out.albundle");
    let start = Instant::now();
    let r = run(&p, &seed(), Some(&dest), &[]).unwrap_err();
    assert_eq!(reason(&r), ("E_CC_FAILED", "build_limit", "wall"), "{:?}", r.failure);
    assert!(start.elapsed() < Duration::from_secs(5));
    nothing_published(&dest);
    let deadline = Instant::now() + Duration::from_secs(2);
    while !survivors(&marker).is_empty() && Instant::now() < deadline { std::thread::sleep(Duration::from_millis(20)); }
    assert_eq!(survivors(&marker), Vec::<String>::new());
}

#[test]
fn reply_and_stream_ceilings_stop_the_job() {
    let Some(mut p) = profile() else { return };
    let t = Scratch::new("mb-output").unwrap();
    let marker = format!("agentlang-flood-{}", std::process::id());
    p.limits.reply = 64 << 10;
    p.worker = script(&t.0, "probe", &format!("printf '{{\"ok\":true,\"diagnostics\":[],\"result\":{{\"x\":\"'; head -c 300000 /dev/zero | tr '\\0' a; exec -a {marker} sleep 1000"));
    let dest = t.0.join("out.albundle");
    let r = run(&p, &seed(), Some(&dest), &[]).unwrap_err();
    assert_eq!(reason(&r), ("E_CC_FAILED", "build_limit", "reply"), "{:?}", r.failure);
    nothing_published(&dest);
    assert_eq!(survivors(&marker), Vec::<String>::new());

    // A runner that floods the channel past reply + scratch is killed, whatever it claims.
    p.limits = Limits { scratch: 1 << 20, ..p.limits };
    p.runner = script(&t.0, "flood", &format!("printf 'ALJOB1\\n\\0'; exec -a {marker} cat /dev/zero"));
    let r = run(&p, &seed(), Some(&dest), &[]).unwrap_err();
    assert_eq!(reason(&r), ("E_CC_FAILED", "build_limit", "output"), "{:?}", r.failure);
    nothing_published(&dest);
    assert_eq!(survivors(&marker), Vec::<String>::new());
}

#[test]
fn scratch_ceiling_fails_a_real_build_without_publishing() {
    let Some(mut p) = profile() else { return };
    let t = Scratch::new("mb-scratch").unwrap();
    p.limits.scratch = 64 << 10;
    let dest = t.0.join("out.albundle");
    let r = run(&p, &seed(), Some(&dest), &[]).unwrap_err();
    assert_eq!(reason(&r), ("E_CC_FAILED", "build_limit", "scratch"), "{:?}", r.failure);
    nothing_published(&dest);
    // Verification alone fits the same ceiling: only native output needs scratch.
    run(&p, &seed(), None, &[]).unwrap();
}

#[test]
fn oversized_encoded_job_is_rejected_before_launch() {
    let p = release_profile();
    // The test exercises the private encoded limit, not the public input or canonical-source cap.
    let job = Job::Seed { source: "\x01".repeat(RESPONSE_FRAME_LIMIT / 6 + 1), granted: vec![] };
    let t = Scratch::new("mb-request").unwrap();
    let dest = t.0.join("out.albundle");
    let r = run(&p, &job, Some(&dest), &[]).unwrap_err();
    assert_eq!(reason(&r), ("E_CC_FAILED", "build_limit", "request"), "{:?}", r.failure);
    nothing_published(&dest);
}

#[test]
fn missing_or_failing_isolation_refuses_to_build() {
    let Some(p) = profile() else { return };
    let t = Scratch::new("mb-iso").unwrap();
    let dest = t.0.join("out.albundle");
    let unavailable = |p: &Profile| {
        let r = run(p, &seed(), Some(&dest), &[&t.0.join("store")]).unwrap_err();
        assert_eq!(reason(&r).0, "E_CC_FAILED", "{:?}", r.failure);
        assert_eq!(reason(&r).1, "isolation_unavailable", "{:?}", r.failure);
        nothing_published(&dest);
        r
    };
    let missing = Profile { bwrap: t.0.join("bwrap"), ..p.clone() };
    unavailable(&missing);
    // A sandbox that cannot be set up (here: user namespaces denied) never runs the job.
    let marker = t.0.join("ran");
    let denied = Profile { bwrap: script(&t.0, "bwrap-denied", &format!("echo 'bwrap: setting up uid map: Permission denied' >&2; touch {}; exit 1", marker.display())), ..p.clone() };
    let r = unavailable(&denied);
    assert!(r.failure.details["stderr"].as_str().unwrap().contains("uid map"));
    // Real bubblewrap failing its own setup.
    let broken = Profile { links: vec![(PathBuf::from("/usr"), PathBuf::from("elsewhere"))], ..p.clone() };
    unavailable(&broken);
    let empty = t.0.join("empty");
    fs::create_dir(&empty).unwrap();
    let no_nm = Profile { path: vec![empty.clone()], roots: vec![PathBuf::from("/usr"), empty], ..p.clone() };
    let r = unavailable(&no_nm);
    assert_eq!(r.failure.details["tool"], "nm");
    let store_visible = Profile { roots: vec![PathBuf::from("/usr"), t.0.clone()], ..p.clone() };
    unavailable(&store_visible);
    let loose = Profile { limits: Limits { wall: Duration::from_secs(11), ..Limits::default() }, ..p.clone() };
    unavailable(&loose);
}

#[test]
fn invalid_toolchain_path_is_refused_before_launch() {
    let t = Scratch::new("mb-path").unwrap();
    let dir = t.0.join("tool:dir");
    fs::create_dir(&dir).unwrap();
    let mut p = release_profile();
    p.roots.push(dir.clone());
    p.path.push(dir);
    let r = run(&p, &seed(), None, &[]).unwrap_err();
    assert_eq!(reason(&r), ("E_CC_FAILED", "isolation_unavailable", ""));
    assert!(r.failure.message.contains("invalid PATH entry"), "{:?}", r.failure);
}

#[test]
fn failed_symbol_qualification_publishes_nothing() {
    let Some(p) = profile() else { return };
    let t = Scratch::new("mb-nm").unwrap();
    let tools = t.0.join("tools");
    fs::create_dir(&tools).unwrap();
    symlink("/usr/bin/objdump", tools.join("objdump")).unwrap();
    script(&tools, "nm", "echo 'nm: unsupported object' >&2; exit 1");
    let p = Profile { path: vec![tools.clone(), PathBuf::from("/usr/bin")], roots: vec![PathBuf::from("/usr"), tools.clone()],
        links: p.links.clone(), ..p };
    let dest = t.0.join("out.albundle");
    let r = run(&p, &seed(), Some(&dest), &[]).unwrap_err();
    assert_eq!(r.failure.code, "E_CC_FAILED", "{:?}", r.failure);
    assert_eq!(r.failure.details["tool"], "nm", "{:?}", r.failure);
    nothing_published(&dest);
}
