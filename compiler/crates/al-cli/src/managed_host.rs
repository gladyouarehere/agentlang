//! Single-owner lifecycle of the private v1 child. The daemon serializes these methods
//! with proposal dispatch; no agent request selects a host, native path, grant or limit.

mod rpc;
pub use rpc::{CommitFact, PatchOutcome};

#[path = "managed_recovery.rs"]
pub(crate) mod recovery;

use crate::managed_ledger::{Identity, Ledger, RestartEvent};
use crate::managed_wire::{read_response_line, CheckpointResult, Hash, InspectResult, ResumeResult, RpcError, ServiceStatus, SkippedExec, SourceResult, StateParams, StateResult, SOURCE_LIMIT};
use rpc::Rpc;
use serde::Deserialize;
use std::fs::{self, DirBuilder};
use std::io::{self, BufReader};
use std::os::fd::{AsRawFd, OwnedFd};
use std::os::unix::fs::{DirBuilderExt, MetadataExt};
use std::os::unix::net::UnixStream;
use std::os::unix::process::CommandExt;
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::time::{Duration, Instant};

const RETRY: [Duration; 3] = [Duration::from_millis(100), Duration::from_secs(1), Duration::from_secs(5)];
const HEALTHY: Duration = Duration::from_secs(60);

fn invalid(message: &'static str) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, message)
}

/// Operator-side result of a successful managed seed build, in the builder's private
/// output directory. A manifest is a consistency check, not authentication of a native file.
#[derive(Clone, Debug)]
pub struct Seed {
    pub identity: Identity,
    pub binary: PathBuf,
}

impl Seed {
    fn validate(&self) -> io::Result<()> {
        #[derive(Deserialize)]
        struct Manifest { cell_name: String, ir_hash: String, caps: Vec<String>, binary: String, base_ir_hash: Option<String> }
        let dir = self.binary.parent().ok_or_else(|| invalid("missing seed bundle"))?;
        let manifest: Manifest = serde_json::from_reader(fs::File::open(dir.join("manifest.json"))?)?;
        if manifest.cell_name != self.identity.cell || manifest.ir_hash != self.identity.seed_hash.as_str()
            || manifest.base_ir_hash.is_some() || self.binary.file_name().and_then(|n| n.to_str()) != Some(&manifest.binary)
            || !manifest.caps.iter().all(|cap| self.identity.seed_grants.contains(cap))
            || fs::metadata(dir.join("source.al"))?.len() > SOURCE_LIMIT as u64
        {
            return Err(invalid("seed does not match verified build"));
        }
        Ok(())
    }
}

fn private_dir(path: &Path) -> io::Result<()> {
    match DirBuilder::new().mode(0o700).create(path) {
        Ok(()) => Ok(()),
        Err(e) if e.kind() == io::ErrorKind::AlreadyExists => {
            let m = fs::symlink_metadata(path)?;
            if m.is_dir() && m.uid() == unsafe { libc::geteuid() } && m.mode() & 0o7777 == 0o700 {
                Ok(())
            } else {
                Err(io::Error::new(io::ErrorKind::PermissionDenied, "expected operator-private directory"))
            }
        }
        Err(e) => Err(e),
    }
}

// Own the process immediately after spawn, including all failed handshake paths. Drop
// this guard before releasing the ledger lock: absence is never evidence with a live writer.
struct Writer(Child);
impl Drop for Writer {
    fn drop(&mut self) {
        let _ = self.0.kill();
        let _ = self.0.wait();
    }
}

struct Running {
    writer: Writer,
    rpc: Rpc,
    since: Instant,
    restored_tick: Option<u64>,
    skipped_exec: Option<Vec<SkippedExec>>,
}

enum Phase { Ready(Running), Waiting(Instant), Latched, Quiesced }

pub struct ManagedHost {
    phase: Phase,
    ledger: Ledger,
    host: PathBuf,
    store: PathBuf,
    runtime: PathBuf,
    seed: Option<Seed>,
}

