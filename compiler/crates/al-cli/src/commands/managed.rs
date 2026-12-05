//! Source-only clients. Neither endpoint uses standalone process discovery.
use std::io::{self, BufReader, Read, Write};
use std::os::fd::{AsRawFd, FromRawFd};
use std::os::unix::net::UnixStream;

use al_cli::managed_wire::{self as wire, AgentMethod, AgentResult, EmptyParams, Endpoint, Hash,
    Method, OperatorMethod, OperatorResult, Receipt, Request, RpcError, Success as Reply};
use serde_json::{Value, json};

use super::Command;
use crate::args::{Args, Spec};
use crate::output::{EXIT_DIAGNOSTICS, EXIT_REFUSED, EXIT_TARGET, Failure, Outcome, Success};

pub const MANAGED: Command = Command {
    name: "managed", summary: "send one params object from stdin to the delegated agent stream",
    spec: Spec { usage: "agentlang managed --fd FD METHOD --json", valued: &["--fd"], flags: &[], positional: (1, 1) },
    run: |_, args| run(Endpoint::Agent, args),
};
pub const OPERATOR: Command = Command {
    name: "operator", summary: "send one params object from stdin to the operator socket",
    spec: Spec { usage: "agentlang operator --socket PATH METHOD --json", valued: &["--socket"], flags: &[], positional: (1, 1) },
    run: |_, args| run(Endpoint::Operator, args),
};

fn transport(e: impl std::fmt::Display) -> Failure {
    Failure::transport(e.to_string(), json!({}))
}

fn delegated(fd: i32) -> io::Result<UnixStream> {
    // The argument may not be an open fd. Only take ownership of a successful duplicate.
    let copy = unsafe { libc::fcntl(fd, libc::F_DUPFD_CLOEXEC, 3) };
    if copy < 0 { return Err(io::Error::last_os_error()); }
    let stream = unsafe { UnixStream::from_raw_fd(copy) };
    stream.peer_addr()?; // connected AF_UNIX, not a file, listener or TCP connection
    let mut kind: libc::c_int = 0;
    let mut size = size_of_val(&kind) as libc::socklen_t;
    if unsafe { libc::getsockopt(stream.as_raw_fd(), libc::SOL_SOCKET, libc::SO_TYPE,
        (&raw mut kind).cast(), &mut size) } < 0 { return Err(io::Error::last_os_error()); }
    if kind != libc::SOCK_STREAM { return Err(io::Error::other("expected a Unix stream socket")); }
    Ok(stream)
}

fn service_error(error: RpcError) -> Failure {
    let exit = if error.code == "E_TRANSPORT" { EXIT_TARGET }
        else if error.details.get("diagnostics").and_then(Value::as_array)
            .is_some_and(|ds| ds.iter().any(|d| d["severity"] == "error")) { EXIT_DIAGNOSTICS }
        else { EXIT_REFUSED };
    Failure::new(exit, error.code, error.message, Value::Object(error.details))
}

fn check_error_proposal(error: &RpcError, expected: Option<&Hash>) -> Result<(), Failure> {
    if let Some(id) = expected
        && let Some(reply_id) = error.details.get("proposal_id")
        && reply_id.as_str() != Some(id.as_str()) {
        return Err(transport("error for a different proposal"));
    }
    Ok(())
}

fn exchange(io: &mut BufReader<UnixStream>, req: &Request, frame: &[u8]) -> Result<wire::Reply, Failure> {
    io.get_mut().write_all(frame).map_err(transport)?;
    let line = wire::read_response_line(io).map_err(transport)?.ok_or_else(|| transport("EOF before reply"))?;
    req.decode_reply(&line).map_err(transport)
}

