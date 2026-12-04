//! `agentlangd`: one supervised cell, one logical agent, one store (DESIGN.md §8.5.1).
//!
//! The daemon joins the predecessor components without reimplementing them: the agent stream it
//! inherited and the private `operator.sock` speak [`managed_wire`] v2, every verification and
//! native build is a confined [`managed_build`] job, proposals and receipts live in the
//! operator-private [`managed_ledger`], and the only writer of the cell store is the private
//! [`managed_host`] child. One mutex is the single mutation gate: it owns the host and its ledger.
//! Builds run outside it; the bases are rechecked under it immediately before dispatch.
//!
//! Requests with added capabilities need operator approval (`tk-718612`); on this path they are
//! refused with `E_CAP_NOT_GRANTED` and nothing is recorded or granted. Reconciling an interrupted
//! dispatch is recovery work (`tk-160b7e`): an outcome that is not proven stays `dispatching`.

use std::fs;
use std::io::{self, BufReader, Write};
use std::os::fd::{AsRawFd, FromRawFd, RawFd};
use std::os::unix::fs::{DirBuilderExt, FileTypeExt, MetadataExt, PermissionsExt};
use std::os::unix::net::{UnixListener, UnixStream};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicU64, AtomicUsize, Ordering};
use std::sync::{Arc, Condvar, Mutex, MutexGuard};
use std::time::{Duration, Instant};

use serde::Deserialize;
use serde_json::{Map, Value, json};

use crate::managed_build::{self, Built, Job, Profile, Rejected};
use crate::managed_host::{ManagedHost, Seed};
use crate::managed_ledger::{Identity, Publication};
use crate::managed_wire::{
    self as wire, AgentMethod, AgentResult, Endpoint, Hash, InspectResult, OperatorMethod,
    OperatorResult, Receipt, Reply, Request, RestartResult, RpcError, ServiceStatus, SubmitParams,
    Success, VerifyResult,
};
use crate::output::{EXIT_REFUSED, EXIT_TARGET, EXIT_USAGE, Failure};

pub const USAGE: &str = "agentlangd --cell NAME --store DIR --runtime-dir DIR --agent-fd FD [--initial FILE] [--grant a,b]";
/// The operator endpoint inside the runtime directory.
pub const OPERATOR_SOCKET: &str = "operator.sock";
const BWRAP: &str = "/usr/bin/bwrap";
const HOST: &str = "agentlang-host";
const RUNNER: &str = "agentlang-build-job";
const WORKER: &str = "agentlang-build-worker";
const BUILDS: &str = "builds";
const MONITOR: Duration = Duration::from_millis(20);
const STREAM_TIMEOUT: Duration = Duration::from_secs(30);
/// Concurrent operator connections; each serves one request at a time.
const OPERATOR_STREAMS: usize = 8;
/// `sun_path` holds at most 107 bytes plus NUL (`UNIX_PATH_MAX`).
const SOCKET_PATH_MAX: usize = 107;

/// Trusted launch flags. Only the operator's launcher chooses them.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Config {
    pub cell: String,
    pub store: PathBuf,
    pub runtime: PathBuf,
    pub agent_fd: RawFd,
    pub initial: Option<PathBuf>,
    /// Sorted, distinct seed grants; `None` without `--grant`.
    pub grants: Option<Vec<String>>,
}

