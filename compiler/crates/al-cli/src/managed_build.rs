//! Confined managed build jobs (DESIGN.md §8.5.1, "Build and grants").
//!
//! The supervisor runs every verification and native build of untrusted source as one disposable
//! job inside a fixed, operator-selected bubblewrap profile:
//!
//! - separate user, mount, IPC, network and PID namespaces; PID namespace teardown kills every
//!   descendant, nested user namespaces are disabled, all capabilities are dropped and the
//!   environment is replaced by the supervisor's fixed one;
//! - the toolchain roots, the job runner and the worker are bound read-only; the only writable
//!   location is a private, size-limited tmpfs at `/job`, gone when the job ends; no store,
//!   runtime directory, home or operator descriptor is ever bound or inherited;
//! - each process inherits a 1 GiB address-space ceiling, the whole job a 10 s wall deadline.
//!
//! Inside the sandbox [`job_main`] runs the worker and returns its bounded reply and the verified
//! bundle over stdout. The supervisor publishes that bundle into private transient staging
//! by temporary directory + `rename`, only after the job succeeded completely. A
//! missing namespace, tool or profile refuses the job (`isolation_unavailable`); there is no
//! unconfined fallback.

use std::fs;
use std::io::{self, Read, Write};
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::{DirBuilderExt, OpenOptionsExt, PermissionsExt};
use std::os::unix::process::{CommandExt, ExitStatusExt};
use std::path::{Component, Path, PathBuf};
use std::process::{Child, Command, ExitCode, ExitStatus, Stdio};
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::thread::JoinHandle;
use std::time::{Duration, Instant};

use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use sha2::{Digest, Sha256};

use crate::managed_wire::{Hash, RESPONSE_FRAME_LIMIT, RpcError, SOURCE_LIMIT, encode_frame};
use crate::output::{EXIT_DIAGNOSTICS, EXIT_REFUSED, EXIT_TARGET, Failure};

/// Job limits; [`Limits::default`] is the §8.5.1 release profile. Tests may only lower them.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Limits {
    /// `RLIMIT_AS` of every process of the job.
    pub address_space: u64,
    /// Size of the job's only writable filesystem; also its `RLIMIT_FSIZE`.
    pub scratch: u64,
    /// Bytes of the worker's reply (facts and diagnostics).
    pub reply: usize,
    /// Wall deadline of the whole job, from spawn to the reaped sandbox.
    pub wall: Duration,
}

impl Default for Limits {
    fn default() -> Self {
        Limits { address_space: 1 << 30, scratch: 64 << 20, reply: 8 << 20, wall: Duration::from_secs(10) }
    }
}

/// The fixed launcher, toolchain and environment of managed builds. Paths are absolute and refer
/// to the same location inside and outside the sandbox.
#[derive(Debug, Clone)]
pub struct Profile {
    /// The bubblewrap executable.
    pub bwrap: PathBuf,
    /// `agentlang-build-job`, the in-sandbox runner ([`job_main`]).
    pub runner: PathBuf,
    /// `agentlang-build-worker`.
    pub worker: PathBuf,
    /// Directory trees bound read-only, such as `/usr`.
    pub roots: Vec<PathBuf>,
    /// Symlinks created in the sandbox root, `(link, target)`, such as `/lib -> usr/lib`.
    pub links: Vec<(PathBuf, PathBuf)>,
    /// `PATH` of the job: where the worker finds the qualification tools.
    pub path: Vec<PathBuf>,
    /// The C compiler, `CC` of the job.
    pub cc: PathBuf,
    pub limits: Limits,
}

/// Tools the worker runs besides the compiler; each must exist on the profile's `PATH`.
pub const QUALIFICATION_TOOLS: [&str; 2] = ["nm", "objdump"];

const IN_RUNNER: &str = "/run/agentlang/job";
const IN_WORKER: &str = "/run/agentlang/worker";
const JOB_ROOT: &str = "/job";
const JOB_WORK: &str = "/job/work";
const JOB_TMP: &str = "/job/tmp";
const BUNDLE: &str = "candidate.albundle";
const MAGIC: &[u8; 8] = b"ALJOB1\n\0";
const STDERR_LIMIT: usize = 64 << 10;
/// Frame headers of the runner's stream besides reply and bundle bytes.
const FRAME_OVERHEAD: u64 = 64 << 10;
const MAX_BUNDLE_FILES: usize = 64;

