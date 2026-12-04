use std::fs::{File, OpenOptions};
use std::io::{self, BufRead, BufReader, Read, Write};
use std::os::unix::{fs::OpenOptionsExt, net::UnixStream};
use std::path::Path;
use std::time::Duration;

use serde::{Deserialize, Deserializer, de::DeserializeOwned};
use serde_json::{Value, json, value::RawValue};

use crate::managed_ledger::Identity;
use crate::managed_wire::{
    CheckpointResult, Fault, Hash, HostStatus, InspectResult, ResumeResult, RpcError, SOURCE_LIMIT,
    ServiceStatus, SourceResult, StateParams, StateResult, WireError, read_response_line,
};

/// One commit in the exclusive managed host's recovered journal, in journal order.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct CommitFact {
    pub commit_id: u64,
    pub parent: Option<u64>,
    pub note: String,
    pub grants: Vec<String>,
    pub candidate_ir_hash: Hash,
    pub generation: u64,
}

pub(super) struct Rpc {
    stream: Option<BufReader<UnixStream>>,
    next_id: u64,
    journal: Option<Journal>,
}

fn invalid(message: &'static str) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, message)
}

fn data_error(error: impl Into<Box<dyn std::error::Error + Send + Sync>>) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, error)
}

fn object<'a, T: Deserialize<'a>>(bytes: &'a [u8]) -> io::Result<T> {
    if bytes.iter().find(|b| !b.is_ascii_whitespace()) != Some(&b'{') {
        return Err(invalid("expected a JSON object"));
    }
    serde_json::from_slice(bytes).map_err(data_error)
}

fn present<'de, D: Deserializer<'de>, T: Deserialize<'de>>(d: D) -> Result<Option<T>, D::Error> {
    T::deserialize(d).map(Some)
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Reply<'a> {
    v: u64,
    id: u64,
    ok: bool,
    #[serde(borrow, default, deserialize_with = "present")]
    result: Option<&'a RawValue>,
    #[serde(borrow, default, deserialize_with = "present")]
    error: Option<&'a RawValue>,
}

#[derive(Deserialize)]
struct HostInspect {
    cell_name: String,
    status: HostStatus,
    generation: u64,
    ir_hash: Hash,
    state_type_hash: Hash,
    caps: Caps,
    last_fault: Option<Fault>,
    tainted: bool,
    history: History,
}

#[derive(Deserialize)]
struct Caps {
    granted: Vec<String>,
}

#[derive(Deserialize, Default, PartialEq, Eq)]
struct History {
    entries: u64,
    last_seq: u64,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct HostSource {
    format: String,
    text: String,
    ir_hash: Hash,
}

impl Rpc {
    pub(super) fn new(stream: UnixStream) -> io::Result<Self> {
        let timeout = Some(Duration::from_secs(5));
        stream.set_read_timeout(timeout)?;
        stream.set_write_timeout(timeout)?;
        Ok(Self {
            stream: Some(BufReader::new(stream)),
            next_id: 1,
            journal: None,
        })
    }

    fn call<T: DeserializeOwned>(&mut self, method: &str, params: Value) -> io::Result<T> {
        self.call_checked(method, params)?
            .map_err(|error| io::Error::other(format!("{}: {}", error.code, error.message)))
    }

    /// Like `call`, but a host error reply stays a structured error. Only a transport or protocol
    /// failure is an `io::Error`, after which the stream is closed.
    pub(super) fn call_checked<T: DeserializeOwned>(
        &mut self,
        method: &str,
        params: Value,
    ) -> io::Result<Result<T, RpcError>> {
        self.call_bounded(method, params, false)
    }

    // With `skip_oversized`, a complete reply line over the response limit is consumed and
    // reported as `result_limit`, keeping the stream in step instead of losing the host.
    fn call_bounded<T: DeserializeOwned>(
        &mut self,
        method: &str,
        params: Value,
        skip_oversized: bool,
    ) -> io::Result<Result<T, RpcError>> {
        let stream = self.stream.as_mut().ok_or_else(|| {
            io::Error::new(io::ErrorKind::NotConnected, "the private host stream was lost")
        })?;
        let id = self.next_id;
        self.next_id += 1;
        let result = Self::exchange(stream, id, method, params, skip_oversized);
        if result.is_err() {
            self.stream = None;
        }
        result
    }