impl Config {
    pub fn parse(args: &[String]) -> Result<Config, Failure> {
        let usage = |message: String| Failure::usage(message, USAGE);
        let mut values: [Option<String>; 6] = Default::default();
        const NAMES: [&str; 6] = ["--cell", "--store", "--runtime-dir", "--agent-fd", "--initial", "--grant"];
        let mut it = args.iter();
        while let Some(arg) = it.next() {
            let (name, inline) = match arg.split_once('=') {
                Some((n, v)) if n.starts_with("--") => (n, Some(v.to_string())),
                _ => (arg.as_str(), None),
            };
            let slot = NAMES.iter().position(|n| *n == name)
                .ok_or_else(|| usage(format!("unknown argument {arg:?}")))?;
            let value = match inline {
                Some(v) => v,
                None => it.next().cloned().ok_or_else(|| usage(format!("{name} needs a value")))?,
            };
            if values[slot].replace(value).is_some() {
                return Err(usage(format!("{name} given more than once")));
            }
        }
        let [cell, store, runtime, fd, initial, grant] = values;
        let required = |v: Option<String>, name: &str| {
            v.filter(|v| !v.is_empty()).ok_or_else(|| usage(format!("{name} is required")))
        };
        let cell = required(cell, "--cell")?;
        if !cell.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_') {
            return Err(usage("--cell must be a cell identifier".into()));
        }
        let agent_fd = required(fd, "--agent-fd")?.parse::<RawFd>().ok().filter(|fd| *fd > 2)
            .ok_or_else(|| usage("--agent-fd must name an inherited descriptor above stderr".into()))?;
        let grants = match grant {
            None => None,
            Some(list) => {
                let mut grants: Vec<String> = if list.is_empty() { Vec::new() }
                    else { list.split(',').map(str::to_string).collect() };
                if grants.iter().any(|g| g.is_empty() || !g.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_')) {
                    return Err(usage("--grant takes comma-separated capability names".into()));
                }
                grants.sort();
                let n = grants.len();
                grants.dedup();
                if grants.len() != n { return Err(usage("--grant names a capability twice".into())); }
                Some(grants)
            }
        };
        let initial = initial.filter(|p| !p.is_empty()).map(PathBuf::from);
        if grants.is_some() && initial.is_none() {
            return Err(usage("--grant applies only to the bootstrap seed (--initial); a reopened store keeps its recorded grants".into()));
        }
        Ok(Config {
            cell,
            store: PathBuf::from(required(store, "--store")?),
            runtime: PathBuf::from(required(runtime, "--runtime-dir")?),
            agent_fd,
            initial,
            grants,
        })
    }
}

/// The executables the supervisor selects: never chosen by a client.
pub struct Tools {
    pub host: PathBuf,
    pub profile: Profile,
}

impl Tools {
    /// `$AGENTLANG_HOST` (operator environment), else `agentlang-host` next to this executable,
    /// else `runtime/build/` of the source checkout containing it. The build runner and worker
    /// must be installed next to this executable; bubblewrap is the system one.
    pub fn locate() -> Result<Tools, Failure> {
        let exe = std::env::current_exe().map_err(|e| Failure::io("agentlangd", "locate", &e))?;
        let dir = exe.parent().unwrap_or(Path::new("/"));
        let not_found = |what: &str, tried: Vec<PathBuf>| Failure::new(EXIT_TARGET, "E_HOST_NOT_FOUND",
            format!("cannot find {what}"), json!({"tried": tried}));
        let host = match std::env::var_os("AGENTLANG_HOST").filter(|p| !p.is_empty()) {
            Some(path) => {
                let path = PathBuf::from(path);
                if !path.is_file() { return Err(not_found(HOST, vec![path])); }
                path
            }
            None => {
                let mut tried = vec![dir.join(HOST)];
                tried.extend(exe.ancestors().skip(1).map(|r| r.join("runtime").join("build").join(HOST)));
                tried.into_iter().find(|p| p.is_file())
                    .ok_or_else(|| not_found(HOST, vec![dir.join(HOST)]))?
            }
        };
        let host = fs::canonicalize(&host).map_err(|e| Failure::io(&host, "resolve", &e))?;
        Ok(Tools { host, profile: Profile::system(BWRAP, dir.join(RUNNER), dir.join(WORKER)) })
    }
}

fn private_dir(path: &Path) -> io::Result<()> {
    match fs::DirBuilder::new().mode(0o700).create(path) {
        Err(e) if e.kind() != io::ErrorKind::AlreadyExists => return Err(e),
        _ => (),
    }
    let m = fs::symlink_metadata(path)?;
    if !m.is_dir() || m.uid() != unsafe { libc::geteuid() } || m.mode() & 0o7777 != 0o700 {
        return Err(io::Error::new(io::ErrorKind::PermissionDenied, "expected an operator-private 0700 directory"));
    }
    Ok(())
}

/// Takes ownership of the inherited agent stream after checking that it is a connected
/// `AF_UNIX` stream socket. It never reaches a child: it is marked close-on-exec at once.
fn agent_stream(fd: RawFd) -> Result<UnixStream, Failure> {
    let refuse = |why: String| Failure::new(EXIT_USAGE, "E_USAGE", format!("--agent-fd {fd}: {why}"), json!({"fd": fd}));
    if unsafe { libc::fcntl(fd, libc::F_SETFD, libc::FD_CLOEXEC) } < 0 {
        return Err(refuse(io::Error::last_os_error().to_string()));
    }
    let mut kind: libc::c_int = 0;
    let mut size = size_of::<libc::c_int>() as libc::socklen_t;
    if unsafe { libc::getsockopt(fd, libc::SOL_SOCKET, libc::SO_TYPE, (&raw mut kind).cast(), &mut size) } < 0 {
        return Err(refuse(io::Error::last_os_error().to_string()));
    }
    if kind != libc::SOCK_STREAM { return Err(refuse("not a stream socket".into())); }
    let stream = unsafe { UnixStream::from_raw_fd(fd) };
    if let Err(e) = stream.peer_addr() {
        std::mem::forget(stream); // not ours to close if it is not a Unix socket
        return Err(refuse(format!("not a connected Unix stream ({e})")));
    }
    Ok(stream)
}

