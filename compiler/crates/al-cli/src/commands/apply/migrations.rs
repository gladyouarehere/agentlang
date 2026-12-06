use std::{collections::BTreeMap, fmt::Write, fs::{File, Metadata}, io::Read, path::PathBuf};

use al_ir::{ProgramIr, TypeLayout};
use al_syntax::{Diagnostic, FileKind, PatchDecl, PatchItem, PatchItemKind, Span, diag::Fix, parse_program};
use serde_json::{Value, json};

use crate::output::{EXIT_DIAGNOSTICS, Failure};

pub(super) fn load(path: &str, cell: &str, ir_hash: &str, inputs: Option<&mut Vec<(PathBuf, Metadata)>>)
    -> Result<Vec<PatchItem>, Failure>
{
    let io = |e| Failure::io(path, "read", &e);
    let mut file = File::open(path).map_err(io)?;
    if let Some(inputs) = inputs {
        inputs.push((path.into(), file.metadata().map_err(io)?));
    }
    let mut source = Vec::new();
    file.read_to_end(&mut source).map_err(io)?;
    parse(&source, path, cell, ir_hash)
}

fn parse(source: &[u8], path: &str, cell: &str, ir_hash: &str) -> Result<Vec<PatchItem>, Failure> {
    let invalid = |message: &str| Failure::new(EXIT_DIAGNOSTICS, "E_APPLY_MIGRATE_FILE",
        format!("--migrate {path}: {message}"), json!({"path": path}));
    let (ast, diagnostics) = parse_program(source, path);
    let ast = ast.ok_or_else(|| {
        let message = diagnostics.first().map_or("expected one patch declaration", |d| d.message.as_str());
        invalid(message).with_detail("diagnostics", json!(diagnostics))
    })?;
    let FileKind::Patch(patch) = ast.kind else {
        return Err(invalid("expected one patch declaration containing only migrate blocks"));
    };
    if patch.kind.name != cell {
        return Err(invalid("patch names a different cell")
            .with_detail("expected", json!(cell)).with_detail("actual", json!(patch.kind.name)));
    }
    if !ir_hash.starts_with(&patch.kind.base) {
        return Err(invalid("patch base does not match the base program's IR hash")
            .with_detail("expected", json!(ir_hash)).with_detail("actual", json!(patch.kind.base)));
    }
    if let Some(item) = patch.kind.items.iter().find(|item| !matches!(item.kind, PatchItemKind::Migrate { .. })) {
        return Err(invalid("patch may contain only migrate blocks").with_detail("span", json!(item.span)));
    }
    Ok(patch.kind.items)
}

pub(super) fn add_fixes(diagnostics: &mut [Diagnostic], live: &ProgramIr, edited: &ProgramIr, anchor: &PatchDecl) {
    for diagnostic in diagnostics.iter_mut().filter(|d| matches!(d.code, "E_PATCH_MISSING_MIGRATE" | "E_MIGRATE_UNDERIVABLE")) {
        let mut pairs = Pairs::new();
        collect(&diagnostic.details, live, edited, &mut pairs);
        let mut blocks = String::new();
        for (&(from, to), &details) in &pairs {
            write_block(&mut blocks, &live.types[from], &edited.types[to], details, live, edited, &pairs);
        }
        if blocks.is_empty() { continue; }
        diagnostic.fixes.push(Fix {
            span: Span { file: "<migration.al>".into(), start: 0, end: 0, line: 1, col: 1, end_line: 1, end_col: 1 },
            replacement: format!("patch {} base #{} {{\n{blocks}}}\n", anchor.name, anchor.base),
            description: "Complete this migration skeleton and pass it with --migrate".into(),
        });
    }
}

type Pair<'a> = (&'a str, &'a str);
type Pairs<'a> = BTreeMap<Pair<'a>, Option<&'a Value>>;

