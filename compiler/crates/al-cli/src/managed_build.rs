//! Confined managed build jobs (DESIGN.md §8.5.1, "Build and grants").
//!
//! The supervisor runs every verification and native build of untrusted source as one disposable
//! job inside a fixed, operator-selected bubblewrap profile:
//!
//! - every namespace is unshared (no network, no host IPC, a private PID namespace whose teardown
//!   kills every descendant), user namespaces cannot be nested, all capabilities are dropped and the
//!   environment is replaced by the supervisor's fixed one;
//! - the toolchain roots, the job runner and the worker are bound read-only; the only writable
//!   location is a private, size-limited tmpfs at `/job`, gone when the job ends; no store,
//!   runtime directory, home or operator descriptor is ever bound or inherited;
//! - each process inherits a 1 GiB address-space ceiling, the whole job a 10 s wall deadline.
//!
//! Inside the sandbox [`job_main`] runs the worker and returns its bounded reply and the verified
//! bundle over stdout, the only channel out. The supervisor publishes that bundle into operator
//! storage by temporary directory + `rename`, and only after the job succeeded completely. A
//! missing namespace, tool or profile refuses the job (`isolation_unavailable`); there is no
//! unconfined fallback.

use std::fs;
use std::io::{self, Read, Write};
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::{DirBuilderExt, OpenOptionsExt, PermissionsExt};
use std::os::unix::process::{CommandExt, ExitStatusExt};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, ExitCode, ExitStatus, Stdio};
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::thread::JoinHandle;
use std::time::{Duration, Instant};

use serde::Serialize;
use serde_json::{Value, json};