fn store_failure(e: io::Error, action: &str) -> Failure {
    let code = match e.kind() {
        io::ErrorKind::WouldBlock => "E_STORE_LOCKED",
        io::ErrorKind::NotFound => "E_NO_STORE",
        io::ErrorKind::InvalidData => "E_STORE_MISMATCH",
        io::ErrorKind::PermissionDenied => "E_STORE_MISMATCH",
        _ => "E_STORE_WRITE",
    };
    Failure::new(EXIT_REFUSED, code, format!("cannot {action} the managed store: {e}"), json!({}))
}

fn rpc(code: &str, message: impl Into<String>, details: Map<String, Value>) -> RpcError {
    RpcError { code: code.into(), message: message.into(), details }
}

fn details(value: Value) -> Map<String, Value> {
    match value { Value::Object(map) => map, _ => Map::new() }
}

fn busy(status: ServiceStatus, reason: &str) -> RpcError {
    rpc("E_CELL_BUSY", "the managed cell is not ready; no request was dispatched",
        details(json!({"status": status, "reason": reason})))
}

fn degraded(status: ServiceStatus) -> ServiceStatus {
    if status == ServiceStatus::Ready { ServiceStatus::Recovering } else { status }
}

fn unknown_proposal() -> RpcError {
    RpcError::with_reason("E_BAD_REQUEST", "no proposal with this ID", "unknown_proposal")
}

fn ledger_error(e: io::Error) -> RpcError {
    match e.kind() {
        io::ErrorKind::NotFound => unknown_proposal(),
        io::ErrorKind::WouldBlock => busy(ServiceStatus::Ready, "dispatch_unresolved"),
        _ => busy(ServiceStatus::Recovering, "control_ledger"),
    }
}

fn rejected(r: Rejected) -> RpcError {
    let mut map = details(r.failure.details);
    if !r.diagnostics.is_empty() { map.insert("diagnostics".into(), Value::Array(r.diagnostics)); }
    rpc(&r.failure.code, r.failure.message, map)
}

/// A published bundle under `RUNTIME/builds`, removed when the request is finished.
struct Bundle(PathBuf);

impl Drop for Bundle {
    fn drop(&mut self) { let _ = fs::remove_dir_all(&self.0); }
}

/// One base sample of the live cell, taken under the mutation gate.
struct Base {
    commit_id: u64,
    ir_hash: Hash,
    grants: Vec<String>,
}

pub struct Daemon {
    cell: String,
    gate: Mutex<Option<ManagedHost>>,
    profile: Profile,
    /// Trees no build job may bind: store, runtime directory, the operator's home.
    excluded: Vec<PathBuf>,
    builds: PathBuf,
    /// Canonical private paths, never shown to a client.
    private: Vec<String>,
    serial: AtomicU64,
    operators: AtomicUsize,
    restarts: Mutex<Restarts>,
    restarted: Condvar,
}

struct Restarts {
    requested: u64,
    completed: u64,
    status: ServiceStatus,
}

static SHUTDOWN: AtomicBool = AtomicBool::new(false);

extern "C" fn on_signal(_: libc::c_int) { SHUTDOWN.store(true, Ordering::SeqCst); }

