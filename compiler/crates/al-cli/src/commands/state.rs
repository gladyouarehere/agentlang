//! `agentlang state <target> [--path P] [--limit N] [--offset N] [--depth N]`.

use serde_json::{Map, Value, json};

use super::{Command, simple};
use crate::args::{Args, Spec};
use crate::output::{Ctx, Outcome};

pub const COMMAND: Command = Command {
    name: "state",
    summary: "typed JSON of the live state or a sub-value",
    spec: Spec { usage: "agentlang state <target> [--path P] [--limit N] [--offset N] [--depth N]",
        valued: &["--path", "--limit", "--offset", "--depth"], flags: &[], positional: (1, 1) },
    run,
};

fn human(v: &Value) -> String {
    let mut text = format!("{} #{}\n{}", v["type"].as_str().unwrap_or("?"), v["type_hash"].as_str().unwrap_or("?"),
        serde_json::to_string_pretty(&v["value"]).unwrap_or_default());
    if v["truncated"] == json!(true) { text.push_str(&format!("\n(truncated; total {})", v["total"])); }
    text
}

fn run(ctx: &mut Ctx, args: &Args) -> Outcome {
    let mut params = Map::new();
    if let Some(path) = args.get("--path") { params.insert("path".into(), json!(path)); }
    for (flag, key) in [("--limit", "limit"), ("--offset", "offset"), ("--depth", "depth")] {
        if let Some(n) = args.u64(flag)? { params.insert(key.into(), json!(n)); }
    }
    simple(ctx, args, "state", Value::Object(params), human)
}