    fn exchange<T: DeserializeOwned>(
        stream: &mut BufReader<UnixStream>,
        id: u64,
        method: &str,
        params: Value,
        skip_oversized: bool,
    ) -> io::Result<Result<T, RpcError>> {
        let mut line = json!({"v": 1, "id": id, "method": method, "params": params}).to_string();
        line.push('\n');
        stream.get_mut().write_all(line.as_bytes())?;
        let bytes = match read_response_line(stream) {
            Err(WireError::Limit) if skip_oversized => {
                skip_line(stream)?;
                return Ok(Err(RpcError::with_reason(
                    "E_BAD_REQUEST",
                    "managed result exceeds the response byte limit; request a narrower projection",
                    "result_limit",
                )));
            }
            other => other,
        };
        let bytes = bytes
            .map_err(|error| match error {
                WireError::Io(error) => error,
                _ => data_error(error),
            })?
            .ok_or_else(|| io::Error::new(io::ErrorKind::UnexpectedEof, "the host closed its stream"))?;
        if !stream.buffer().is_empty() {
            return Err(invalid("unsolicited data on the private host stream"));
        }
        let reply: Reply<'_> = object(&bytes)?;
        if reply.v != 1 || reply.id != id {
            return Err(invalid("private host reply does not match the request"));
        }
        match (reply.ok, reply.result, reply.error) {
            (true, Some(result), None) => object(result.get().as_bytes()).map(Ok),
            (false, None, Some(error)) => object(error.get().as_bytes()).map(Err),
            _ => Err(invalid("invalid private host reply envelope")),
        }
    }

    pub(super) fn tainted(&mut self) -> io::Result<bool> {
        #[derive(Deserialize)]
        struct Taint {
            tainted: bool,
        }
        self.call::<Taint>("inspect", json!({"brief": true}))
            .map(|report| report.tainted)
    }

    fn verified(
        &mut self,
        cell: &str,
        store: &Path,
        identity: &Identity,
    ) -> io::Result<(HostInspect, &Journal)> {
        let mut host: HostInspect = self.call("inspect", json!({"brief": true}))?;
        // Only the private writer can publish a commit. Ordinary reads should not
        // replay the entire journal or reopen artifact manifests on every request.
        if self.journal.as_ref().is_none_or(|j| j.history != host.history) {
            let checked = read_journal(store, false).and_then(|j| {
                j.validate(cell, store, identity)?;
                Ok(j)
            });
            self.journal = Some(checked.inspect_err(|_| self.stream = None)?);
        }
        let journal = self.journal.as_ref().expect("loaded above");
        let head = journal.head()?;
        host.caps.granted.sort_unstable();
        if host.cell_name != cell
            || host.generation != head.fact.generation
            || host.ir_hash != head.fact.candidate_ir_hash
            || host.state_type_hash != head.state_type_hash
            || host.caps.granted != head.fact.grants
            || host.history != journal.history
        {
            self.stream = None;
            return Err(invalid("private host inspection disagrees with the journal"));
        }
        Ok((host, journal))
    }

    pub(super) fn inspect(
        &mut self,
        cell: &str,
        store: &Path,
        identity: &Identity,
    ) -> io::Result<(InspectResult, bool)> {
        let (host, journal) = self.verified(cell, store, identity)?;
        Ok((
            InspectResult {
                cell: host.cell_name,
                status: ServiceStatus::Ready,
                host_status: Some(host.status),
                last_fault: host.last_fault,
                restored_tick: None,
                skipped_exec: None,
                commit_id: journal.commits.last().map(|commit| commit.fact.commit_id),
                ir_hash: Some(host.ir_hash),
                state_type_hash: Some(host.state_type_hash),
                granted: Some(host.caps.granted),
            },
            host.tainted,
        ))
    }

    pub(super) fn source(
        &mut self,
        cell: &str,
        store: &Path,
        identity: &Identity,
    ) -> io::Result<SourceResult> {
        let (host, journal) = self.verified(cell, store, identity)?;
        if host.tainted {
            return Err(invalid("the private host is tainted"));
        }
        // Only this stream can advance the generation; the supervisor serializes its calls.
        let commit_id = journal.head()?.fact.commit_id;
        let source: HostSource = self.call("source", json!({"format": "al"}))?;
        if source.format != "al" || source.ir_hash != host.ir_hash || source.text.len() > SOURCE_LIMIT {
            self.stream = None;
            return Err(invalid("private host source has an invalid format, hash or size"));
        }
        Ok(SourceResult {
            text: source.text,
            ir_hash: source.ir_hash,
            commit_id,
        })
    }

