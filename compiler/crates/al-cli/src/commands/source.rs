//! `agentlang source <target> [--ir]`: the program that is actually running.

use serde_json::json;

use super::{Command, connect};
use crate::args::{Args, Spec};
use crate::output::{Ctx, Outcome, Success};

pub const COMMAND: Command = Command {
    name: "source",
    summary: "the canonical source (or ir.json) of the running generation",
    spec: Spec { usage: "agentlang source <target> [--ir]", valued: &[], flags: &["--ir"], positional: (1, 1) },
    run,
};

fn run(ctx: &mut Ctx, args: &Args) -> Outcome {
    let (_, mut client) = connect(ctx, args)?;
    let format = if args.has("--ir") { "ir" } else { "al" };
    let result = client.call("source", json!({"format": format}))?;
    // Without --json the text alone goes to stdout, byte for byte, so `agentlang source t > f.al`
    // gives the file and `agentlang source t --ir` hashes to the running ir_hash (DESIGN.md §3).
    let text = result["text"].as_str().unwrap_or("").to_string();
    Ok(Success::verbatim(result, text))
}