impl Profile {
    /// The system toolchain under `/usr`: `/usr/bin/cc`, `PATH=/usr/bin`, and the top-level
    /// `/bin`, `/sbin`, `/lib`, `/lib64` entries mirrored (symlinks as symlinks, directories bound
    /// read-only).
    pub fn system(bwrap: impl Into<PathBuf>, runner: impl Into<PathBuf>, worker: impl Into<PathBuf>) -> Profile {
        let mut roots = vec![PathBuf::from("/usr")];
        let mut links = Vec::new();
        for top in ["/bin", "/sbin", "/lib", "/lib64"] {
            let top = Path::new(top);
            match fs::symlink_metadata(top) {
                Ok(m) if m.file_type().is_symlink() => {
                    if let Ok(target) = fs::read_link(top) { links.push((top.to_owned(), target)); }
                }
                Ok(m) if m.is_dir() => roots.push(top.to_owned()),
                _ => {}
            }
        }
        Profile {
            bwrap: bwrap.into(), runner: runner.into(), worker: worker.into(), roots, links,
            path: vec![PathBuf::from("/usr/bin")], cc: PathBuf::from("/usr/bin/cc"), limits: Limits::default(),
        }
    }

    /// Checks the profile before anything runs. `excluded` lists trees no bind may contain or lie
    /// in: the store, the runtime directory, the operator's home.
    pub fn validate(&self, excluded: &[&Path]) -> Result<(), Failure> {
        let refuse = |what: &str, path: &Path| Err(unavailable(format!("managed build profile: {what}"), json!({"path": path})));
        let absolute = |path: &Path| path.is_absolute()
            && !path.components().any(|c| matches!(c, Component::ParentDir));
        for (what, exe) in [("bubblewrap", &self.bwrap), ("job runner", &self.runner), ("worker", &self.worker)] {
            if !is_executable(exe) { return refuse(&format!("{what} is not an absolute executable file"), exe); }
        }
        let default = Limits::default();
        let l = &self.limits;
        if l.address_space == 0 || l.scratch == 0 || l.reply == 0 || l.wall.is_zero()
            || l.address_space > default.address_space || l.scratch > default.scratch || l.reply > default.reply || l.wall > default.wall {
            return Err(unavailable("managed build limits must be positive and within the release ceilings",
                json!({"limits": format!("{l:?}")})));
        }
        if self.roots.is_empty() { return refuse("no read-only toolchain root", Path::new("")); }
        let excluded: Vec<_> = excluded.iter().map(|p| fs::canonicalize(p).unwrap_or_else(|_| p.to_path_buf())).collect();
        let reserved = [Path::new("/proc"), Path::new("/dev"), Path::new("/run"), Path::new(JOB_ROOT)];
        for root in &self.roots {
            let Ok(canon) = fs::canonicalize(root) else { return refuse("cannot resolve toolchain root", root); };
            if !absolute(root) || canon.parent().is_none() || !canon.is_dir() {
                return refuse("toolchain root is not an absolute directory below /", root);
            }
            if reserved.iter().any(|r| [root.as_path(), &canon].iter().any(|p| p.starts_with(r) || r.starts_with(p))) {
                return refuse("toolchain root overlaps a sandbox-reserved path", root);
            }
            if excluded.iter().any(|ex| canon.starts_with(ex) || ex.starts_with(&canon)) {
                return refuse("toolchain root overlaps a private operator path", root);
            }
        }
        for (link, _) in &self.links {
            if !link.is_absolute() || link.parent() != Some(Path::new("/")) {
                return refuse("sandbox symlink must be a top-level absolute path", link);
            }
        }
        let bound = |p: &Path| self.roots.iter().any(|r| p.starts_with(r));
        if !absolute(&self.cc) || !bound(&self.cc) || !is_executable(&self.cc)
            || !self.cc.to_str().is_some_and(|s| !s.chars().any(char::is_whitespace)) {
            return refuse("C compiler is not a single executable inside a toolchain root", &self.cc);
        }
        for dir in &self.path {
            if !absolute(dir) || !bound(dir) || dir.as_os_str().as_bytes().contains(&b':') {
                return refuse("invalid PATH entry inside the toolchain profile", dir);
            }
        }
        for tool in QUALIFICATION_TOOLS {
            if !self.path.iter().any(|d| is_executable(&d.join(tool))) {
                return Err(unavailable(format!("qualification tool {tool} is not on the managed build PATH"),
                    json!({"tool": tool, "path": self.path})));
            }
        }
        Ok(())
    }

