//! Verify against the exact generation the client read. Nothing mutates the base IR.
use std::collections::{BTreeSet, HashMap};

use al_ir::{FinalIr, Lineage, ProgramIr, finalize, lower, qname};
use al_syntax::{CellMemberKind, Diagnostic, FileKind, ItemKind, Node, Patch, PatchItem, PatchItemKind,
    Removal, diag::{Fix, Severity}};
use serde_json::json;

use crate::{CheckedMigrate, MigrationPlan, Options, Platform, check_program, error, migrate};

#[derive(Default)]
pub struct PatchOutcome {
    pub merged: Option<FinalIr>,
    pub plan: Option<MigrationPlan>,
    pub migrations: Vec<CheckedMigrate>,
    pub diagnostics: Vec<Diagnostic>,
}

/// The `Patch` wrapper retains the source positions of the declaration and its base anchor.
pub fn verify_patch(live: &ProgramIr, granted_caps: &[String], extra_grants: &[String],
    patch: &Patch, platform: &Platform, options: &Options) -> PatchOutcome
{
    let mut out = PatchOutcome::default();
    let internal = |message| error("E_INTERNAL", &patch.span, message, json!({}));
    let base = match finalize(live, None) {
        Ok(base) => base,
        Err(e) => { out.diagnostics.push(internal(e)); return out; }
    };
    let decl = &patch.kind;
    if al_ir::is_run_once(&live.ast) {
        out.diagnostics.push(crate::diff::run_once_patch(patch.diagnostic_span(), Some(&decl.name)));
        return out;
    }
    if decl.name != base.manifest.cell_name {
        out.diagnostics.push(error("E_PATCH_CELL_MISMATCH", patch.diagnostic_span(), "Patch names a different cell",
            json!({"expected":base.manifest.cell_name, "actual":decl.name})));
        return out;
    }
    if !base.ir_hash.starts_with(&decl.base) {
        let token = patch.part(0);
        let mut d = error("E_PATCH_STALE_BASE", token.unwrap_or(&patch.span), "The running program no longer matches the patch base",
            json!({"expected":base.ir_hash, "actual":decl.base}));
        if let Some(span) = token {
            d.fixes.push(Fix { span: span.clone(), replacement: format!("#{}", base.ir_hash),
                description: "Re-read the live source before updating the base hash".into() });
        }
        out.diagnostics.push(d);
        return out;
    }

    // Reparse the canonical base, not its author's original file: inherited spans and
    // fixes must address the same bytes another client can fetch from `source`.
    let label = format!("<live:{}@{}>", decl.name, &base.ir_hash[..8]);
    let (Some(mut ast), _) = al_syntax::parse_program(&base.source, &label) else {
        out.diagnostics.push(internal("Cannot parse the live program's canonical source".into()));
        return out;
    };
    let FileKind::Program(items) = &mut ast.kind else { unreachable!("finalize requires a program") };
    merge(items, &decl.items, &mut out.diagnostics);
    if has_errors(&out.diagnostics) { return out; }
    let (mut ir, mut ds) = lower(ast);
    if !has_errors(&ds) { ds.extend(check_program(&mut ir, platform, options)); }
    for d in &mut ds {
        if d.code == "E_HOOK_SIG" { d.code = "E_PATCH_BAD_HOOK_SIG"; }
        if d.span.file.as_ref() == label.as_str() {
            d.details["inherited"] = true.into();
            d.message.push_str(" (inherited from the running program)");
        }
    }
    out.diagnostics = ds;
    if has_errors(&out.diagnostics) { return out; }
    let lineage = Lineage { base_ir_hash: base.ir_hash, migration: None };
    let mut merged = match finalize(&ir, Some(&lineage)) {
        Ok(result) => result,
        Err(e) => { out.diagnostics.push(internal(e)); return out; }
    };
    let blocks: Vec<_> = decl.items.iter().filter(|p| matches!(p.kind, PatchItemKind::Migrate { .. })).collect();
    if blocks.is_empty() && merged.ir_hash == lineage.base_ir_hash {
        out.diagnostics.push(error("E_PATCH_NOOP", &patch.span, "Patch leaves the program unchanged",
            json!({"ir_hash":merged.ir_hash})));
    }
    let missing: BTreeSet<_> = merged.manifest.caps.iter()
        .filter(|cap| !granted_caps.contains(cap) && !extra_grants.contains(cap)).collect();
    if !missing.is_empty() {
        let span = decl.items.iter().rev().find(|p| matches!(p.kind, PatchItemKind::Member(CellMemberKind::Caps(_))))
            .map_or(&patch.span, |p| &p.span);
        out.diagnostics.push(error("E_PATCH_CAP_ESCALATION", span, "Patch requests capabilities not granted by the process or request",
            json!({"missing":missing})));
    }
    if !has_errors(&out.diagnostics) {
        let (plan, bodies, ds) = migrate::plan(live, &ir, &base.manifest.state_type, &merged.manifest.state_type,
            &blocks, options, &patch.span);
        out.diagnostics.extend(ds);
        if !has_errors(&out.diagnostics) {
            merged.manifest.migration = plan.clone();
            out.merged = Some(merged);
            out.plan = plan;
            out.migrations = bodies;
        }
    }
    out.diagnostics.sort_by(|a, b| (&a.span.file, a.span.start).cmp(&(&b.span.file, b.span.start)));
    out
}