fn collect<'a>(details: &'a Value, live: &'a ProgramIr, edited: &'a ProgramIr, pairs: &mut Pairs<'a>) {
    if let Some((from, to)) = details["from_type"].as_str().zip(details["to_type"].as_str())
        && details["reason"] != "cycle"
        && let Some((a, b)) = live.types.get(from).zip(edited.types.get(to))
    {
        if named(a) && named(b) {
            pairs.insert((from, to), Some(details));
        } else if a.kind == "handle" && b.kind == "handle"
            && let Some((a, b)) = a.elem.as_deref().zip(b.elem.as_deref())
            && live.types.get(a).is_some_and(named) && edited.types.get(b).is_some_and(named)
        {
            // Retargeting a handle requires a declared conversion of its element types.
            pairs.entry((a, b)).or_insert(None);
        }
    }
    for cause in details["causes"].as_array().into_iter().flatten()
        .chain(details["failures"].as_object().into_iter().flat_map(|failures| failures.values()))
    {
        collect(cause, live, edited, pairs);
    }
}

fn named(ty: &TypeLayout) -> bool { matches!(ty.kind.as_str(), "struct" | "enum") }

fn covered<'a>(mut pair: Pair<'a>, live: &'a ProgramIr, edited: &'a ProgramIr, pairs: &Pairs<'a>) -> bool {
    loop {
        if pairs.contains_key(&pair) { return true; }
        let (a, b) = (&live.types[pair.0], &edited.types[pair.1]);
        match (a.kind.as_str(), b.kind.as_str()) {
            ("array", "array") if a.count == b.count => {}
            ("option", "option") | ("arena", "arena") | ("handle", "handle") | ("seq", "seq") => {}
            _ => return false,
        }
        pair = (a.elem.as_deref().unwrap(), b.elem.as_deref().unwrap());
    }
}

fn write_block<'a>(out: &mut String, from: &'a TypeLayout, to: &'a TypeLayout, details: Option<&Value>,
    live: &'a ProgramIr, edited: &'a ProgramIr, pairs: &Pairs<'a>,
) {
    let (old, new) = (&from.name, &to.name);
    let hash = &from.type_hash;
    if to.kind == "enum" {
        writeln!(out, "    migrate {old}#{hash} -> {new} (old) {{").unwrap();
        if let Some(variants) = details.and_then(|d| d["missing_variants"].as_array()) {
            for variant in variants.iter().filter_map(Value::as_str) {
                writeln!(out, "        // Map old variant {variant} to a {new} value.").unwrap();
            }
        }
        writeln!(out, "        // Return a {new} value for every input.\n    }}").unwrap();
        return;
    }

    let same_shape = old == new && from.fields.len() == to.fields.len()
        && to.fields.iter().all(|field| from.fields.iter().any(|f| f.name == field.name));
    let (mut retained, mut missing): (Vec<_>, Vec<_>) = to.fields.iter().partition(|field| {
        let Some(prev) = from.fields.iter().find(|f| f.name == field.name) else { return false; };
        let failed = details.and_then(|d| d["retyped_fields"].as_array())
            .is_some_and(|fields| fields.iter().any(|f| f["field"].as_str() == Some(field.name.as_str())));
        (!failed && ((same_shape && details.is_some())
            || live.types[&prev.ty].type_hash == edited.types[&field.ty].type_hash))
            || covered((&prev.ty, &field.ty), live, edited, pairs)
    });
    if missing.is_empty() {
        if same_shape && details.is_some() { return; }
        // A drop or rename can otherwise yield an already-applicable scaffold.
        missing.push(retained.pop().expect("structs have at least one field"));
    }
    writeln!(out, "    migrate {old}#{hash} -> {new} (old) {{").unwrap();
    for field in missing {
        writeln!(out, "        // Set {}: {}.", field.name, field.ty).unwrap();
    }
    // An active spread tries every omitted field instead of reporting E_MISSING_FIELD.
    if from.kind == "struct" {
        out.push_str("        // Once the missing fields are set, ..old can supply the retained fields.\n");
    }
    writeln!(out, "        return {new} {{").unwrap();
    for field in retained {
        let name = &field.name;
        writeln!(out, "            {name}: migrate(in old.{name}),").unwrap();
    }
    out.push_str("        };\n    }\n");
}