    fn bwrap_args(&self) -> Vec<std::ffi::OsString> {
        let mut a: Vec<std::ffi::OsString> = Vec::new();
        let mut push = |items: &[&std::ffi::OsStr]| a.extend(items.iter().map(|s| s.to_os_string()));
        let s = |x: &'static str| std::ffi::OsStr::new(x);
        push(&[s("--unshare-all"), s("--unshare-user"), s("--disable-userns"), s("--die-with-parent"),
            s("--new-session"), s("--cap-drop"), s("ALL"), s("--clearenv")]);
        let path = std::env::join_paths(&self.path).expect("validated managed PATH");
        for (k, v) in [("PATH", path.as_os_str()), ("CC", self.cc.as_os_str()), ("TMPDIR", s(JOB_TMP)),
            ("HOME", s(JOB_WORK)), ("LC_ALL", s("C")), ("LANG", s("C"))] {
            push(&[s("--setenv"), s(k), v]);
        }
        for root in &self.roots { push(&[s("--ro-bind"), root.as_os_str(), root.as_os_str()]); }
        for (link, target) in &self.links { push(&[s("--symlink"), target.as_os_str(), link.as_os_str()]); }
        push(&[s("--ro-bind"), self.runner.as_os_str(), s(IN_RUNNER), s("--ro-bind"), self.worker.as_os_str(), s(IN_WORKER)]);
        let size = self.limits.scratch.to_string();
        push(&[s("--proc"), s("/proc"), s("--dev"), s("/dev"), s("--size"), std::ffi::OsStr::new(&size), s("--tmpfs"), s(JOB_ROOT),
            s("--dir"), s(JOB_WORK), s("--dir"), s(JOB_TMP), s("--remount-ro"), s("/proc"), s("--remount-ro"), s("/dev"),
            s("--remount-ro"), s("/"),
            s("--chdir"), s(JOB_WORK), s(IN_RUNNER), s(IN_WORKER)]);
        a.push(self.limits.reply.to_string().into());
        a
    }
}

fn is_executable(path: &Path) -> bool {
    path.is_absolute() && fs::metadata(path).is_ok_and(|m| m.is_file() && m.permissions().mode() & 0o111 != 0)
}

fn unavailable(message: impl Into<String>, details: Value) -> Failure {
    reason(Failure::new(EXIT_DIAGNOSTICS, "E_CC_FAILED", message, details), "isolation_unavailable")
}

fn limit(which: &str, message: impl Into<String>, details: Value) -> Failure {
    reason(Failure::new(EXIT_DIAGNOSTICS, "E_CC_FAILED", message, details), "build_limit").with_detail("limit", which.into())
}

fn reason(f: Failure, reason: &str) -> Failure { f.with_detail("reason", reason.into()) }

/// What the worker verifies, and builds when the job publishes. Base text and grants come from
/// the supervisor's own host, never from client metadata.
#[derive(Debug, Clone, Serialize)]
#[serde(tag = "kind", rename_all = "snake_case")]
pub enum Job {
    Seed { source: String, granted: Vec<String> },
    Patch { base_source: String, base_ir_hash: Hash, granted: Vec<String>, source: String },
}

/// A completed job.
#[derive(Debug, Clone)]
pub struct Built {
    /// The worker's checked facts: `cell`, `ir_hash`, `state_type_hash`, `added_caps`.
    pub facts: Value,
    /// Compiler diagnostics (warnings) of the checked program.
    pub diagnostics: Vec<Value>,
    /// The published bundle directory, when the job built one.
    pub bundle: Option<PathBuf>,
}

/// A refused job: the structured error and any compiler diagnostics it retains.
#[derive(Debug, Clone)]
pub struct Rejected {
    pub failure: Failure,
    pub diagnostics: Vec<Value>,
}

impl From<Failure> for Rejected {
    fn from(failure: Failure) -> Self { Rejected { failure, diagnostics: Vec::new() } }
}

/// Runs one confined job. With `publish`, the worker builds and the verified bundle is published
/// at that path, which must not exist yet; without it, verification only (no native tool runs).
/// Nothing is published unless the whole job succeeded, and no process of the job survives.
pub fn run(profile: &Profile, job: &Job, publish: Option<&Path>, excluded: &[&Path]) -> Result<Built, Rejected> {
    profile.validate(excluded)?;
    if let Some(dest) = publish && fs::symlink_metadata(dest).is_ok() {
        return Err(Failure::new(EXIT_TARGET, "E_IO", "bundle destination already exists", json!({"path": dest})).into());
    }
    #[derive(Serialize)]
    struct Request<'a> {
        #[serde(flatten)]
        job: &'a Job,
        build: bool,
    }
    let request = encode_frame(&Request { job, build: publish.is_some() }, RESPONSE_FRAME_LIMIT)
        .map_err(|_| limit("request", "worker request exceeds its limit", json!({"bytes": RESPONSE_FRAME_LIMIT})))?;
    let out = spawn_and_wait(profile, request)?;
    let frame = parse_stream(&out, profile.limits)?;
    #[derive(Deserialize)]
    #[serde(deny_unknown_fields)]
    struct Reply {
        ok: bool,
        result: Option<Value>,
        error: Option<RpcError>,
        diagnostics: Vec<Value>,
    }
    let Reply { ok, result, error, diagnostics } = serde_json::from_slice(frame.reply)
        .map_err(|e| unavailable("invalid worker reply", json!({"cause": e.to_string()})))?;
    let facts = match (ok, frame.status, result, error) {
        (true, 0, Some(facts), None) if valid_facts(&facts) => facts,
        (false, exit @ (EXIT_DIAGNOSTICS | EXIT_TARGET | EXIT_REFUSED), None, Some(e)) if frame.files.is_empty() => {
            return Err(Rejected { failure: Failure::new(exit, e.code, e.message, Value::Object(e.details)), diagnostics });
        }
        _ => return Err(unavailable("worker status or payload contradicts its reply", json!({"status": frame.status})).into()),
    };
    let bundle = match publish {
        None if frame.files.is_empty() => None,
        None => return Err(unavailable("verify-only job returned an artifact", json!({})).into()),
        Some(dest) => Some(publish_bundle(dest, &frame.files, &facts, job)?),
    };
    Ok(Built { facts, diagnostics, bundle })
}