    pub(super) fn checkpoint(&mut self) -> io::Result<CheckpointResult> {
        self.call("checkpoint", json!({}))
    }

    /// §8.2 `state` with only the parameters the caller set; the host applies its defaults.
    pub(super) fn state(&mut self, params: &StateParams) -> io::Result<Result<StateResult, RpcError>> {
        self.call_bounded("state", serde_json::to_value(params).map_err(data_error)?, true)
    }

    pub(super) fn resume(&mut self) -> io::Result<Result<ResumeResult, RpcError>> {
        #[derive(Deserialize)]
        #[serde(deny_unknown_fields)]
        struct Resumed {
            status: HostStatus,
            #[serde(rename = "tick")]
            _tick: u64,
        }
        Ok(self.call_checked::<Resumed>("resume", json!({}))?.map(|r| ResumeResult { status: r.status }))
    }

    /// §7.3 `patch` with the managed fixed policy: full snapshot, one probation tick, the
    /// normal 200 ms deadline and only the proposal's approved grant extension.
    pub(super) fn patch(
        &mut self,
        so_path: &Path,
        ir_hash: &Hash,
        base_ir_hash: &Hash,
        note: &str,
        added_caps: &[String],
    ) -> io::Result<Result<PatchOutcome, RpcError>> {
        self.call_checked(
            "patch",
            json!({"so_path": so_path, "ir_hash": ir_hash, "base_ir_hash": base_ir_hash,
                "probation_ticks": 1, "deadline_ms": 200, "snapshot": "full", "grant": added_caps, "note": note}),
        )
    }

    pub(super) fn commits(
        &mut self,
        cell: &str,
        store: &Path,
        identity: &Identity,
    ) -> io::Result<Vec<CommitFact>> {
        self.journal = None; // reconciliation requires fresh, complete evidence
        let (host, journal) = self.verified(cell, store, identity)?;
        if host.tainted {
            return Err(invalid("cannot reconcile with a tainted host"));
        }
        Ok(journal.commits.iter().map(|commit| commit.fact.clone()).collect())
    }
}

/// The host's reply to a committed `patch` (§8.2).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PatchOutcome {
    pub old_gen: u64,
    pub new_gen: u64,
    pub migrated: bool,
    pub probation_ticks: u64,
}

/// Consume the rest of an oversized line through its LF.
fn skip_line(stream: &mut BufReader<UnixStream>) -> io::Result<()> {
    loop {
        let chunk = match stream.fill_buf() {
            Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
            other => other?,
        };
        if chunk.is_empty() {
            return Err(io::Error::new(io::ErrorKind::UnexpectedEof, "the host closed its stream"));
        }
        if let Some(end) = chunk.iter().position(|&b| b == b'\n') {
            stream.consume(end + 1);
            return Ok(());
        }
        let n = chunk.len();
        stream.consume(n);
    }
}

// A v0.1 journal record including LF cannot exceed AL_JSON_MAX_INPUT.
const JOURNAL_LINE_LIMIT: u64 = 1 << 20;
const MANIFEST_LIMIT: u64 = 64 << 20;

#[derive(Deserialize)]
struct Record {
    seq: u64,
    #[serde(rename = "time")]
    _time: i64,
    #[serde(flatten)]
    body: RecordBody,
}