fn has_errors(diagnostics: &[Diagnostic]) -> bool { diagnostics.iter().any(|d| d.severity == Severity::Error) }

fn located<T>(item: &PatchItem, kind: T) -> Node<T> {
    Node { kind, span: item.span.clone(), focus: item.focus.clone(), parts: item.parts.clone(),
        cap_locations: item.cap_locations.clone(), trivia: item.trivia.clone() }
}

fn name(kind: &ItemKind) -> Option<String> {
    Some(match kind {
        ItemKind::Struct(s) => s.name.clone(), ItemKind::Enum(e) => e.name.clone(),
        ItemKind::Function(f) => qname(&f.signature.name), ItemKind::Extern(e) => qname(&e.signature.name),
        ItemKind::Cell { .. } | ItemKind::Main(_) | ItemKind::Import(_) => return None,
    })
}

fn merge(items: &mut Vec<al_syntax::Item>, edits: &[PatchItem], diagnostics: &mut Vec<Diagnostic>) {
    let members = items.iter_mut().find_map(|i| match &mut i.kind {
        ItemKind::Cell { members, .. } => Some(members), _ => None,
    }).expect("a finalized live program has a cell");
    merge_members(members, edits, diagnostics);
    let mut index: HashMap<_, _> = items.iter().enumerate().filter_map(|(i, item)| Some((name(&item.kind)?, i))).collect();
    let mut removed = BTreeSet::new();
    for edit in edits {
        use PatchItemKind as P;
        let kind = match &edit.kind {
            P::Struct(s) => ItemKind::Struct(s.clone()), P::Enum(e) => ItemKind::Enum(e.clone()),
            P::Function(f) => ItemKind::Function(f.clone()), P::Extern(e) => ItemKind::Extern(e.clone()),
            P::Member(_) | P::Migrate { .. } | P::Remove(Removal::Invariants) => continue,
            P::Remove(r) => {
                let key = match r {
                    Removal::Function(q) => qname(q), Removal::Struct(s) | Removal::Enum(s) | Removal::Extern(s) => s.clone(),
                    Removal::Invariants => unreachable!(),
                };
                if let Some(&i) = index.get(&key) && matches!((r, &items[i].kind),
                    (Removal::Function(_), ItemKind::Function(_)) | (Removal::Struct(_), ItemKind::Struct(_)) |
                    (Removal::Enum(_), ItemKind::Enum(_)) | (Removal::Extern(_), ItemKind::Extern(_))) {
                    index.remove(&key);
                    removed.insert(i);
                } else {
                    diagnostics.push(error("E_PATCH_REMOVE_UNKNOWN", &edit.span, format!("No matching definition of {key} to remove"),
                        json!({"name":key})));
                }
                continue;
            }
        };
        let key = name(&kind).expect("patch definition");
        let item = located(edit, kind);
        match index.entry(key) {
            std::collections::hash_map::Entry::Occupied(e) => items[*e.get()] = item,
            std::collections::hash_map::Entry::Vacant(e) => { e.insert(items.len()); items.push(item); }
        }
    }
    if !removed.is_empty() {
        let mut i = 0;
        items.retain(|_| { i += 1; !removed.contains(&(i - 1)) });
    }
}

fn merge_members(members: &mut Vec<al_syntax::CellMember>, edits: &[PatchItem], diagnostics: &mut Vec<Diagnostic>) {
    use CellMemberKind as C;
    let mut next_invariant = 0;
    let mut clear = false;
    for edit in edits {
        let conflict = || error("E_PATCH_INVARIANT_LIST", &edit.span,
            "A single clear cannot accompany another clear or an invariant", json!({}));
        let member = match &edit.kind {
            PatchItemKind::Remove(Removal::Invariants) => {
                if clear || next_invariant != 0 { diagnostics.push(conflict()); }
                clear = true;
                continue;
            }
            PatchItemKind::Member(m) => m,
            _ => continue,
        };
        let slot = match member {
            C::Invariant(_) => {
                if clear { diagnostics.push(conflict()); continue; }
                let slot = members.iter().enumerate().skip(next_invariant).find(|(_, m)| matches!(m.kind, C::Invariant(_)))
                    .map(|(i, _)| i);
                next_invariant = slot.unwrap_or(members.len()) + 1;
                slot
            }
            C::State(_) => members.iter().position(|m| matches!(m.kind, C::State(_))),
            C::Caps(_) => members.iter().rposition(|m| matches!(m.kind, C::Caps(_))),
        };
        let node = located(edit, member.clone());
        if let Some(slot) = slot { members[slot] = node; } else { members.push(node); }
    }
    if clear || next_invariant != 0 {
        members.extract_if(next_invariant.., |m| matches!(m.kind, C::Invariant(_))).for_each(drop);
    }
}