fn valid_facts(facts: &Value) -> bool {
    let hash = |key| facts[key].as_str().is_some_and(|s| s.parse::<Hash>().is_ok());
    facts["cell"].as_str().is_some_and(|s| !s.is_empty()) && hash("ir_hash") && hash("state_type_hash")
        && facts["added_caps"].as_array().is_some_and(|caps| caps.iter().all(Value::is_string) && caps.windows(2)
            .all(|p| p[0].as_str() < p[1].as_str()))
}

struct Output {
    stdout: Vec<u8>,
    stderr: Vec<u8>,
    status: ExitStatus,
}

/// Keeps at most `limit` bytes. Stdout overflow stops reading and marks the job for termination;
/// stderr overflow discards further data but keeps draining so diagnostics cannot stall the job.
fn reader(mut src: impl Read + Send + 'static, limit: u64, over: Option<Arc<AtomicBool>>) -> JoinHandle<io::Result<Vec<u8>>> {
    std::thread::spawn(move || {
        let mut buf = Vec::new();
        (&mut src).take(limit + 1).read_to_end(&mut buf)?;
        if buf.len() as u64 > limit {
            buf.truncate(limit as usize);
            match over {
                Some(flag) => flag.store(true, Ordering::SeqCst),
                None => { io::copy(&mut src, &mut io::sink())?; }
            }
        }
        Ok(buf)
    })
}

fn spawn_and_wait(profile: &Profile, request: Vec<u8>) -> Result<Output, Rejected> {
    let limits = profile.limits;
    let mut cmd = Command::new(&profile.bwrap);
    cmd.env_clear().args(profile.bwrap_args()).current_dir("/")
        .stdin(Stdio::piped()).stdout(Stdio::piped()).stderr(Stdio::piped());
    // SAFETY: only async-signal-safe calls run between fork and exec.
    unsafe { cmd.pre_exec(move || confine_child(&limits)); }
    let deadline = Instant::now() + limits.wall;
    let mut child = cmd.spawn().map_err(|e| unavailable(format!("cannot start bubblewrap: {e}"), json!({"path": profile.bwrap})))?;
    let mut stdin = child.stdin.take().expect("piped");
    let writer = std::thread::spawn(move || { let _ = stdin.write_all(&request); });
    let over = Arc::new(AtomicBool::new(false));
    let stream_limit = limits.reply as u64 + limits.scratch + FRAME_OVERHEAD;
    let out = reader(child.stdout.take().expect("piped"), stream_limit, Some(over.clone()));
    let err = reader(child.stderr.take().expect("piped"), STDERR_LIMIT as u64, None);
    let mut breach = None;
    let status = loop {
        match child.try_wait() {
            Ok(Some(status)) => break status,
            Ok(None) => {}
            Err(e) => { breach = Some(unavailable(format!("cannot wait for the build job: {e}"), json!({}))); break kill(&mut child); }
        }
        if over.load(Ordering::SeqCst) {
            breach = Some(limit("output", "build job output exceeds its limit", json!({"bytes": stream_limit})));
            break kill(&mut child);
        }
        let remaining = deadline.saturating_duration_since(Instant::now());
        if remaining.is_zero() {
            breach = Some(limit("wall", "build job exceeded its wall deadline", json!({"ms": limits.wall.as_millis() as u64})));
            break kill(&mut child);
        }
        std::thread::sleep(remaining.min(Duration::from_millis(5)));
    };
    // Bubblewrap binds the PID namespace's lifetime to its own and owns no extra pipe ends.
    let _ = writer.join();
    let join = |r: JoinHandle<io::Result<Vec<u8>>>| r.join().map_err(|_| io::Error::other("job pipe reader panicked"))?;
    let stdout = join(out);
    let stderr = join(err);
    if over.load(Ordering::SeqCst) && breach.is_none() {
        breach = Some(limit("output", "build job output exceeds its limit", json!({"bytes": stream_limit})));
    }
    match breach {
        Some(b) => Err(b.into()),
        None => {
            let pipe = |e| unavailable(format!("cannot read build job output: {e}"), json!({}));
            Ok(Output { stdout: stdout.map_err(pipe)?, stderr: stderr.map_err(pipe)?, status })
        }
    }
}

fn kill(child: &mut Child) -> ExitStatus {
    // Bubblewrap's PID-1 child dies with it (--die-with-parent), which tears down the namespace.
    let _ = child.kill();
    child.wait().unwrap_or_else(|_| ExitStatus::from_raw(9))
}