#[derive(Deserialize)]
struct Ready { ready: bool, pid: u32, cell_name: String, store: StoreReport }
#[derive(Deserialize)]
struct StoreReport {
    dir: PathBuf,
    new: bool,
    restored: bool,
    reinitialized: bool,
    commit_id: u64,
    #[serde(rename = "gen")]
    generation: u64,
    tick: u64,
    skipped_exec: Vec<SkippedExec>,
}

impl ManagedHost {
    /// `now` is the event loop's monotonic clock, never a remote timestamp. Nothing
    /// from a previous daemon's clock counts towards the healthy interval.
    pub fn open(host: &Path, root: &Path, runtime: &Path, cell: &str, seed: Option<Seed>, now: impl Fn() -> Instant) -> io::Result<Self> {
        if seed.as_ref().is_some_and(|s| s.identity.cell != cell || s.identity.seed_grants.iter().any(|g| g.contains(','))) {
            return Err(invalid("wrong seed cell or grant"));
        }
        if let Some(s) = &seed { s.validate()?; private_dir(root)?; }
        let ledger = match &seed {
            Some(s) => Ledger::bootstrap(root, s.identity.clone())?,
            None => Ledger::reopen(root, cell)?,
        };
        private_dir(runtime)?;
        let mut this = Self {
            phase: Phase::Quiesced, ledger, host: fs::canonicalize(host)?,
            store: fs::canonicalize(root)?.join("cell"), runtime: fs::canonicalize(runtime)?, seed,
        };
        let budget = this.ledger.restart_budget()?;
        if budget.crash_loop {
            this.phase = Phase::Latched;
        } else if budget.attempts != 0 || this.ledger.first_backoff() {
            let _ = this.schedule(now());
        } else {
            // Refuse inconsistent operator inputs before spawning, but keep a
            // durable dispatch queryable when its host evidence is unavailable.
            let launch = match this.anchor() {
                Ok(anchor) => this.launch(anchor, &now),
                Err(e) if this.ledger.dispatching()?.is_some() => Err(e),
                Err(e) => return Err(e),
            };
            if launch.is_err() { let _ = this.schedule(now()); }
        }
        Ok(this)
    }

    fn anchor(&self) -> io::Result<Option<CommitFact>> {
        let id = self.ledger.identity();
        let anchor = rpc::preflight(&id.cell, &self.store, id)?;
        match (self.ledger.root_commit(), anchor) {
            (None, None) if self.seed.is_some() => Ok(None),
            (root, Some((n, head))) if root.is_none_or(|r| r == n) => Ok(Some(head)),
            _ => Err(invalid("managed root missing or replaced")),
        }
    }

