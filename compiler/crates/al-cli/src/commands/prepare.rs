//! `agentlang prepare <source-reply.json> <before> <edited> [--migrate FILE] [--nonce HEX]`:
//! turn an edit of a saved live program into the params of `managed verify` or `managed submit`,
//! offline (DESIGN.md §10.4).
//!
//! The saved `managed source --json` reply and the pristine workspace are checked against each
//! other first ([`prepare_base`]); only then is the edit read and derived on the ordinary `diff`
//! path against that pristine base. The params carry the saved commit exactly, the saved hash and
//! the canonical ordinary patch, plus the caller's nonce for `submit`. They never carry a path,
//! a native artifact, a proposal id or an approval.
//!
//! No socket, target discovery, C compiler, file write, grant or generated nonce is involved:
//! identical inputs produce identical bytes. Only the managed endpoint decides whether the params
//! are still current and admissible.

use al_cli::managed_wire::{Nonce, SOURCE_LIMIT, SubmitParams, VerifyParams};
use serde::Serialize;
use serde_json::json;

use super::{Command, apply, diff, prepare_base};
use crate::args::{Args, Spec};
use crate::output::{Ctx, EXIT_USAGE, Failure, Outcome, Success};
use crate::pipeline;

pub const COMMAND: Command = Command {
    name: "prepare",
    summary: "prepare managed verify or submit params offline from a saved source reply",
    spec: Spec {
        usage: "agentlang prepare <source-reply.json> <before.al | before.alproj> <edited.al | edited.alproj> [--migrate FILE] [--nonce HEX]",
        valued: &["--migrate", "--nonce"], flags: &[], positional: (3, 3),
    },
    run,
};

/// Every option names one explicit input; a repetition is ambiguous, never "the last one wins".
fn once(args: &Args) -> Result<(), Failure> {
    for name in COMMAND.spec.valued {
        if args.ordered.iter().filter(|(key, _)| key == name).count() > 1 {
            return Err(Failure::usage(format!("specify {name} at most once"), args.usage));
        }
    }
    Ok(())
}

fn nonce(args: &Args) -> Result<Option<Nonce>, Failure> {
    args.get("--nonce").map(|hex| hex.parse::<Nonce>().map_err(|_| {
        Failure::usage("--nonce needs exactly 32 lowercase hexadecimal digits; reuse the nonce of a submission whose reply was lost", args.usage)
    })).transpose()
}

/// Text mode prints the params object alone, so stdout can be piped into `agentlang managed`.
fn params<T: Serialize>(params: &T) -> Outcome {
    let result = serde_json::to_value(params).map_err(|e| Failure::internal(format!("cannot encode the params: {e}")))?;
    let mut text = serde_json::to_string(params).map_err(|e| Failure::internal(format!("cannot encode the params: {e}")))?;
    text.push('\n');
    Ok(Success::verbatim(result, text))
}

fn run(ctx: &mut Ctx, args: &Args) -> Outcome {
    // Usage first: nothing is read when the command line is wrong.
    once(args)?;
    let nonce = nonce(args)?;
    let migrate = args.get("--migrate");
    if migrate == Some("") {
        return Err(Failure::usage("--migrate needs a file", args.usage));
    }
    let checked = prepare_base::check(ctx, &args.pos[0], &args.pos[1])?;
    let edited = pipeline::check_file(ctx, &args.pos[2])?;
    let derivation = apply::derive(ctx, &checked.base, &edited, migrate, "<derived-patch>",
        diff::ceiling(&edited), None)?;
    let source = derivation.verified.source;
    if source.len() > SOURCE_LIMIT {
        return Err(Failure::new(EXIT_USAGE, "E_USAGE",
            format!("the derived patch has {} bytes; managed source is limited to {SOURCE_LIMIT} UTF-8 bytes", source.len()),
            json!({"reason": "limit", "limit": "patch_bytes", "bytes": source.len()})));
    }
    let base_ir_hash = checked.base.ir_hash.parse()
        .map_err(|e| Failure::internal(format!("the checked base hash is not a full hash: {e}")))?;
    let base_commit = checked.commit_id;
    match nonce {
        None => params(&VerifyParams { base_commit, base_ir_hash, source }),
        Some(nonce) => params(&SubmitParams { base_commit, base_ir_hash, source, nonce }),
    }
}