#[derive(Deserialize)]
#[serde(tag = "type", rename_all = "snake_case")]
enum RecordBody {
    Reserve { #[serde(rename = "gen")] generation: u64 },
    Commit(CommitRecord),
    Checkpoint { commit: u64, #[serde(rename = "gen")] generation: u64 },
    Attempt {
        #[serde(rename = "gen", deserialize_with = "Option::deserialize")]
        generation: Option<u64>,
    },
    Exec { #[serde(rename = "gen")] generation: u64 },
    Fault { #[serde(rename = "gen")] generation: u64 },
}

#[derive(Deserialize, PartialEq, Eq)]
#[serde(rename_all = "snake_case")]
enum Transition {
    Start,
    Patch,
}

#[derive(Deserialize)]
struct CommitRecord {
    #[serde(rename = "gen")]
    generation: u64,
    transition: Transition,
    #[serde(deserialize_with = "Option::deserialize")]
    parent: Option<u64>,
    #[serde(deserialize_with = "Option::deserialize")]
    target: Option<u64>,
    artifact: Hash,
    ir_hash: Hash,
    #[serde(deserialize_with = "Option::deserialize")]
    base_ir_hash: Option<Hash>,
    state_type_hash: Hash,
    #[serde(deserialize_with = "Option::deserialize")]
    checkpoint: Option<CommitCheckpoint>,
    grants: Vec<String>,
    note: String,
}

#[derive(Deserialize)]
struct CommitCheckpoint {
    #[serde(rename = "bytes")]
    _bytes: u64,
}

struct Commit {
    fact: CommitFact,
    artifact: Hash,
    state_type_hash: Hash,
}

#[derive(Default)]
struct Journal {
    commits: Vec<Commit>,
    history: History,
}

impl Journal {
    fn head(&self) -> io::Result<&Commit> {
        self.commits.last().ok_or_else(|| invalid("the recovered journal has no root"))
    }

    fn validate(&self, cell: &str, store: &Path, identity: &Identity) -> io::Result<&Commit> {
        let head = self.head()?;
        let root = &self.commits[0];
        if cell != identity.cell
            || root.fact.candidate_ir_hash != identity.seed_hash
            || root.fact.grants != identity.seed_grants
        {
            return Err(invalid("the journal root does not match the bootstrap identity"));
        }
        check_manifest(store, cell, root)?;
        if head.artifact != root.artifact {
            check_manifest(store, cell, head)?;
        } else if head.fact.candidate_ir_hash != root.fact.candidate_ir_hash
            || head.state_type_hash != root.state_type_hash
        {
            return Err(invalid("the journal assigns different identities to one artifact"));
        }
        Ok(head)
    }
}

fn regular_file(path: &Path) -> io::Result<File> {
    let file = OpenOptions::new()
        .read(true)
        .custom_flags(libc::O_NOFOLLOW | libc::O_NONBLOCK)
        .open(path)?;
    if !file.metadata()?.is_file() {
        return Err(invalid("expected a regular host store file"));
    }
    Ok(file)
}

fn check_manifest(store: &Path, cell: &str, commit: &Commit) -> io::Result<()> {
    #[derive(Deserialize)]
    struct Manifest {
        cell_name: String,
        ir_hash: Hash,
        state_type_hash: Hash,
    }
    let path = store.join("artifacts").join(commit.artifact.as_str()).join("manifest.json");
    let file = regular_file(&path)?;
    if file.metadata()?.len() > MANIFEST_LIMIT {
        return Err(invalid("host artifact manifest is too large"));
    }
    let manifest: Manifest = serde_json::from_reader(BufReader::new(file)).map_err(data_error)?;
    if manifest.cell_name != cell
        || manifest.ir_hash != commit.fact.candidate_ir_hash
        || manifest.state_type_hash != commit.state_type_hash
    {
        return Err(invalid("host artifact manifest does not match its journal commit"));
    }
    Ok(())
}

fn read_journal(store: &Path, preflight: bool) -> io::Result<Journal> {
    let file = match regular_file(&store.join("journal.ndjson")) {
        Ok(file) => file,
        Err(error) if preflight && error.kind() == io::ErrorKind::NotFound => {
            return Ok(Journal::default());
        }
        Err(error) => return Err(error),
    };
    let len = file.metadata()?.len();
    let mut reader = BufReader::new(file.take(len));
    let journal = scan(&mut reader, preflight)?;
    if reader.get_ref().limit() != 0 {
        return Err(invalid("short read of the host journal"));
    }
    Ok(journal)
}

fn scan(reader: &mut impl BufRead, preflight: bool) -> io::Result<Journal> {
    let mut journal = Journal::default();
    let mut line = Vec::new();
    let mut seq = 0u64;
    let mut max_gen = 0;
    let mut pending = false;
    loop {
        line.clear();
        let n = (&mut *reader).take(JOURNAL_LINE_LIMIT).read_until(b'\n', &mut line)?;
        if n == 0 {
            return Ok(journal);
        }
        if line.pop() != Some(b'\n') {
            // Launch may ask the host to repair a torn tail; reconciliation may not ignore one.
            if preflight && (n as u64) < JOURNAL_LINE_LIMIT {
                return Ok(journal);
            }
            return Err(invalid("incomplete or oversized host journal record"));
        }
        let row: Record = object(&line)?;
        if seq >= row.seq {
            return Err(invalid("host journal sequence does not increase"));
        }
        seq = row.seq;
        let head = journal.commits.last();
        match row.body {
            RecordBody::Reserve { generation } if generation > max_gen => {
                max_gen = generation;
                pending = true;
                continue;
            }
            RecordBody::Commit(row) if pending && row.generation == max_gen => {
                journal.commits.push(commit_fact(seq, row, head)?);
                pending = false;
            }
            RecordBody::Checkpoint { commit, generation }
                if head.is_some_and(|h| h.fact.commit_id == commit && h.fact.generation == generation) =>
            {
                continue;
            }
            RecordBody::Attempt { generation } if head.is_some() => {
                if let Some(generation) = generation {
                    if !pending || generation != max_gen {
                        return Err(invalid("host journal attempt has no matching reservation"));
                    }
                    pending = false;
                }
            }
            RecordBody::Exec { generation } if head.is_some_and(|h| h.fact.generation == generation) => (),
            RecordBody::Fault { generation } if head.is_some_and(|h| h.fact.generation == generation) => continue,
            _ => return Err(invalid("host journal record is inconsistent with its prefix")),
        }
        journal.history.entries += 1;
        journal.history.last_seq = seq;
    }
}

fn commit_fact(seq: u64, mut row: CommitRecord, head: Option<&Commit>) -> io::Result<Commit> {
    row.grants.sort_unstable();
    if row.grants.iter().any(|grant| grant.is_empty() || grant.contains('\0'))
        || row.grants.windows(2).any(|p| p[0] == p[1])
        || row.note.contains('\0')
        || row.target.is_some()
    {
        return Err(invalid("invalid managed journal commit"));
    }
    let valid = match head {
        None => row.transition == Transition::Start
            && row.parent.is_none()
            && row.base_ir_hash.is_none()
            && row.checkpoint.is_some()
            && row.note.is_empty(),
        Some(head) => row.transition == Transition::Patch
            && row.parent == Some(head.fact.commit_id)
            && row.base_ir_hash.as_ref() == Some(&head.fact.candidate_ir_hash)
            && head.fact.grants.iter().all(|grant| row.grants.binary_search(grant).is_ok())
            && row.note.strip_prefix("managed:").is_some_and(|id| id.parse::<Hash>().is_ok()),
    };
    if !valid {
        return Err(invalid("invalid managed journal commit lineage"));
    }
    Ok(Commit {
        fact: CommitFact {
            commit_id: seq,
            parent: row.parent,
            note: row.note,
            grants: row.grants,
            candidate_ir_hash: row.ir_hash,
            generation: row.generation,
        },
        artifact: row.artifact,
        state_type_hash: row.state_type_hash,
    })
}

/// Read-only launch preflight. The host still acquires the store lock and recovers the journal.
pub(super) fn preflight(
    cell: &str,
    store: &Path,
    identity: &Identity,
) -> io::Result<Option<(u64, CommitFact)>> {
    if cell != identity.cell {
        return Err(invalid("the requested cell does not match the bootstrap identity"));
    }
    let mut journal = read_journal(store, true)?;
    if journal.commits.is_empty() {
        return Ok(None);
    }
    journal.validate(cell, store, identity)?;
    let root = journal.commits[0].fact.commit_id;
    Ok(journal.commits.pop().map(|head| (root, head.fact)))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_launch_preflight_may_ignore_a_torn_record() {
        let journal = b"{\"seq\":1,\"time\":0,\"type\":\"reserve\",\"gen\":1}\n{\"seq\":2,\"type\":\"commit\"";
        assert!(scan(&mut &journal[..], true).unwrap().commits.is_empty());
        assert!(scan(&mut &journal[..], false).is_err());
    }

    #[test]
    fn mismatched_reply_closes_the_connection_before_another_request() {
        let (client, mut host) = UnixStream::pair().unwrap();
        host.write_all(b"{\"v\":1,\"id\":2,\"ok\":true,\"result\":{\"tainted\":false}}\n")
            .unwrap();
        let mut rpc = Rpc::new(client).unwrap();
        assert_eq!(rpc.tainted().unwrap_err().kind(), io::ErrorKind::InvalidData);
        assert_eq!(rpc.checkpoint().unwrap_err().kind(), io::ErrorKind::NotConnected);
    }
}