#[cfg(test)]
mod tests {
    use al_check::{Options, Platform, verify_patch};
    use al_syntax::{Patch, fmt_program};

    use super::*;

    #[test]
    fn migration_file_only_accepts_live_migrate_blocks() {
        let accepts = |source: &str| parse(source.as_bytes(), "m.al", "c", "abcdef0123456789");
        let items = accepts("patch c base #abcdef01 { migrate S#01234567 -> S (old) {} }").unwrap();
        assert_eq!(items[0].span.file.as_ref(), "m.al");
        for rejected in ["struct S { x: i64 }", "patch other base #abcdef01 {}",
            "patch c base #12345678 {}", "patch c base #abcdef01 { remove invariants; }",
            "patch c base #invalid {}"]
        {
            assert_eq!(accepts(rejected).unwrap_err().code, "E_APPLY_MIGRATE_FILE", "{rejected}");
        }
    }

    #[test]
    fn scaffold_round_trips_and_rejects_an_omitted_nested_field() {
        fn checked(source: &str) -> ProgramIr {
            crate::pipeline::check(&mut crate::output::Ctx::new(false, None),
                parse_program(source, "program.al").0.unwrap()).unwrap()
        }
        fn patch(source: &str) -> Patch {
            let FileKind::Patch(patch) = parse_program(source, "patch.al").0.unwrap().kind else { unreachable!() };
            patch
        }
        let program = "struct Inner { keep: i64, value: i64 }
            struct State { a: Option<Inner>, b: Option<Inner> }
            cell c { state: State; }
            fn c.init() -> State { return State { a: None, b: None }; }
            fn c.step(inout s: State, dt: f64) -> void {}";
        let live = checked(program);
        let edited = checked(&program.replace("value: i64", "value: u64"));
        let base = al_ir::finalize(&live, None).unwrap();
        let source = format!("patch c base #{} {{ struct Inner {{ keep: i64, value: u64 }} }}", base.ir_hash);
        let verify = |patch: &Patch| verify_patch(&live, &[], &[], patch, Platform::base(), &Options::default());
        let mut derived = patch(&source);
        let mut diagnostics = verify(&derived).diagnostics;
        add_fixes(&mut diagnostics, &live, &edited, &derived.kind);
        let d = diagnostics.iter().find(|d| d.code == "E_MIGRATE_UNDERIVABLE").unwrap();
        let scaffold = &d.fixes[0].replacement;
        let ast = parse_program(scaffold, "m.al").0.unwrap();
        let canonical = fmt_program(&ast);
        let blocks = parse(canonical.as_bytes(), "m.al", "c", &base.ir_hash).unwrap();
        let [block] = blocks.as_slice() else { panic!("expected one nested block for both fields") };
        let PatchItemKind::Migrate { old, new, .. } = &block.kind else { unreachable!() };
        assert_eq!((old.name.as_str(), new.as_str()), ("Inner", "Inner"));
        assert_eq!(old.hash.as_deref(), Some(live.types["Inner"].type_hash.as_str()));
        derived.kind.items.extend(blocks);
        let incomplete = verify(&derived);
        assert!(incomplete.merged.is_none());
        assert!(incomplete.diagnostics.iter().any(|d| d.code == "E_MISSING_FIELD" && d.details["missing"] == json!(["value"])));

        let completed = scaffold.replace("return Inner {", "return Inner { value: cast<u64>(old.value),");
        let mut derived = patch(&source);
        derived.kind.items.extend(parse(completed.as_bytes(), "m.al", "c", &base.ir_hash).unwrap());
        assert!(verify(&derived).merged.is_some());
    }
}