/// Runs in the forked child before `exec`: sets the job's resource ceilings and makes sure no
/// descriptor besides stdio survives into bubblewrap (an inherited agent, operator or host
/// control descriptor has no `FD_CLOEXEC`).
fn confine_child(limits: &Limits) -> io::Result<()> {
    let set = |resource, value: u64| {
        let lim = libc::rlimit { rlim_cur: value as libc::rlim_t, rlim_max: value as libc::rlim_t };
        // SAFETY: plain system call with a valid pointer.
        if unsafe { libc::setrlimit(resource, &lim) } != 0 { return Err(io::Error::last_os_error()); }
        Ok(())
    };
    set(libc::RLIMIT_AS, limits.address_space)?;
    set(libc::RLIMIT_FSIZE, limits.scratch)?;
    set(libc::RLIMIT_CORE, 0)?;
    // SAFETY: close_range only changes descriptor flags, including descriptors above RLIMIT_NOFILE.
    if unsafe { libc::syscall(libc::SYS_close_range, 3u32, u32::MAX, libc::CLOSE_RANGE_CLOEXEC) } != 0 {
        return Err(io::Error::last_os_error());
    }
    Ok(())
}

struct Frame<'a> {
    status: u8,
    reply: &'a [u8],
    files: Vec<(&'a str, &'a [u8])>,
}

struct Cursor<'a>(&'a [u8]);

impl<'a> Cursor<'a> {
    fn take(&mut self, n: usize) -> Option<&'a [u8]> {
        if self.0.len() < n { return None; }
        let (head, tail) = self.0.split_at(n);
        self.0 = tail;
        Some(head)
    }
    fn u32(&mut self) -> Option<u32> { self.take(4).map(|b| u32::from_le_bytes(b.try_into().unwrap())) }
    fn u64(&mut self) -> Option<u64> { self.take(8).map(|b| u64::from_le_bytes(b.try_into().unwrap())) }
    fn bytes(&mut self) -> Option<&'a [u8]> { let n = usize::try_from(self.u64()?).ok()?; self.take(n) }
}

fn parse_stream(out: &Output, limits: Limits) -> Result<Frame<'_>, Rejected> {
    let stderr = String::from_utf8_lossy(&out.stderr);
    let broken = |why: &str| unavailable(format!("build sandbox failed: {why}"),
        json!({"status": out.status.code(), "signal": out.status.signal(), "stderr": stderr}));
    let mut c = Cursor(&out.stdout);
    if c.take(MAGIC.len()) != Some(MAGIC.as_slice()) { return Err(broken("the job runner never started").into()); }
    let mut frame = Frame { status: 0, reply: &[], files: Vec::new() };
    let mut have_reply = false;
    let mut artifact_bytes = 0u64;
    loop {
        match c.take(1).map(|t| t[0]) {
            Some(b'R') if !have_reply => {
                frame.status = c.u32().and_then(|code| u8::try_from(code).ok())
                    .ok_or_else(|| broken("invalid worker status"))?;
                frame.reply = c.bytes().ok_or_else(|| broken("truncated reply"))?;
                if frame.reply.len() > limits.reply {
                    return Err(limit("reply", "worker reply exceeds its limit", json!({"bytes": limits.reply})).into());
                }
                have_reply = true;
            }
            Some(b'F') if have_reply => {
                let name = c.bytes().ok_or_else(|| broken("truncated artifact"))?;
                let name = std::str::from_utf8(name).ok().filter(|n| valid_name(n)).ok_or_else(|| broken("invalid artifact name"))?;
                if frame.files.len() >= MAX_BUNDLE_FILES || frame.files.iter().any(|&(n, _)| n == name) {
                    return Err(broken("invalid artifact set").into());
                }
                let bytes = c.bytes().ok_or_else(|| broken("truncated artifact"))?;
                artifact_bytes += bytes.len() as u64;
                if artifact_bytes > limits.scratch {
                    return Err(limit("scratch", "returned bundle exceeds the scratch limit", json!({"bytes": limits.scratch})).into());
                }
                frame.files.push((name, bytes));
            }
            Some(b'X') => {
                let e: Value = c.bytes().and_then(|b| serde_json::from_slice(b).ok()).ok_or_else(|| broken("malformed runner error"))?;
                if !c.0.is_empty() || !out.status.success() { return Err(broken("trailing runner output").into()); }
                let which = e["limit"].as_str().unwrap_or("job");
                let message = e["message"].as_str().unwrap_or("build job failed").to_string();
                let details = e["details"].clone();
                return Err(match e["reason"].as_str() {
                    Some("build_limit") => limit(which, message, details),
                    _ => unavailable(message, details),
                }.into());
            }
            Some(b'E') if have_reply && c.0.is_empty() => break,
            _ => return Err(broken("malformed job stream").into()),
        }
    }
    if !out.status.success() { return Err(broken("the job runner failed").into()); }
    Ok(frame)
}

