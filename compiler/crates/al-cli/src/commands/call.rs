//! Translate typed JSON arguments into literals, never interpolate unvalidated user text.
use std::collections::BTreeSet;
use std::fmt::Write;

use al_ir::{ProgramIr, TypeTable, qname, type_name};
use al_syntax::{CellMemberKind, FileKind, ItemKind, Mode, Signature};
use serde_json::{Value, json};

use super::{Command, connect, unit, verify};
use crate::args::{Args, Spec};
use crate::output::{Ctx, EXIT_DIAGNOSTICS, Failure, Outcome};

pub const COMMAND: Command = Command {
    name: "call", summary: "invoke a live entry with typed JSON arguments",
    spec: Spec { usage: "agentlang call <target> <fn> [json-args...] [--deadline-ms N]",
        valued: &["--deadline-ms"], flags: &[], positional: (2, usize::MAX) },
    run,
};

fn entry<'a>(ir: &'a ProgramIr, name: &str) -> Option<&'a Signature> {
    let FileKind::Program(items) = &ir.ast.kind else { return None };
    let (cell, state) = items.iter().find_map(|item| match &item.kind {
        ItemKind::Cell { name, members } => members.iter().find_map(|m| match &m.kind {
            CellMemberKind::State(s) => Some((name.as_str(), s)), _ => None,
        }), _ => None,
    })?;
    let member = name.strip_prefix(cell).and_then(|s| s.strip_prefix('.')).unwrap_or(name);
    if matches!(member, "init" | "step" | "destroy") { return None; }
    items.iter().find_map(|item| {
        let ItemKind::Function(f) = &item.kind else { return None };
        let sig = &f.signature;
        let first = sig.params.first()?;
        (sig.name.name == cell && sig.name.member.as_deref() == Some(member)
            && matches!(first.mode, Mode::In | Mode::InOut) && type_name(&first.ty) == *state).then_some(sig)
    })
}

// Even None or an empty arena cannot make a handle-bearing parameter representable.
fn contains_handles<'a>(types: &'a TypeTable, root: &'a str) -> bool {
    let mut seen = BTreeSet::new();
    let mut pending = vec![root];
    while let Some(name) = pending.pop() {
        if !seen.insert(name) { continue; }
        if let Some(t) = types.get(name) {
            if matches!(t.kind.as_str(), "handle" | "arena") { return true; }
            pending.extend(t.elem.as_deref());
            pending.extend(t.fields.iter().map(|f| f.ty.as_str()));
        }
    }
    false
}

fn float(v: &Value, ty: &str) -> Option<String> {
    if let Some(s) = v.as_str() {
        let numerator = match s { "NaN" => "0.0", "Infinity" => "1.0", "-Infinity" => "-1.0", _ => return None };
        return Some(format!("({numerator}{ty} / 0.0{ty})"));
    }
    let n = v.as_number()?.to_string();
    if ty == "f32" {
        let x: f32 = n.parse().ok()?;
        x.is_finite().then(|| format!("{x:?}f32"))
    } else {
        let x: f64 = n.parse().ok()?;
        x.is_finite().then(|| format!("{x:?}f64"))
    }
}

fn literal(types: &TypeTable, ty: &str, v: &Value, out: &mut String) -> Option<()> {
    let t = types.get(ty)?;
    match t.kind.as_str() {
        "struct" => {
            if v.as_object()?.len() != t.fields.len() { return None; }
            write!(out, "{ty} {{").ok()?;
            for f in &t.fields {
                write!(out, "{}: ", f.name).ok()?;
                literal(types, &f.ty, v.get(&f.name)?, out)?;
                out.push(',');
            }
            out.push('}');
        }
        "enum" => {
            let variant = v.as_str()?;
            if !t.variants.iter().any(|s| s == variant) { return None; }
            write!(out, "{ty}::{variant}").ok()?;
        }
        "array" => {
            let a = v.as_array()?;
            if a.len() != t.count? as usize { return None; }
            out.push('[');
            for x in a { literal(types, t.elem.as_deref()?, x, out)?; out.push(','); }
            out.push(']');
        }
        "option" => {
            if v.is_null() { out.push_str("None"); } else {
                if v.as_object()?.len() != 1 { return None; }
                out.push_str("Some(");
                literal(types, t.elem.as_deref()?, v.get("some")?, out)?;
                out.push(')');
            }
        }
        _ if ty == "bool" => out.push_str(if v.as_bool()? { "true" } else { "false" }),
        _ if matches!(ty, "f32" | "f64") => out.push_str(&float(v, ty)?),
        _ if ty.starts_with(['u', 'i']) => {
            let bits = t.size * 8;
            let n: i128 = v.as_number()?.to_string().parse().ok()?;
            let signed = ty.starts_with('i');
            let limit = 1i128 << (bits - u32::from(signed));
            if n < if signed { -limit } else { 0 } || n >= limit { return None; }
            write!(out, "{n}{ty}").ok()?;
        }
        _ => return None,
    }
    Some(())
}