impl Daemon {
    fn lock(&self) -> MutexGuard<'_, Option<ManagedHost>> {
        self.gate.lock().unwrap_or_else(|poisoned| poisoned.into_inner())
    }

    fn scrub_text(&self, text: &mut String) {
        for p in &self.private {
            if text.contains(p.as_str()) { *text = text.replace(p.as_str(), "<private>"); }
        }
    }

    fn scrub_value(&self, value: &mut Value) {
        match value {
            Value::String(s) => self.scrub_text(s),
            Value::Array(items) => items.iter_mut().for_each(|v| self.scrub_value(v)),
            Value::Object(map) => map.values_mut().for_each(|v| self.scrub_value(v)),
            _ => (),
        }
    }

    fn scrub(&self, mut e: RpcError) -> RpcError {
        self.scrub_text(&mut e.message);
        e.details.values_mut().for_each(|v| self.scrub_value(v));
        e
    }

    fn build(&self, job: &Job, publish: Option<&Path>) -> Result<Built, RpcError> {
        let excluded: Vec<&Path> = self.excluded.iter().map(PathBuf::as_path).collect();
        managed_build::run(&self.profile, job, publish, &excluded).map_err(|r| self.scrub(rejected(r)))
    }

    fn bundle_path(&self) -> PathBuf {
        self.builds.join(format!("{}.albundle", self.serial.fetch_add(1, Ordering::Relaxed)))
    }

    /// A host-dependent operation failed: report the service as recovering, never as ready.
    /// Never poll or launch here: `PR_SET_PDEATHSIG` binds the host to the thread that spawned
    /// it, so only the daemon's main thread starts one. Its monitor notices the lost stream.
    fn host_unavailable(host: &mut ManagedHost, e: &io::Error) -> RpcError {
        if e.kind() != io::ErrorKind::WouldBlock { eprintln!("agentlangd: private host unavailable: {e}"); }
        busy(degraded(host.status()), "host_unavailable")
    }

    fn base(host: &mut ManagedHost) -> Result<Base, RpcError> {
        if host.status() != ServiceStatus::Ready { return Err(busy(host.status(), "host_unavailable")); }
        let info = host.inspect().map_err(|e| Self::host_unavailable(host, &e))?;
        match (info.status, info.commit_id, info.ir_hash, info.granted) {
            (ServiceStatus::Ready, Some(commit_id), Some(ir_hash), Some(grants)) => Ok(Base { commit_id, ir_hash, grants }),
            _ => Err(busy(host.status(), "host_unavailable")),
        }
    }

    fn stale(base: &Base, commit: u64, ir_hash: &Hash) -> Result<(), RpcError> {
        if base.commit_id == commit && base.ir_hash == *ir_hash { return Ok(()); }
        Err(rpc("E_PATCH_STALE_BASE", "the proposal's base is not the current durable commit",
            details(json!({"base_commit": commit, "base_ir_hash": ir_hash,
                "commit_id": base.commit_id, "ir_hash": base.ir_hash}))))
    }

    /// Base source, its commit and grants as one sample, checked against the request.
    fn patch_job(&self, base_commit: u64, base_ir_hash: &Hash, source: &str) -> Result<(Base, Job), RpcError> {
        let mut guard = self.lock();
        let host = guard.as_mut().ok_or_else(|| busy(ServiceStatus::Recovering, "shutting_down"))?;
        let base = Self::base(host)?;
        Self::stale(&base, base_commit, base_ir_hash)?;
        let text = host.source().map_err(|e| Self::host_unavailable(host, &e))?;
        // `source` samples the same durable head; only this gate could have moved it.
        Self::stale(&base, text.commit_id, &text.ir_hash)?;
        let job = Job::Patch { base_source: text.text, base_ir_hash: base.ir_hash.clone(),
            granted: base.grants.clone(), source: source.to_string() };
        Ok((base, job))
    }

    pub fn agent(&self, method: AgentMethod) -> Reply {
        let result = match method {
            AgentMethod::Inspect(_) => AgentResult::Inspect(self.inspect()),
            AgentMethod::Source(_) => {
                let mut guard = self.lock();
                let host = guard.as_mut().ok_or_else(|| busy(ServiceStatus::Recovering, "shutting_down"))?;
                AgentResult::Source(host.source().map_err(|e| Self::host_unavailable(host, &e))?)
            }
            AgentMethod::State(params) => {
                let mut guard = self.lock();
                let host = guard.as_mut().ok_or_else(|| busy(ServiceStatus::Recovering, "shutting_down"))?;
                let state = host.state(&params).map_err(|e| Self::host_unavailable(host, &e))?;
                AgentResult::State(state.map_err(|e| self.scrub(e))?)
            }
            AgentMethod::Verify(p) => {
                let (_, job) = self.patch_job(p.base_commit, &p.base_ir_hash, &p.source)?;
                AgentResult::Verify(facts(&self.build(&job, None)?)?)
            }
            AgentMethod::Submit(p) => AgentResult::Submit(self.submit(&p)?),
            AgentMethod::Proposal(p) => {
                let mut guard = self.lock();
                let host = guard.as_mut().ok_or_else(|| busy(ServiceStatus::Recovering, "shutting_down"))?;
                AgentResult::Proposal(host.ledger().proposal(&p.proposal_id).map_err(ledger_error)?.clone())
            }
        };
        Ok(Success::Agent(result))
    }

    fn inspect(&self) -> InspectResult {
        let mut guard = self.lock();
        let fallback = |status| InspectResult { cell: self.cell.clone(), status, host_status: None, last_fault: None,
            restored_tick: None, skipped_exec: None, commit_id: None, ir_hash: None, state_type_hash: None, granted: None };
        let Some(host) = guard.as_mut() else { return fallback(ServiceStatus::Recovering) };
        match host.inspect() {
            Ok(result) => result,
            Err(e) => {
                let _ = Self::host_unavailable(host, &e);
                fallback(degraded(host.status()))
            }
        }
    }

    fn existing(host: &mut ManagedHost, id: &Hash) -> Result<Option<Receipt>, RpcError> {
        match host.ledger().proposal(id) {
            Ok(receipt) => Ok(Some(receipt.clone())),
            Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(None),
            Err(e) => Err(ledger_error(e)),
        }
    }

    /// A grant-free proposal: build outside the gate, then recheck, record `dispatching`,
    /// dispatch once and correlate the host-authored commit before acknowledging.
    fn submit(&self, p: &SubmitParams) -> Result<Receipt, RpcError> {
        let id = p.proposal_id(&self.cell);
        {
            // A known ID answers with its receipt before any stale-base rejection.
            let mut guard = self.lock();
            let host = guard.as_mut().ok_or_else(|| busy(ServiceStatus::Recovering, "shutting_down"))?;
            if let Some(receipt) = Self::existing(host, &id)? { return Ok(receipt); }
        }
        let (base, job) = self.patch_job(p.base_commit, &p.base_ir_hash, &p.source)?;
        let bundle = Bundle(self.bundle_path());
        let built = self.build(&job, Some(&bundle.0))?;
        let checked = facts(&built)?;
        if !checked.added_caps.is_empty() {
            return Err(rpc("E_CAP_NOT_GRANTED", "the candidate needs capabilities the cell has not been granted; operator approval is required",
                details(json!({"missing": checked.added_caps, "reason": "approval_required", "proposal_id": id}))));
        }
        let binary = bundle_binary(built.bundle.as_deref().unwrap_or(&bundle.0)).map_err(|e| {
            rpc("E_CC_FAILED", format!("the verified bundle is unusable: {e}"), details(json!({"reason": "isolation_unavailable"})))
        })?;

        let mut guard = self.lock();
        let host = guard.as_mut().ok_or_else(|| busy(ServiceStatus::Recovering, "shutting_down"))?;
        if let Some(receipt) = Self::existing(host, &id)? { return Ok(receipt); }
        let live = Self::base(host)?;
        Self::stale(&live, base.commit_id, &base.ir_hash)?;
        if live.grants != base.grants {
            return Err(rpc("E_PATCH_STALE_BASE", "the cell's grants changed since the proposal was checked",
                details(json!({"base_commit": base.commit_id, "commit_id": live.commit_id}))));
        }
        match host.ledger().submit(p, checked.clone()) {
            Ok(Publication::Recorded(_)) => (),
            Ok(Publication::Existing(receipt)) => return Ok(receipt),
            Err(e) if e.kind() == io::ErrorKind::WouldBlock => return Err(busy(host.status(), "dispatch_unresolved")),
            Err(e) => {
                eprintln!("agentlangd: control ledger write failed before dispatch: {e}");
                return Err(rpc("E_STORE_WRITE", "the proposal could not be recorded; nothing was dispatched",
                    details(json!({"reason": "control_ledger", "proposal_id": id}))));
            }
        }
        let dispatching = Receipt::Dispatching { proposal_id: id.clone() };
        let note = format!("managed:{id}");
        let outcome = match host.patch(&binary, &checked.ir_hash, &base.ir_hash, &note) {
            Ok(outcome) => outcome,
            Err(e) => {
                // The host may or may not have committed. Recovery decides, never a resend.
                eprintln!("agentlangd: private host lost during dispatch of {id}: {e}");
                return Ok(dispatching);
            }
        };
        let commits = match host.commits() {
            Ok(commits) => commits,
            Err(e) => {
                eprintln!("agentlangd: cannot read the host journal after dispatch of {id}: {e}");
                return Ok(dispatching);
            }
        };
        let mine: Vec<_> = commits.iter().filter(|c| c.note == note).collect();
        let receipt = match (outcome, mine.as_slice()) {
            (Ok(reply), [c]) if commits.last() == Some(*c) && c.parent == Some(base.commit_id)
                && c.candidate_ir_hash == checked.ir_hash && c.grants == base.grants && c.generation == reply.new_gen =>
                Receipt::Committed { proposal_id: id.clone(), commit_id: c.commit_id, generation: c.generation },
            (Err(error), []) if error.details.get("indeterminate") != Some(&json!(true)) =>
                Receipt::Failed { proposal_id: id.clone(), error: self.scrub(error) },
            (outcome, mine) => {
                eprintln!("agentlangd: dispatch of {id} does not correlate with the host journal: {outcome:?} vs {} commit(s)", mine.len());
                return Ok(dispatching);
            }
        };
        match host.ledger().finish(receipt.clone()) {
            Ok(()) => Ok(receipt),
            Err(e) => {
                eprintln!("agentlangd: control ledger write failed after dispatch of {id}: {e}");
                Ok(dispatching)
            }
        }
    }

    fn decided(host: &mut ManagedHost, id: &Hash) -> Result<Receipt, RpcError> {
        let receipt = host.ledger().proposal(id).map_err(ledger_error)?.clone();
        if matches!(receipt, Receipt::Pending { .. }) {
            return Err(busy(host.status(), "approval_unavailable"));
        }
        Ok(receipt)
    }

    /// Asks the main thread for an explicit restart and waits for its outcome.
    fn restart(&self) -> ServiceStatus {
        let mut r = self.restarts.lock().unwrap_or_else(|p| p.into_inner());
        r.requested += 1;
        let ticket = r.requested;
        while r.completed < ticket {
            r = self.restarted.wait(r).unwrap_or_else(|p| p.into_inner());
        }
        r.status
    }

    /// Main thread: supervision and requested restarts, the only places a host is launched.
    fn supervise(&self) {
        let pending = {
            let r = self.restarts.lock().unwrap_or_else(|p| p.into_inner());
            (r.requested > r.completed).then_some(r.requested)
        };
        let mut guard = self.lock();
        let Some(host) = guard.as_mut() else { return };
        if let Some(ticket) = pending {
            if let Err(e) = host.operator_restart(Instant::now) {
                eprintln!("agentlangd: operator restart did not bring the host up: {e}");
            }
            let status = host.status();
            drop(guard);
            let mut r = self.restarts.lock().unwrap_or_else(|p| p.into_inner());
            r.completed = ticket;
            r.status = status;
            self.restarted.notify_all();
        } else if let Err(e) = host.poll(Instant::now) {
            eprintln!("agentlangd: host supervision: {e}");
        }
    }

    pub fn operator(&self, method: OperatorMethod) -> Reply {
        let mut guard = self.lock();
        let host = guard.as_mut().ok_or_else(|| busy(ServiceStatus::Recovering, "shutting_down"))?;
        let result = match method {
            OperatorMethod::Review(p) => OperatorResult::Review(host.ledger().review(&p.proposal_id).map_err(ledger_error)?),
            // Only grant-free proposals exist on this path; a repeat reports the recorded outcome.
            OperatorMethod::Approve(p) => OperatorResult::Approve(Self::decided(host, &p.proposal_id)?),
            OperatorMethod::Deny(p) => OperatorResult::Deny(Self::decided(host, &p.proposal_id)?),
            OperatorMethod::Checkpoint(_) => OperatorResult::Checkpoint(
                host.checkpoint().map_err(|e| Self::host_unavailable(host, &e))?),
            OperatorMethod::Resume(_) => OperatorResult::Resume(
                host.resume().map_err(|e| Self::host_unavailable(host, &e))?.map_err(|e| self.scrub(e))?),
            OperatorMethod::Restart(_) => {
                drop(guard);
                return Ok(Success::Operator(OperatorResult::Restart(RestartResult { status: self.restart() })));
            }
        };
        Ok(Success::Operator(result))
    }

    /// Serves one stream, one request at a time. A framing error ends the stream.
    fn serve(&self, endpoint: Endpoint, stream: UnixStream) {
        let _ = stream.set_write_timeout(Some(STREAM_TIMEOUT));
        let Ok(mut writer) = stream.try_clone() else { return };
        let mut reader = BufReader::new(stream);
        loop {
            let line = match wire::read_request_line(&mut reader) {
                Ok(Some(line)) => line,
                Ok(None) => return,
                Err(e) => {
                    let error = RpcError::with_reason("E_BAD_REQUEST", &e.to_string(), "invalid_line");
                    let _ = writer.write_all(&anonymous_error(&error));
                    return;
                }
            };
            let frame = match Request::decode(endpoint, &line) {
                Ok(request) => {
                    let reply = match request.method {
                        wire::Method::Agent(m) => self.agent(m),
                        wire::Method::Operator(m) => self.operator(m),
                    };
                    wire::encode_reply(&request.id, &reply)
                }
                Err(e) => match e.id {
                    Some(id) => wire::encode_reply(&id, &Err(e.error)),
                    None => Ok(anonymous_error(&e.error)),
                },
            };
            match frame {
                Ok(frame) if writer.write_all(&frame).is_ok() => (),
                _ => return,
            }
        }
    }
}