fn valid_name(name: &str) -> bool {
    !name.is_empty() && name.len() <= 255 && !name.starts_with('.')
        && name.bytes().all(|b| b.is_ascii_alphanumeric() || matches!(b, b'.' | b'_' | b'-'))
}

static PARTIAL: AtomicU64 = AtomicU64::new(0);

/// Check the exact bundle set and its lineage before writing to the private staging area.
fn publish_bundle(dest: &Path, files: &[(&str, &[u8])], facts: &Value, job: &Job) -> Result<PathBuf, Rejected> {
    let get = |name| files.iter().find(|&&(n, _)| n == name).map(|&(_, b)| b);
    let invalid = |message| unavailable(message, json!({}));
    let manifest = al_ir::parse_manifest(get("manifest.json").ok_or_else(|| invalid("returned bundle has no manifest"))?)
        .map_err(|e| unavailable("returned bundle has an invalid manifest", json!({"cause": e})))?;
    if !manifest.binary.as_deref().and_then(get).is_some_and(|b| b.starts_with(b"\x7fELF")) {
        return Err(invalid("returned bundle lacks its native binary").into());
    }
    let (base, granted) = match job {
        Job::Seed { granted, .. } => (None, granted),
        Job::Patch { base_ir_hash, granted, .. } => (Some(base_ir_hash.as_str()), granted),
    };
    let delta = manifest.caps.iter().filter(|cap| !granted.contains(cap)).map(String::as_str);
    if manifest.cell_name != facts["cell"] || manifest.ir_hash != facts["ir_hash"]
        || manifest.state_type_hash != facts["state_type_hash"] || manifest.base_ir_hash.as_deref() != base
        || !facts["added_caps"].as_array().is_some_and(|caps| delta.map(Some).eq(caps.iter().map(Value::as_str))) {
        return Err(invalid("returned bundle does not match the checked program").into());
    }
    let digest = |bytes: &[u8]| format!("{:x}", Sha256::digest(bytes));
    if files.len() != 6
        || get("ir.json").is_none_or(|b| digest(b) != manifest.ir_hash)
        || get("generated.c").is_none_or(|b| Some(digest(b)) != manifest.bundle_hash)
        || get("agentlang_rt.h").is_none_or(|b| b.is_empty())
        || get("source.al").is_none_or(|b| b.is_empty() || b.len() > SOURCE_LIMIT || b.contains(&0) || std::str::from_utf8(b).is_err()) {
        return Err(invalid("returned bundle files are missing or inconsistent").into());
    }
    let parent = dest.parent().filter(|p| !p.as_os_str().is_empty()).unwrap_or(Path::new("."));
    let name = dest.file_name().ok_or_else(|| Failure::new(EXIT_TARGET, "E_IO", "invalid bundle destination", json!({"path": dest})))?;
    let tmp = parent.join(format!(".{}.partial-{}-{}", name.to_string_lossy(), std::process::id(), PARTIAL.fetch_add(1, Ordering::Relaxed)));
    let io = |path: &Path, action: &str, e: io::Error| Rejected::from(Failure::io(path, action, &e));
    fs::DirBuilder::new().mode(0o700).create(&tmp).map_err(|e| io(&tmp, "create", e))?;
    let result = (|| {
        for (file, bytes) in files {
            let path = tmp.join(file);
            let mut f = fs::OpenOptions::new().write(true).create_new(true).mode(0o600).open(&path).map_err(|e| io(&path, "create", e))?;
            f.write_all(bytes).and_then(|_| f.sync_all()).map_err(|e| io(&path, "write", e))?;
        }
        fs::File::open(&tmp).and_then(|d| d.sync_all()).map_err(|e| io(&tmp, "sync", e))?;
        // This is transient staging, not a durable generation. Rename is the last fallible step.
        rename_noreplace(&tmp, dest).map_err(|e| io(dest, "publish", e))
    })();
    if let Err(e) = result {
        let _ = fs::remove_dir_all(&tmp);
        return Err(e);
    }
    Ok(dest.to_path_buf())
}

fn rename_noreplace(from: &Path, to: &Path) -> io::Result<()> {
    let cstr = |p: &Path| std::ffi::CString::new(p.as_os_str().as_bytes()).map_err(|_| io::Error::from(io::ErrorKind::InvalidInput));
    let (a, b) = (cstr(from)?, cstr(to)?);
    // SAFETY: valid NUL-terminated paths.
    let r = unsafe { libc::renameat2(libc::AT_FDCWD, a.as_ptr(), libc::AT_FDCWD, b.as_ptr(), libc::RENAME_NOREPLACE) };
    if r == 0 { Ok(()) } else { Err(io::Error::last_os_error()) }
}

// ---------------------------------------------------------------------------------------------
// Inside the sandbox.

