//! `agentlang help`: the command list.

use serde_json::json;

use super::{COMMANDS, Command};
use crate::args::{Args, Spec};
use crate::output::{Ctx, Outcome, Success};

pub const COMMAND: Command = Command {
    name: "help",
    summary: "list the commands",
    spec: Spec { usage: "agentlang help", valued: &[], flags: &[], positional: (0, 1) },
    run,
};

fn run(_ctx: &mut Ctx, _args: &Args) -> Outcome {
    let list: Vec<_> = COMMANDS.iter().map(|c| json!({"name": c.name, "usage": c.spec.usage, "summary": c.summary})).collect();
    let mut human = String::from("agentlang [--json] [--socket-dir DIR] <command> ...\n\n");
    for c in COMMANDS { human.push_str(&format!("  {:<70} {}\n", c.spec.usage, c.summary)); }
    human.push_str("\nA <target> is a cell name, <name>-<pid>, a pid, or a socket path.\n");
    Ok(Success::with_human(json!({"commands": list}), human))
}
