//! `agentlang verify <target> <patch.al> [--grant caps]`: dry-run a patch against the live
//! program. Nothing in the running process changes.

use serde_json::{Value, json};

use super::{Command, connect};
use crate::args::{Args, Spec};
use crate::client::Client;
use crate::output::{Ctx, Failure, Outcome, Success};
use crate::pipeline::{self, Live};

pub const COMMAND: Command = Command {
    name: "verify",
    summary: "dry-run a patch against the live program",
    spec: Spec { usage: "agentlang verify <target> <patch.al> [--grant caps]", valued: &["--grant"], flags: &[], positional: (2, 2) },
    run,
};

/// Fetches the running program's canonical IR and grants. Both come from separate requests, so
/// they are re-read until they describe the same generation.
pub fn fetch_live(client: &mut Client) -> Result<Live, Failure> {
    for _ in 0..5 {
        let inspect = client.call("inspect", json!({"brief": true}))?;
        let source = client.call("source", json!({"format": "ir"}))?;
        let ir_hash = source["ir_hash"].as_str().unwrap_or_default().to_string();
        if inspect["ir_hash"].as_str() != Some(ir_hash.as_str()) { continue; }
        let text = source["text"].as_str().unwrap_or_default();
        let ir = al_ir::parse(text.as_bytes())
            .map_err(|e| Failure::internal(format!("cannot decode the live program's ir.json: {e}")))?;
        let local = pipeline::finalize(&ir)?;
        if local.ir_hash != ir_hash {
            return Err(Failure::internal("the live ir.json does not reproduce the live ir_hash")
                .with_detail("live", json!(ir_hash)).with_detail("decoded", json!(local.ir_hash)));
        }
        let granted = inspect["caps"]["granted"].as_array().map(|a| a.iter().filter_map(|c| c.as_str().map(String::from)).collect())
            .unwrap_or_default();
        return Ok(Live { cell_name: local.manifest.cell_name, ir, ir_hash, granted, generation: inspect["generation"].clone() });
    }
    Err(Failure::transport("the running program changed during every attempt to read it", json!({})))
}

pub fn human(v: &Value) -> String {
    format!("patch verifies: {} #{} → #{}{}", v["cell_name"].as_str().unwrap_or(""), v["base_ir_hash"].as_str().unwrap_or(""),
        v["ir_hash"].as_str().unwrap_or(""), if v["migrates"] == json!(true) { " (migrates state)" } else { "" })
}

fn run(ctx: &mut Ctx, args: &Args) -> Outcome {
    let (_, mut client) = connect(ctx, args)?;
    let live = fetch_live(&mut client)?;
    drop(client);
    let verified = pipeline::verify(ctx, &live, &args.pos[1], &args.list("--grant"))?;
    let mut result = pipeline::verified_facts(&verified, &live);
    result["generation"] = live.generation.clone();
    let text = human(&result);
    Ok(Success::with_human(result, text))
}