    fn launch(&mut self, head: Option<CommitFact>, now: &impl Fn() -> Instant) -> io::Result<()> {
        let identity = self.ledger.identity();
        let (control, child_fd) = UnixStream::pair()?;
        let (ready, stdout) = UnixStream::pair()?;
        ready.set_read_timeout(Some(Duration::from_secs(60)))?;
        let fd = child_fd.as_raw_fd();
        if fd < 3 { return Err(invalid("private control fd overlaps standard IO")); }
        let mut cmd = Command::new(&self.host);
        cmd.env_clear().stdin(Stdio::null()).stdout(Stdio::from(OwnedFd::from(stdout)))
            .arg("--control-fd").arg(fd.to_string()).arg("--socket-dir").arg(&self.runtime)
            .arg("--store").arg(&self.store).args(["--step-deadline-ms", "200", "--mem-limit", "67108864", "--on-fault", "park"]);
        if let Some(h) = &head {
            cmd.args(["--restore", "--expect-cell", &identity.cell, "--grant", &h.grants.join(",")]);
        } else {
            let seed = self.seed.as_ref().ok_or_else(|| invalid("verified seed required"))?;
            cmd.arg(fs::canonicalize(&seed.binary)?).arg("--grant").arg(identity.seed_grants.join(","));
        }
        // Cover parent death before the host starts monitoring EOF. Mark stray fds
        // CLOEXEC rather than closing std::process's own exec-error pipe early.
        let parent = std::process::id();
        unsafe {
            cmd.pre_exec(move || {
                if libc::prctl(libc::PR_SET_PDEATHSIG, libc::SIGKILL) < 0 { return Err(io::Error::last_os_error()); }
                if libc::getppid() as u32 != parent { return Err(io::Error::from_raw_os_error(libc::EPIPE)); }
                if libc::syscall(libc::SYS_close_range, 3u32, u32::MAX, libc::CLOSE_RANGE_CLOEXEC) < 0
                    || libc::fcntl(fd, libc::F_SETFD, 0) < 0 { return Err(io::Error::last_os_error()); }
                Ok(())
            });
        }
        let writer = Writer(cmd.spawn()?);
        drop(cmd);
        drop(child_fd);
        let line = read_response_line(&mut BufReader::new(ready)).map_err(io::Error::other)?
            .ok_or_else(|| invalid("host exited without ready"))?;
        let value: serde_json::Value = serde_json::from_slice(&line)?;
        if value.get("socket").is_some() { return Err(invalid("managed host advertised a listener")); }
        let ready: Ready = serde_json::from_value(value)?;
        let r = ready.store;
        if !ready.ready || ready.pid != writer.0.id() || ready.cell_name != identity.cell || r.dir != self.store
            || r.new != head.is_none() || r.restored != head.is_some() || r.reinitialized || r.generation == 0
            || head.as_ref().is_some_and(|h| (h.commit_id, h.generation) != (r.commit_id, r.generation))
        { return Err(invalid("unexpected ready/store identity")); }
        let mut rpc = Rpc::new(control)?;
        let (live, tainted) = rpc.inspect(&identity.cell, &self.store, identity)?;
        if tainted || live.commit_id != Some(r.commit_id) { return Err(invalid("unhealthy or inconsistent host")); }
        if self.ledger.root_commit().is_none() {
            let (root_id, _) = rpc::preflight(&identity.cell, &self.store, identity)?.ok_or_else(|| invalid("missing root"))?;
            self.ledger.acknowledge_root(root_id)?;
        }
        if self.ledger.dispatching()?.is_some() {
            let identity = self.ledger.identity();
            let commits = rpc.commits(&identity.cell, &self.store, identity)?;
            recovery::reconcile(&mut self.ledger, &commits)?;
        }
        self.seed = None;
        self.phase = Phase::Ready(Running { writer, rpc, since: now(),
            restored_tick: r.restored.then_some(r.tick), skipped_exec: r.restored.then_some(r.skipped_exec) });
        Ok(())
    }

    /// An inconclusive reply can leave the private stream open. Retire that writer
    /// even if it is responsive; only the monitor can start a replacement.
    pub(crate) fn interrupt_dispatch(&mut self) {
        let _ = self.schedule(Instant::now());
    }

    fn schedule(&mut self, now: Instant) -> io::Result<()> {
        self.phase = Phase::Quiesced; // reap before the next inspection of the store
        let b = self.ledger.restart_budget()?;
        // Without this first durable delay, repeatedly restarting the daemon before
        // its 100 ms timer fires would get an unlimited number of free launches.
        if b.attempts == 0 && !self.ledger.first_backoff() { self.ledger.arm_first_backoff()?; }
        self.phase = if b.crash_loop {
            Phase::Latched
        } else if let Some(&delay) = RETRY.get(usize::from(b.attempts)) {
            Phase::Waiting(now + delay)
        } else {
            self.ledger.record_restart(RestartEvent::Latch)?;
            Phase::Latched
        };
        Ok(())
    }

    pub fn poll(&mut self, now: impl Fn() -> Instant) -> io::Result<()> {
        if self.ledger.is_uncertain() {
            self.phase = Phase::Quiesced;
            self.ledger.reopen_held()?;
        }
        match &mut self.phase {
            Phase::Ready(h) => {
                if h.writer.0.try_wait()?.is_some() || h.rpc.tainted().unwrap_or(true) {
                    return self.schedule(now());
                }
                if now().saturating_duration_since(h.since) >= HEALTHY && self.ledger.restart_budget()?.attempts != 0 {
                    if let Err(e) = self.ledger.record_restart(RestartEvent::HealthyReset) {
                        self.phase = Phase::Quiesced;
                        return Err(e);
                    }
                }
            }
            Phase::Waiting(at) if now() >= *at => {
                self.phase = Phase::Quiesced;
                self.ledger.record_restart(RestartEvent::Attempt)?;
                if let Err(e) = self.anchor().and_then(|anchor| self.launch(anchor, &now)) {
                    self.schedule(now())?;
                    return Err(e);
                }
            }
            Phase::Quiesced => return self.schedule(now()),
            _ => (),
        }
        Ok(())
    }