fn anonymous_error(error: &RpcError) -> Vec<u8> {
    let mut frame = serde_json::to_vec(&json!({"v": wire::VERSION, "id": null, "ok": false, "error": error}))
        .expect("an error frame serializes");
    frame.push(b'\n');
    frame
}

fn facts(built: &Built) -> Result<VerifyResult, RpcError> {
    #[derive(Deserialize)]
    struct Facts { ir_hash: Hash, added_caps: Vec<String> }
    let f: Facts = serde_json::from_value(built.facts.clone()).map_err(|e| {
        rpc("E_CC_FAILED", format!("the build worker returned invalid facts: {e}"), details(json!({"reason": "isolation_unavailable"})))
    })?;
    Ok(VerifyResult { ir_hash: f.ir_hash, added_caps: f.added_caps })
}

fn bundle_binary(bundle: &Path) -> io::Result<PathBuf> {
    #[derive(Deserialize)]
    struct Manifest { binary: String }
    let manifest: Manifest = serde_json::from_slice(&fs::read(bundle.join("manifest.json"))?)?;
    if manifest.binary.contains('/') || manifest.binary.starts_with('.') {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "manifest names a binary outside its bundle"));
    }
    Ok(bundle.join(manifest.binary))
}

/// Builds and checks the operator's seed in the confined worker.
fn seed(daemon: &Daemon, config: &Config, path: &Path) -> Result<(Seed, Bundle), Failure> {
    use std::io::Read;
    let file = fs::File::open(path).map_err(|e| Failure::io(path, "open", &e))?;
    let mut source = String::new();
    file.take(wire::SOURCE_LIMIT as u64 + 1).read_to_string(&mut source).map_err(|e| Failure::io(path, "read", &e))?;
    if source.len() > wire::SOURCE_LIMIT {
        return Err(Failure::new(EXIT_REFUSED, "E_BAD_REQUEST", "the seed source exceeds 1 MiB", json!({"reason": "source_limit"})));
    }
    let grants = config.grants.clone().unwrap_or_default();
    let bundle = Bundle(daemon.bundle_path());
    let built = daemon.build(&Job::Seed { source, granted: grants.clone() }, Some(&bundle.0)).map_err(|e| {
        let exit = if e.details.get("diagnostics").is_some() { crate::output::EXIT_DIAGNOSTICS } else { EXIT_REFUSED };
        Failure::new(exit, e.code, e.message, Value::Object(e.details))
    })?;
    #[derive(Deserialize)]
    struct Facts { cell: String, ir_hash: Hash }
    let facts: Facts = serde_json::from_value(built.facts.clone())
        .map_err(|e| Failure::internal(format!("the build worker returned invalid seed facts: {e}")))?;
    if facts.cell != config.cell {
        return Err(Failure::new(EXIT_REFUSED, "E_CELL_MISMATCH", "the seed defines a different cell than --cell",
            json!({"expected": config.cell, "actual": facts.cell})));
    }
    let binary = bundle_binary(&bundle.0).map_err(|e| Failure::io(&bundle.0, "read", &e))?;
    let identity = Identity { cell: facts.cell, seed_hash: facts.ir_hash, seed_grants: grants };
    Ok((Seed { identity, binary }, bundle))
}