/// Entry point of `agentlang-build-job`, which the supervisor runs as the sandbox's command:
/// `agentlang-build-job WORKER REPLY_LIMIT`. Stdin passes through to the worker; stdout carries
/// the magic, then `R` (status, reply), one `F` (name, bytes) per bundle file and `E`, or an `X`
/// error record. All lengths are little-endian; byte strings carry a `u64` length.
pub fn job_main() -> ExitCode {
    let args: Vec<_> = std::env::args_os().skip(1).collect();
    let mut out = io::stdout().lock();
    if out.write_all(MAGIC).and_then(|_| out.flush()).is_err() { return ExitCode::FAILURE; }
    let parsed = match args.as_slice() {
        [worker, reply] => reply.to_str().and_then(|r| r.parse::<usize>().ok()).map(|r| (PathBuf::from(worker), r)),
        _ => None,
    };
    let Some((worker, reply_limit)) = parsed else {
        return emit_error(&mut out, "isolation_unavailable", "job", "job runner usage: WORKER REPLY_LIMIT", json!({}));
    };
    match runner(&mut out, &worker, reply_limit) {
        Ok(()) => ExitCode::SUCCESS,
        Err((r, which, message, details)) => emit_error(&mut out, r, which, &message, details),
    }
}

type RunnerError = (&'static str, &'static str, String, Value);

fn emit_error(out: &mut impl Write, reason: &str, which: &str, message: &str, details: Value) -> ExitCode {
    let body = serde_json::to_vec(&json!({"reason": reason, "limit": which, "message": message, "details": details})).unwrap_or_default();
    let ok = out.write_all(b"X").and_then(|_| out.write_all(&(body.len() as u64).to_le_bytes()))
        .and_then(|_| out.write_all(&body)).and_then(|_| out.flush());
    if ok.is_ok() { ExitCode::SUCCESS } else { ExitCode::FAILURE }
}

fn write_bytes(out: &mut impl Write, bytes: &[u8]) -> io::Result<()> {
    out.write_all(&(bytes.len() as u64).to_le_bytes())?;
    out.write_all(bytes)
}

/// Errors the worker reports when the scratch filesystem or the file-size ceiling is exhausted
/// (`ENOSPC`, `EFBIG` under `LC_ALL=C`).
fn scratch_exhausted(reply: &Value) -> bool {
    let e = &reply["error"];
    matches!(e["code"].as_str(), Some("E_IO" | "E_CC_FAILED")) && {
        let text = format!("{} {}", e["message"], e["details"]);
        text.contains("No space left on device") || text.contains("File too large")
    }
}