    pub fn operator_restart(&mut self, now: impl Fn() -> Instant) -> io::Result<()> {
        self.phase = Phase::Quiesced;
        if self.ledger.is_uncertain() { self.ledger.reopen_held()?; }
        self.ledger.record_restart(RestartEvent::OperatorReset)?;
        if let Err(e) = self.anchor().and_then(|anchor| self.launch(anchor, &now)) {
            self.schedule(now())?;
            return Err(e);
        }
        Ok(())
    }

    pub fn pid(&self) -> Option<u32> {
        match &self.phase { Phase::Ready(h) => Some(h.writer.0.id()), _ => None }
    }

    pub fn status(&self) -> ServiceStatus {
        if self.ledger.is_uncertain() { return ServiceStatus::Recovering; }
        match self.phase { Phase::Ready(_) => ServiceStatus::Ready, Phase::Latched => ServiceStatus::CrashLoop, _ => ServiceStatus::Recovering }
    }

    /// All mutations and monitor recovery share this exclusive ledger.
    pub fn ledger(&mut self) -> &mut Ledger { &mut self.ledger }

    fn running(&mut self) -> io::Result<(&mut Running, &Path, &Identity)> {
        if self.ledger.is_uncertain() { return Err(busy()); }
        let Phase::Ready(h) = &mut self.phase else { return Err(busy()); };
        Ok((h, &self.store, self.ledger.identity()))
    }

    pub fn inspect(&mut self) -> io::Result<InspectResult> {
        if let Ok((h, store, id)) = self.running() {
            let (mut result, tainted) = h.rpc.inspect(&id.cell, store, id)?;
            if !tainted {
                result.restored_tick = h.restored_tick;
                result.skipped_exec.clone_from(&h.skipped_exec);
                return Ok(result);
            }
            self.schedule(Instant::now())?;
        }
        Ok(InspectResult { cell: self.ledger.identity().cell.clone(), status: self.status(), host_status: None,
            last_fault: None, restored_tick: None, skipped_exec: None, commit_id: None, ir_hash: None, state_type_hash: None, granted: None })
    }

    pub fn source(&mut self) -> io::Result<SourceResult> {
        let (h, store, id) = self.running()?;
        h.rpc.source(&id.cell, store, id)
    }

    pub fn checkpoint(&mut self) -> io::Result<CheckpointResult> {
        let (h, _, _) = self.running()?;
        h.rpc.checkpoint()
    }

    /// Projected live state. A host error (bad path) or an oversized projection is an `RpcError`.
    pub fn state(&mut self, params: &StateParams) -> io::Result<Result<StateResult, RpcError>> {
        let (h, _, _) = self.running()?;
        h.rpc.state(params)
    }

    /// §7.5 invariant-checked resume of a parked or paused cell.
    pub fn resume(&mut self) -> io::Result<Result<ResumeResult, RpcError>> {
        let (h, _, _) = self.running()?;
        h.rpc.resume()
    }

    /// Sends one verified patch to the private host under the managed policy. The caller holds
    /// the mutation gate and has durably recorded the dispatch; `note` names the proposal
    /// and `added_caps` is its exact approved extension (empty when no approval is needed).
    pub fn patch(&mut self, so_path: &Path, ir_hash: &Hash, base_ir_hash: &Hash, note: &str, added_caps: &[String])
        -> io::Result<Result<PatchOutcome, RpcError>>
    {
        let (h, _, _) = self.running()?;
        h.rpc.patch(so_path, ir_hash, base_ir_hash, note, added_caps)
    }

    /// Verified host facts for live acknowledgement under the mutation gate.
    pub fn commits(&mut self) -> io::Result<Vec<CommitFact>> {
        let (h, store, id) = self.running()?;
        h.rpc.commits(&id.cell, store, id)
    }
}

fn busy() -> io::Error { io::Error::new(io::ErrorKind::WouldBlock, "managed host unavailable") }