use crate::managed_wire::Hash;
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
        for root in &self.roots {
            if !root.is_absolute() || root.parent().is_none() || !root.is_dir() {
                return refuse("toolchain root is not an absolute directory below /", root);
            }
            let reserved = [Path::new("/proc"), Path::new("/dev"), Path::new("/run"), Path::new(JOB_ROOT)];
            if reserved.iter().any(|r| root.starts_with(r) || r.starts_with(root)) {
                return refuse("toolchain root overlaps a sandbox-reserved path", root);
            }
            for ex in excluded {
                let ex = fs::canonicalize(ex).unwrap_or_else(|_| ex.to_path_buf());
                let canon = fs::canonicalize(root).unwrap_or_else(|_| root.clone());
                if canon.starts_with(&ex) || ex.starts_with(&canon) {
                    return refuse("toolchain root overlaps a private operator path", root);
                }
            }
        }
        for (link, _) in &self.links {
            if !link.is_absolute() || link.parent() != Some(Path::new("/")) {
                return refuse("sandbox symlink must be a top-level absolute path", link);
            }
        }
        let bound = |p: &Path| self.roots.iter().any(|r| p.starts_with(r));
        if !self.cc.is_absolute() || !bound(&self.cc) || !is_executable(&self.cc) {
            return refuse("C compiler is not an executable inside a toolchain root", &self.cc);
        }
        for dir in &self.path {
            if !dir.is_absolute() || !bound(dir) { return refuse("PATH entry is not inside a toolchain root", dir); }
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
        let path = std::env::join_paths(&self.path).unwrap_or_default();
        for (k, v) in [("PATH", path.as_os_str()), ("CC", self.cc.as_os_str()), ("TMPDIR", s(JOB_TMP)),
            ("HOME", s(JOB_WORK)), ("LC_ALL", s("C")), ("LANG", s("C"))] {
            push(&[s("--setenv"), s(k), v]);
        }
        for root in &self.roots { push(&[s("--ro-bind"), root.as_os_str(), root.as_os_str()]); }
        for (link, target) in &self.links { push(&[s("--symlink"), target.as_os_str(), link.as_os_str()]); }
        push(&[s("--ro-bind"), self.runner.as_os_str(), s(IN_RUNNER), s("--ro-bind"), self.worker.as_os_str(), s(IN_WORKER)]);
        let size = self.limits.scratch.to_string();
        push(&[s("--proc"), s("/proc"), s("--dev"), s("/dev"), s("--size"), std::ffi::OsStr::new(&size), s("--tmpfs"), s(JOB_ROOT),
            s("--dir"), s(JOB_WORK), s("--dir"), s(JOB_TMP), s("--remount-ro"), s("/dev"), s("--remount-ro"), s("/"),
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
    let mut request = serde_json::to_value(job).map_err(|e| Failure::internal(format!("cannot encode build job: {e}")))?;
    request["build"] = publish.is_some().into();
    let request = serde_json::to_vec(&request).map_err(|e| Failure::internal(format!("cannot encode build job: {e}")))?;
    let out = spawn_and_wait(profile, request)?;
    let frame = parse_stream(&out)?;
    let reply: Value = serde_json::from_slice(&frame.reply)
        .map_err(|e| unavailable("worker reply is not JSON", json!({"cause": e.to_string()})))?;
    let ok = reply.get("ok").and_then(Value::as_bool)
        .ok_or_else(|| unavailable("worker reply lacks ok", json!({})))?;
    let diagnostics = match reply.get("diagnostics") {
        Some(Value::Array(d)) => d.clone(),
        _ => return Err(unavailable("worker reply lacks diagnostics", json!({})).into()),
    };
    if ok != (frame.status == 0) {
        return Err(unavailable("worker exit status contradicts its reply", json!({"status": frame.status})).into());
    }
    if !ok {
        let e = reply.get("error").cloned().unwrap_or(Value::Null);
        let code = e.get("code").and_then(Value::as_str).unwrap_or("E_INTERNAL").to_string();
        let message = e.get("message").and_then(Value::as_str).unwrap_or("build job failed").to_string();
        let details = e.get("details").cloned().filter(Value::is_object).unwrap_or_else(|| json!({}));
        let exit = u8::try_from(frame.status).ok().filter(|s| [EXIT_DIAGNOSTICS, EXIT_TARGET, EXIT_REFUSED].contains(s))
            .unwrap_or(EXIT_DIAGNOSTICS);
        if !frame.files.is_empty() { return Err(unavailable("failed worker returned an artifact", json!({})).into()); }
        return Err(Rejected { failure: Failure::new(exit, code, message, details), diagnostics });
    }
    let facts = reply.get("result").cloned().filter(Value::is_object)
        .ok_or_else(|| unavailable("worker reply lacks result facts", json!({})))?;
    let bundle = match publish {
        None if frame.files.is_empty() => None,
        None => return Err(unavailable("verify-only job returned an artifact", json!({})).into()),
        Some(dest) => Some(publish_bundle(dest, &frame.files, &facts)?),
    };
    Ok(Built { facts, diagnostics, bundle })
}

struct Output {
    stdout: Vec<u8>,
    stderr: Vec<u8>,
    status: ExitStatus,
}

/// Bounded reader: keeps at most `limit` bytes, sets `over` and stops reading at the first byte
/// past it. A stopped reader leaves the writer blocked until the job is killed.
fn reader(mut src: impl Read + Send + 'static, limit: u64, over: Option<Arc<AtomicBool>>) -> JoinHandle<Vec<u8>> {
    std::thread::spawn(move || {
        let mut buf = Vec::new();
        let _ = (&mut src).take(limit + 1).read_to_end(&mut buf);
        if buf.len() as u64 > limit {
            buf.truncate(limit as usize);
            match over {
                Some(flag) => flag.store(true, Ordering::SeqCst),
                None => { let _ = io::copy(&mut src, &mut io::sink()); }
            }
        }
        buf
    })
}

fn spawn_and_wait(profile: &Profile, request: Vec<u8>) -> Result<Output, Rejected> {
    let limits = profile.limits;
    let mut cmd = Command::new(&profile.bwrap);
    cmd.env_clear().args(profile.bwrap_args()).current_dir("/")
        .stdin(Stdio::piped()).stdout(Stdio::piped()).stderr(Stdio::piped());
    // SAFETY: only async-signal-safe calls (setrlimit, syscall, fcntl) run between fork and exec.
    unsafe { cmd.pre_exec(move || confine_child(&limits)); }
    let mut child = cmd.spawn().map_err(|e| unavailable(format!("cannot start bubblewrap: {e}"), json!({"path": profile.bwrap})))?;
    let started = Instant::now();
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
        if started.elapsed() >= limits.wall {
            breach = Some(limit("wall", "build job exceeded its wall deadline", json!({"ms": limits.wall.as_millis() as u64})));
            break kill(&mut child);
        }
        std::thread::sleep(Duration::from_millis(5));
    };
    // The sandbox's PID namespace is gone once bubblewrap is reaped; its pipes are closed.
    let _ = writer.join();
    let stdout = out.join().unwrap_or_default();
    let stderr = err.join().unwrap_or_default();
    if over.load(Ordering::SeqCst) && breach.is_none() {
        breach = Some(limit("output", "build job output exceeds its limit", json!({"bytes": stream_limit})));
    }
    match breach {
        Some(b) => Err(b.into()),
        None => Ok(Output { stdout, stderr, status }),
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
    // SAFETY: close_range only changes descriptor flags.
    let r = unsafe { libc::syscall(libc::SYS_close_range, 3u32, u32::MAX, libc::CLOSE_RANGE_CLOEXEC) };
    if r != 0 {
        let mut nofile = libc::rlimit { rlim_cur: 0, rlim_max: 0 };
        // SAFETY: valid pointer.
        unsafe { libc::getrlimit(libc::RLIMIT_NOFILE, &mut nofile) };
        let top = nofile.rlim_cur.clamp(1024, 1 << 20) as libc::c_int;
        for fd in 3..top {
            // SAFETY: fcntl on any descriptor number is harmless; EBADF is ignored.
            unsafe {
                let flags = libc::fcntl(fd, libc::F_GETFD);
                if flags >= 0 && libc::fcntl(fd, libc::F_SETFD, flags | libc::FD_CLOEXEC) != 0 {
                    return Err(io::Error::last_os_error());
                }
            }
        }
    }
    Ok(())
}

struct Frame {
    status: i32,
    reply: Vec<u8>,
    files: Vec<(String, Vec<u8>)>,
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

fn parse_stream(out: &Output) -> Result<Frame, Rejected> {
    let stderr = String::from_utf8_lossy(&out.stderr).into_owned();
    let broken = |why: &str| unavailable(format!("build sandbox failed: {why}"),
        json!({"status": out.status.code(), "signal": out.status.signal(), "stderr": stderr}));
    let mut c = Cursor(&out.stdout);
    if c.take(MAGIC.len()) != Some(MAGIC.as_slice()) { return Err(broken("the job runner never started").into()); }
    let mut frame = Frame { status: -1, reply: Vec::new(), files: Vec::new() };
    let mut have_reply = false;
    loop {
        match c.take(1).map(|t| t[0]) {
            Some(b'R') if !have_reply => {
                frame.status = c.u32().ok_or_else(|| broken("truncated reply"))? as i32;
                frame.reply = c.bytes().ok_or_else(|| broken("truncated reply"))?.to_vec();
                have_reply = true;
            }
            Some(b'F') if have_reply => {
                let name = c.bytes().ok_or_else(|| broken("truncated artifact"))?;
                let name = std::str::from_utf8(name).ok().filter(|n| valid_name(n)).ok_or_else(|| broken("invalid artifact name"))?;
                if frame.files.len() >= MAX_BUNDLE_FILES || frame.files.iter().any(|(n, _)| n == name) {
                    return Err(broken("invalid artifact set").into());
                }
                let bytes = c.bytes().ok_or_else(|| broken("truncated artifact"))?;
                frame.files.push((name.to_string(), bytes.to_vec()));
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

/// Publishes the returned bundle: a private temporary sibling directory, every file synced, then
/// one no-replace `rename` and a directory sync. A failure leaves nothing at `dest`.
fn publish_bundle(dest: &Path, files: &[(String, Vec<u8>)], facts: &Value) -> Result<PathBuf, Rejected> {
    let get = |name: &str| files.iter().find(|(n, _)| n == name).map(|(_, b)| b);
    let manifest: Value = get("manifest.json").and_then(|b| serde_json::from_slice(b).ok())
        .ok_or_else(|| unavailable("returned bundle has no valid manifest", json!({})))?;
    if !manifest["binary"].as_str().is_some_and(|b| valid_name(b) && get(b).is_some()) {
        return Err(unavailable("returned bundle lacks its binary", json!({})).into());
    }
    if manifest["ir_hash"] != facts["ir_hash"] {
        return Err(unavailable("returned bundle does not match the checked program", json!({})).into());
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
        rename_noreplace(&tmp, dest).map_err(|e| io(dest, "publish", e))?;
        fs::File::open(parent).and_then(|d| d.sync_all()).map_err(|e| io(parent, "sync", e))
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
    if let Some(signal) = status.signal() {
        // Resource ceilings end the worker by a signal: allocation failure aborts, RLIMIT_FSIZE
        // raises SIGXFSZ, stack exhaustion faults.
        return Err(("build_limit", "resource", "worker terminated by a signal".into(), json!({"signal": signal})));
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
    if parsed["ok"] == true && bundle.exists() {
        let mut entries = fs::read_dir(&bundle).map_err(|e| sandbox(format!("cannot list the bundle: {e}")))?
            .collect::<Result<Vec<_>, _>>().map_err(|e| sandbox(format!("cannot list the bundle: {e}")))?;
        entries.sort_by_key(|e| e.file_name());
        for entry in entries {
            let meta = fs::symlink_metadata(entry.path()).map_err(|e| sandbox(format!("cannot read the bundle: {e}")))?;
            let name = entry.file_name();
            let name = name.to_str().filter(|n| valid_name(n) && meta.is_file())
                .ok_or_else(|| sandbox("bundle contains an unexpected entry".into()))?.to_string();
            let mut f = fs::File::open(entry.path()).map_err(|e| sandbox(format!("cannot read the bundle: {e}")))?;
            out.write_all(b"F").and_then(|_| write_bytes(out, name.as_bytes()))
                .and_then(|_| out.write_all(&meta.len().to_le_bytes())).map_err(io)?;
            let copied = io::copy(&mut (&mut f).take(meta.len()), out).map_err(io)?;
            if copied != meta.len() { return Err(sandbox("bundle file changed while it was returned".into())); }
        }
    }
    out.write_all(b"E").and_then(|_| out.flush()).map_err(io)
}