fn runner(out: &mut impl Write, worker: &Path, reply_limit: usize) -> Result<(), RunnerError> {
    let sandbox = |message: String| ("isolation_unavailable", "job", message, json!({}));
    let mut child = Command::new(worker).current_dir(JOB_WORK).stdin(Stdio::inherit()).stdout(Stdio::piped())
        .stderr(Stdio::inherit()).spawn().map_err(|e| sandbox(format!("cannot start the worker: {e}")))?;
    let mut reply = Vec::new();
    let read = child.stdout.take().expect("piped").take(reply_limit as u64 + 1).read_to_end(&mut reply);
    if reply.len() > reply_limit {
        let _ = child.kill();
        let _ = child.wait();
        return Err(("build_limit", "reply", "worker reply exceeds its limit".into(), json!({"bytes": reply_limit})));
    }
    let status = child.wait().map_err(|e| sandbox(format!("cannot wait for the worker: {e}")))?;
    if status.signal() == Some(libc::SIGXFSZ) {
        return Err(("build_limit", "scratch", "worker exceeded the file size limit".into(), json!({})));
    }
    if let Some(signal @ (libc::SIGABRT | libc::SIGSEGV)) = status.signal() {
        // The allocator and stack-overflow handler may terminate without a reply.
        return Err(("build_limit", "resource", "worker terminated by a signal".into(), json!({"signal": signal})));
    }
    if let Some(signal) = status.signal() {
        return Err(("isolation_unavailable", "job", "worker terminated unexpectedly".into(), json!({"signal": signal})));
    }
    read.map_err(|e| sandbox(format!("cannot read the worker reply: {e}")))?;
    let parsed: Value = serde_json::from_slice(&reply).map_err(|_| sandbox("worker reply is not JSON".into()))?;
    if parsed["ok"] == false && scratch_exhausted(&parsed) {
        return Err(("build_limit", "scratch", "build job exhausted its scratch space".into(), json!({"error": parsed["error"]})));
    }
    let code = status.code().unwrap_or(-1) as u32;
    let io = |e: io::Error| sandbox(format!("cannot write the job stream: {e}"));
    out.write_all(b"R").and_then(|_| out.write_all(&code.to_le_bytes())).and_then(|_| write_bytes(out, &reply)).map_err(io)?;
    let bundle = Path::new(JOB_WORK).join(BUNDLE);
    let bundle_io = |e: io::Error| sandbox(format!("cannot read the returned bundle: {e}"));
    let has_bundle = || match fs::symlink_metadata(&bundle) {
        Ok(meta) if meta.is_dir() => Ok(true),
        Ok(_) => Err(sandbox("returned bundle is not a directory".into())),
        Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(false),
        Err(e) => Err(bundle_io(e)),
    };
    if parsed["ok"] == true && has_bundle()? {
        for (i, entry) in fs::read_dir(&bundle).map_err(bundle_io)?.enumerate() {
            let entry = entry.map_err(bundle_io)?;
            let name = entry.file_name();
            let name = name.to_str().filter(|n| valid_name(n) && i < MAX_BUNDLE_FILES)
                .ok_or_else(|| sandbox("bundle contains an unexpected entry".into()))?;
            let mut f = fs::OpenOptions::new().read(true).custom_flags(libc::O_NOFOLLOW | libc::O_NONBLOCK)
                .open(entry.path()).map_err(bundle_io)?;
            let meta = f.metadata().map_err(bundle_io)?;
            if !meta.is_file() { return Err(sandbox("bundle contains an unexpected entry".into())); }
            out.write_all(b"F").and_then(|_| write_bytes(out, name.as_bytes()))
                .and_then(|_| out.write_all(&meta.len().to_le_bytes())).map_err(io)?;
            let copied = io::copy(&mut (&mut f).take(meta.len()), out).map_err(io)?;
            if copied != meta.len() { return Err(sandbox("bundle file changed while it was returned".into())); }
        }
    }
    out.write_all(b"E").and_then(|_| out.flush()).map_err(io)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::output::Ctx;
    use crate::pipeline::{self, Scratch};

    #[test]
    fn returned_frame_enforces_separate_reply_and_artifact_budgets() {
        let frame = |reply: &[u8], files: &[(&str, &[u8])]| {
            let mut stdout = MAGIC.to_vec();
            stdout.extend_from_slice(b"R");
            stdout.extend_from_slice(&0u32.to_le_bytes());
            write_bytes(&mut stdout, reply).unwrap();
            for &(name, bytes) in files {
                stdout.push(b'F');
                write_bytes(&mut stdout, name.as_bytes()).unwrap();
                write_bytes(&mut stdout, bytes).unwrap();
            }
            stdout.push(b'E');
            Output { stdout, stderr: vec![], status: ExitStatus::from_raw(0) }
        };
        let limits = Limits { reply: 5, scratch: 8, ..Limits::default() };
        assert!(parse_stream(&frame(b"12345", &[("one", b"12345"), ("two", b"123")]), limits).is_ok());
        for (out, which) in [
            (frame(b"123456", &[]), "reply"),
            (frame(b"12345", &[("one", b"12345"), ("two", b"1234")]), "scratch"),
        ] {
            let Err(rejected) = parse_stream(&out, limits) else { panic!("accepted oversized {which}") };
            assert_eq!(rejected.failure.code, "E_CC_FAILED");
            assert_eq!(rejected.failure.details["reason"], "build_limit");
            assert_eq!(rejected.failure.details["limit"], which);
        }
    }

    #[test]
    fn incomplete_or_mismatched_bundle_is_not_published() {
        let scratch = Scratch::new("managed-handoff").unwrap();
        let source = include_str!("../tests/fixtures/counter.al");
        let mut ctx = Ctx::new(true, None);
        let ast = pipeline::parse_bytes(&mut ctx, source.as_bytes(), "<seed>").unwrap();
        let ir = pipeline::check(&mut ctx, ast).unwrap();
        let report = pipeline::build(&ir, &scratch.0).unwrap();
        let job = Job::Seed { source: source.into(), granted: vec![] };
        let facts = json!({"cell": report.manifest.cell_name, "ir_hash": report.manifest.ir_hash,
            "state_type_hash": report.manifest.state_type_hash, "added_caps": []});
        let files: Vec<_> = fs::read_dir(&scratch.0).unwrap().map(|entry| {
            let entry = entry.unwrap();
            (entry.file_name().into_string().unwrap(), fs::read(entry.path()).unwrap())
        }).collect();
        let mut files: Vec<_> = files.iter().map(|(n, b)| (n.as_str(), b.as_slice())).collect();
        let dest = scratch.0.join("publish");
        let reject = |files: &[(&str, &[u8])]| {
            let r = publish_bundle(&dest, files, &facts, &job).unwrap_err();
            assert_eq!(r.failure.details["reason"], "isolation_unavailable");
            assert!(!dest.exists());
        };
        let source_index = files.iter().position(|(n, _)| *n == "source.al").unwrap();
        let source_file = files.swap_remove(source_index);
        reject(&files);
        files.push(source_file);
        files.iter_mut().find(|(n, _)| *n == "ir.json").unwrap().1 = b"{}";
        reject(&files);
    }
}
