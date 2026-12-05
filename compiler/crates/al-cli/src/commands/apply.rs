//! Derive a patch from a checked, edited copy of the running program.
mod migrations;

use std::path::Path;

use al_check::diff::{check_exact, derive_patch};
use al_ir::{PrefixError, resolve_prefix};
use al_syntax::{FileKind, Program};
use serde_json::json;

use super::{Command, connect, patch, verify};
use crate::args::{Args, Spec};
use crate::output::{Ctx, EXIT_DIAGNOSTICS, EXIT_USAGE, Failure, Outcome, Success};
use crate::pipeline;

pub const COMMAND: Command = Command {
    name: "apply",
    summary: "derive and verify a patch from an edited full source",
    spec: Spec {
        usage: "agentlang apply <target> <program.al | project.alproj> (--base HASH | --assume-current) [--migrate FILE] [--dry-run] [--emit-patch FILE] [--probation-ticks N] [--deadline-ms N] [--snapshot full|none] [--grant caps] [--note TEXT]",
        valued: &["--base", "--migrate", "--emit-patch", "--probation-ticks", "--deadline-ms", "--snapshot", "--grant", "--note"],
        flags: &["--assume-current", "--dry-run"], positional: (2, 2),
    },
    run,
};

fn check_base(args: &Args, live: &str) -> Result<(), Failure> {
    match (args.get("--base"), args.has("--assume-current")) {
        (None, false) => Err(Failure::new(EXIT_USAGE, "E_APPLY_BASE_REQUIRED",
            format!("pass the --base hash from the source you edited (live: #{live})"), json!({"ir_hash": live}))),
        (None, true) => Ok(()),
        (Some(_), true) => Err(Failure::usage("--base and --assume-current exclude each other", args.usage)),
        (Some(hash), false) => match resolve_prefix(hash, [live]) {
            Ok(_) => Ok(()),
            Err(PrefixError::Invalid) => Err(Failure::usage("--base needs 8 to 64 lowercase hex digits, optionally prefixed by #", args.usage)),
            Err(_) => Err(Failure::new(EXIT_DIAGNOSTICS, "E_PATCH_STALE_BASE", "the running program no longer matches the edited base",
                json!({"expected": live, "actual": hash.trim_start_matches('#')}))),
        },
    }
}

fn run(ctx: &mut Ctx, args: &Args) -> Outcome {
    let grants = args.list("--grant");
    let params = patch::params(args, &grants)?;
    let (_, mut client) = connect(ctx, args)?;
    let live = verify::fetch_live(&mut client)?;
    check_base(args, &live.ir_hash)?;
    let edited = pipeline::check_file(ctx, &args.pos[1])?;
    let blocks = match args.get("--migrate") {
        Some(path) => migrations::load(path, &live.cell_name, &live.ir_hash)?,
        None => Vec::new(),
    };
    let derived = derive_patch(&live.ir, &edited, &blocks).map_err(|ds| {
        ctx.extend(ds);
        Failure::diagnostics(&ctx.diagnostics)
    })?;
    let file = Program { span: derived.patch.span.clone(), kind: FileKind::Patch(derived.patch),
        focus: None, parts: None, cap_locations: None, trivia: Default::default() };
    let text = al_syntax::fmt_program(&file);
    // Verify the exact bytes that can be replayed, including migrate-body source spans.
    let label = args.get("--emit-patch").unwrap_or("<derived-patch>");
    let (Some(Program { kind: FileKind::Patch(patch), .. }), _) = al_syntax::parse_program(&text, label) else {
        return Err(Failure::internal("the derived patch could not be parsed"));
    };
    let mut outcome = live.verify(&patch, &grants);
    if !outcome.diagnostics.is_empty() {
        ctx.add_source(label, &text);
        migrations::add_fixes(&mut outcome.diagnostics, &live.ir, &edited, &patch.kind);
    }
    let verified = pipeline::checked_patch(ctx, text, outcome)?;
    let reordered = check_exact(verified.outcome.merged.as_ref().expect("verified"), &edited).map_err(Failure::internal)?;
    if let Some(path) = args.get("--emit-patch") {
        al_codegen_c::write_atomic(Path::new(path), verified.source.as_bytes()).map_err(|e| Failure::io(path, "write", &e))?;
    }
    let mut success = if args.has("--dry-run") {
        let facts = pipeline::verified_facts(&verified, &live);
        let human = verify::human(&facts);
        Success::with_human(facts, human)
    } else {
        patch::submit(&mut client, &live, &verified, params)?
    };
    success.result["changed"] = json!(derived.changed);
    success.result["added"] = json!(derived.added);
    success.result["removed"] = json!(derived.removed);
    success.result["migration"] = json!(verified.outcome.plan);
    success.result["reordered"] = json!(reordered);
    if reordered && let Some(human) = &mut success.human {
        human.push_str(" (source order follows the patch merge)");
    }
    Ok(success)
}