fn run(ctx: &mut Ctx, args: &Args) -> Outcome {
    let deadline = unit::deadline(args)?;
    let (_, mut client) = connect(ctx, args)?;
    let live = verify::fetch_live(&mut client)?;
    let name = &args.pos[1];
    let bad = |msg: String| Failure::new(EXIT_DIAGNOSTICS, "E_CALL_ARG", msg, json!({"entry": name}));
    let sig = entry(&live.ir, name).ok_or_else(|| bad(format!("{name} is not an entry of the live cell")))?;
    let params = &sig.params[1..];
    if params.len() != args.pos.len() - 2 {
        let mut f = bad(format!("{name} expects {} JSON argument(s), got {}", params.len(), args.pos.len() - 2));
        if let Some(p) = params.get(args.pos.len() - 2) { f = f.with_detail("parameter", json!(p.name)).with_detail("expected", json!(type_name(&p.ty))); }
        return Err(f);
    }
    let read_only = sig.params[0].mode == Mode::In;
    let ret = sig.ret.as_ref().map(type_name);
    let eval = read_only && sig.caps.as_deref().unwrap_or_default().is_empty()
        && ret.as_ref().is_some_and(|ty| live.ir.types.get(ty).is_some_and(|t| t.copy));
    let mut prefix = String::new();
    let mut call = format!("{}({} state", qname(&sig.name), if read_only { "in" } else { "inout" });
    for (i, (p, arg)) in params.iter().zip(&args.pos[2..]).enumerate() {
        let ty = type_name(&p.ty);
        if contains_handles(&live.ir.types, &ty) {
            return Err(Failure::new(EXIT_DIAGNOSTICS, "E_CALL_ARG_UNSUPPORTED", format!("{}: {ty} contains handles", p.name),
                json!({"parameter":p.name,"expected":ty,"hint":"Read the handle or arena from state inside exec."})));
        }
        let invalid = || bad(format!("{}: expected {ty} in JSON encoding", p.name))
            .with_detail("parameter", json!(p.name)).with_detail("expected", json!(ty));
        let v = serde_json::from_str(arg).map_err(|_| invalid())?;
        call.push_str(", ");
        if p.mode == Mode::InOut {
            write!(prefix, "let mut arg{i}: {ty} = ").unwrap();
            literal(&live.ir.types, &ty, &v, &mut prefix).ok_or_else(invalid)?;
            prefix.push_str(";\n");
            write!(call, "inout arg{i}").unwrap();
        } else {
            if p.mode == Mode::In { call.push_str("in "); }
            literal(&live.ir.types, &ty, &v, &mut call).ok_or_else(invalid)?;
        }
    }
    call.push(')');
    let checked = if eval && prefix.is_empty() {
        ctx.add_source("<eval>", &call);
        al_check::check_eval(&live.ir, &call)
    } else {
        if ret.is_some() { prefix.push_str("return "); }
        prefix.push_str(&call);
        prefix.push(';');
        ctx.add_source(if eval { "<eval>" } else { "<exec>" }, &prefix);
        if eval { al_check::check_call_eval(&live.ir, &prefix, ret.as_deref().unwrap()) }
        else { al_check::check_exec(&live.ir, &prefix, ret.as_deref()) }
    };
    unit::submit(ctx, &mut client, &live, checked, deadline)
}

#[cfg(test)]
#[path = "../../tests/cli_modules/call_args.rs"]
mod call_args;