fn bind_operator(path: &Path) -> Result<UnixListener, Failure> {
    let refuse = |code: &str, message: String| Failure::new(EXIT_REFUSED, code, message, json!({}));
    if path.as_os_str().len() > SOCKET_PATH_MAX {
        return Err(Failure::new(EXIT_USAGE, "E_USAGE",
            "the operator socket path must be shorter than 108 bytes (UNIX_PATH_MAX); use a shorter --runtime-dir", json!({})));
    }
    if let Ok(m) = fs::symlink_metadata(path) {
        if !m.file_type().is_socket() {
            return Err(refuse("E_IO", "the runtime directory holds a non-socket operator.sock".into()));
        }
        if UnixStream::connect(path).is_ok() {
            return Err(refuse("E_STORE_LOCKED", "another daemon serves this runtime directory".into()));
        }
        fs::remove_file(path).map_err(|e| Failure::io(path, "remove", &e))?;
    }
    let listener = UnixListener::bind(path).map_err(|e| Failure::io(path, "bind", &e))?;
    fs::set_permissions(path, fs::Permissions::from_mode(0o600)).map_err(|e| Failure::io(path, "chmod", &e))?;
    Ok(listener)
}

fn peer_uid(stream: &UnixStream) -> Option<libc::uid_t> {
    let mut cred: libc::ucred = unsafe { std::mem::zeroed() };
    let mut size = size_of::<libc::ucred>() as libc::socklen_t;
    let rc = unsafe { libc::getsockopt(stream.as_raw_fd(), libc::SOL_SOCKET, libc::SO_PEERCRED, (&raw mut cred).cast(), &mut size) };
    (rc == 0).then_some(cred.uid)
}