fn run(endpoint: Endpoint, args: &Args) -> Outcome {
    let usage = |msg| Failure::usage(msg, args.usage);
    let flag = match endpoint { Endpoint::Agent => "--fd", Endpoint::Operator => "--socket" };
    let addr = args.get(flag).filter(|s| !s.is_empty() && args.ordered.len() == 1)
        .ok_or_else(|| usage(format!("specify {flag} exactly once")))?;
    let fd = if endpoint == Endpoint::Agent {
        Some(addr.parse::<i32>().ok().filter(|n| *n > 2)
            .ok_or_else(|| usage("expected an inherited fd above stderr".into()))?)
    } else { None };
    let mut params = String::new();
    io::stdin().lock().take(wire::REQUEST_LINE_LIMIT as u64 + 1).read_to_string(&mut params)
        .map_err(|e| usage(e.to_string()))?;
    let id = std::process::id().to_string();
    let req = Request::from_params(endpoint, id, &args.pos[0], &params).map_err(|e| usage(e.error.message))?;
    let frame = req.encode().map_err(|e| usage(e.to_string()))?;
    let mut io = BufReader::new(match fd {
        Some(fd) => delegated(fd),
        None => UnixStream::connect(addr),
    }.map_err(transport)?);
    let expected = match &req.method {
        Method::Agent(AgentMethod::Submit(p)) => {
            let inspect = Request { id: format!("{}-inspect", req.id), method: Method::Agent(AgentMethod::Inspect(EmptyParams {})) };
            let reply = exchange(&mut io, &inspect, &inspect.encode().map_err(transport)?)
                .and_then(|r| r.map_err(service_error)).map_err(|mut f| {
                    f.message = format!("submit was not sent: preliminary inspect failed: {}", f.message);
                    f
                })?;
            let Reply::Agent(AgentResult::Inspect(info)) = reply
                else { unreachable!("decode_reply validates the result against the request") };
            Some(p.proposal_id(&info.cell))
        }
        Method::Agent(AgentMethod::Proposal(p)) | Method::Operator(OperatorMethod::Approve(p) | OperatorMethod::Deny(p))
            => Some(p.proposal_id.clone()),
        _ => None,
    };
    exchange(&mut io, &req, &frame)
        .and_then(|reply| outcome(reply, expected.as_ref()))
        .map_err(|mut f| {
            if f.code == "E_TRANSPORT" {
                let guidance = match &req.method {
                    Method::Agent(AgentMethod::Submit(_)) =>
                        "; use managed proposal to look up this ID (on a fresh delegated channel if the stream was lost or corrupted); keep the original params and nonce",
                    Method::Agent(AgentMethod::Proposal(_)) =>
                        "; repeat the lookup on a fresh delegated channel if the stream was lost or corrupted",
                    Method::Operator(OperatorMethod::Approve(_) | OperatorMethod::Deny(_)) =>
                        "; check this proposal's receipt before making another decision",
                    Method::Operator(OperatorMethod::Checkpoint(_) | OperatorMethod::Resume(_)) =>
                        "; inspect the service before repeating this operation",
                    _ => "",
                };
                f.message.push_str(guidance);
            }
            if let Some(id) = expected { f = f.with_detail("proposal_id", json!(id)); }
            f
        })
}

fn outcome(reply: wire::Reply, expected: Option<&Hash>) -> Outcome {
    let mut reply = match reply {
        Ok(reply) => reply,
        Err(error) => {
            check_error_proposal(&error, expected)?;
            return Err(service_error(error));
        }
    };
    match &reply {
        Reply::Agent(AgentResult::Proposal(r) | AgentResult::Submit(r)) |
        Reply::Operator(OperatorResult::Approve(r) | OperatorResult::Deny(r)) => {
            if expected != Some(r.proposal_id()) { return Err(transport("receipt for a different proposal")); }
            if let Receipt::Denied { error, .. } | Receipt::Failed { error, .. } | Receipt::NotCommitted { error, .. } = r {
                check_error_proposal(error, expected)?;
                if !matches!(reply, Reply::Agent(AgentResult::Proposal(_))) {
                    return Err(service_error(error.clone()));
                }
            }
        }
        _ => (),
    }
    // Do not reorder or reparse the reflective walker's typed value.
    let raw = match &mut reply {
        Reply::Agent(AgentResult::State(s)) => Some(std::mem::take(&mut s.value)),
        _ => None,
    };
    let result = serde_json::to_value(reply).map_err(transport)?;
    Ok(Success { result, human: None, verbatim: false, kept: Vec::new(), exit: crate::output::EXIT_OK }.keeping("value", raw))
}