/// Runs the daemon until SIGTERM or SIGINT. Errors before the ready line are returned.
pub fn run(config: Config, tools: Tools) -> Result<(), Failure> {
    let agent = agent_stream(config.agent_fd)?;
    for sig in [libc::SIGTERM, libc::SIGINT] {
        unsafe { libc::signal(sig, on_signal as *const () as libc::sighandler_t) };
    }
    private_dir(&config.runtime).map_err(|e| Failure::io(&config.runtime, "create", &e))?;
    let runtime = fs::canonicalize(&config.runtime).map_err(|e| Failure::io(&config.runtime, "resolve", &e))?;
    let builds = runtime.join(BUILDS);
    let _ = fs::remove_dir_all(&builds); // unreferenced outputs of a previous daemon
    private_dir(&builds).map_err(|e| Failure::io(&builds, "create", &e))?;
    if config.initial.is_some() {
        private_dir(&config.store).map_err(|e| Failure::io(&config.store, "create", &e))?;
    }
    let store = fs::canonicalize(&config.store).map_err(|e| store_failure(e, "open"))?;
    let private = vec![runtime.display().to_string(), store.display().to_string()];
    let mut excluded = vec![store.clone(), runtime.clone()];
    if let Some(home) = std::env::var_os("HOME").filter(|h| !h.is_empty()) { excluded.push(PathBuf::from(home)); }
    {
        let refs: Vec<&Path> = excluded.iter().map(PathBuf::as_path).collect();
        tools.profile.validate(&refs)?;
    }
    let daemon = Arc::new(Daemon {
        cell: config.cell.clone(), gate: Mutex::new(None), profile: tools.profile, excluded, builds,
        private, serial: AtomicU64::new(1), operators: AtomicUsize::new(0),
        restarts: Mutex::new(Restarts { requested: 0, completed: 0, status: ServiceStatus::Starting }),
        restarted: Condvar::new(),
    });
    let seed = match &config.initial {
        Some(path) => Some(seed(&daemon, &config, path)?),
        None => None,
    };
    let (seed, seed_bundle) = match seed { Some((s, b)) => (Some(s), Some(b)), None => (None, None) };
    let host = ManagedHost::open(&tools.host, &store, &runtime, &config.cell, seed, Instant::now)
        .map_err(|e| store_failure(e, if config.initial.is_some() { "bootstrap" } else { "reopen" }))?;
    drop(seed_bundle); // the host copied the seed into its private store
    let status = host.status();
    *daemon.lock() = Some(host);
    let socket = runtime.join(OPERATOR_SOCKET);
    let listener = bind_operator(&socket)?;
    let ready = json!({"ready": true, "pid": std::process::id(), "cell": config.cell, "status": status,
        "operator_socket": socket});
    let mut out = io::stdout().lock();
    let _ = writeln!(out, "{ready}").and_then(|_| out.flush());
    drop(out);

    {
        let daemon = Arc::clone(&daemon);
        std::thread::spawn(move || daemon.serve(Endpoint::Agent, agent));
    }
    {
        let daemon = Arc::clone(&daemon);
        std::thread::spawn(move || {
            let uid = unsafe { libc::geteuid() };
            for stream in listener.incoming() {
                let Ok(stream) = stream else { continue };
                if peer_uid(&stream) != Some(uid) { continue; }
                if daemon.operators.fetch_add(1, Ordering::SeqCst) >= OPERATOR_STREAMS {
                    daemon.operators.fetch_sub(1, Ordering::SeqCst);
                    let busy = busy(ServiceStatus::Ready, "too_many_operator_streams");
                    let mut stream = stream;
                    let _ = stream.write_all(&anonymous_error(&busy));
                    continue;
                }
                let daemon = Arc::clone(&daemon);
                std::thread::spawn(move || {
                    daemon.serve(Endpoint::Operator, stream);
                    daemon.operators.fetch_sub(1, Ordering::SeqCst);
                });
            }
        });
    }
    while !SHUTDOWN.load(Ordering::SeqCst) {
        std::thread::sleep(MONITOR);
        daemon.supervise();
    }
    // Stop the private writer and reap it before the store lock is released.
    let host = daemon.lock().take();
    drop(host);
    let _ = fs::remove_file(&socket);
    Ok(())
}
