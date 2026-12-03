use std::{fs, path::Path};

use al_check::{CheckedMigrate, MigrationPlan, Options, PatchOutcome, Platform, check_program, verify_patch};
use al_ir::{FinalIr, MigrationKind, ProgramIr, emit, finalize, lower, parse, visit_block_exprs};
use al_syntax::{Diagnostic, FileKind, PatchItemKind, Span, diag::Severity, parse_program};
use serde::Deserialize;
use serde_json::json;

struct Live {
    ir: ProgramIr,
    base: FinalIr,
}

impl Live {
    fn new(source: &str, file: &str) -> Self {
        let (ast, diagnostics) = parse_program(source, file);
        assert!(diagnostics.is_empty(), "{file}: {diagnostics:?}");
        let (mut ir, diagnostics) = lower(ast.unwrap());
        assert!(diagnostics.is_empty(), "{file}: {diagnostics:?}");
        let diagnostics = check_program(&mut ir, Platform::base(), &Options::default());
        assert!(errors(&diagnostics).is_empty(), "{file}: {diagnostics:?}");
        let base = finalize(&ir, None).unwrap();
        let ir = parse(&base.ir_json).unwrap();
        Self { ir, base }
    }

    fn template(&self, source: &str) -> String {
        let mut source = source.replace("{{ir_hash}}", &self.base.ir_hash);
        while let Some((_, rest)) = source.split_once("{{type_hash:") {
            let (name, _) = rest.split_once("}}").expect("unclosed type hash template");
            source = source.replace(&format!("{{{{type_hash:{name}}}}}"), &self.ir.types[name].type_hash);
        }
        source
    }

    fn verify(&self, source: &str, file: &str, extra: &[String]) -> PatchOutcome {
        self.verify_with_grants(source, file, &self.base.manifest.caps, extra, &Options::default())
    }

    fn verify_with_grants(&self, source: &str, file: &str, granted: &[String], extra: &[String], options: &Options) -> PatchOutcome {
        let (patch, diagnostics) = parse_program(source, file);
        assert!(diagnostics.is_empty(), "{file}: {diagnostics:?}");
        let FileKind::Patch(patch) = patch.unwrap().kind else { panic!("{file}: expected a patch") };
        let outcome = verify_patch(&self.ir, granted, extra, &patch, Platform::base(), options);
        assert_eq!(emit(&self.ir).unwrap(), self.base.ir_json, "{file}: live IR changed");
        outcome
    }
}

struct Case {
    live: Live,
    source: String,
    file: String,
}

impl Case {
    fn load(name: &str) -> Self {
        Self::from_dir(&corpus_dir().join(name))
    }

    fn from_dir(dir: &Path) -> Self {
        let base = dir.join("base.al");
        let live = Live::new(&fs::read_to_string(&base).unwrap(), base.to_str().unwrap());
        let patch = dir.join("patch.al");
        let source = live.template(&fs::read_to_string(&patch).unwrap());
        Self { live, source, file: patch.into_os_string().into_string().unwrap() }
    }

    fn verify(&self) -> PatchOutcome {
        self.live.verify(&self.source, &self.file, &[])
    }
}

fn corpus_dir() -> std::path::PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR")).join("../../../tests/conformance/patch")
}

fn errors(diagnostics: &[Diagnostic]) -> Vec<&str> {
    diagnostics.iter().filter(|d| d.severity == Severity::Error).map(|d| d.code).collect()
}

fn merged(outcome: &PatchOutcome) -> &FinalIr {
    assert!(errors(&outcome.diagnostics).is_empty(), "{:?}", outcome.diagnostics);
    let merged = outcome.merged.as_ref().expect("verification did not produce merged IR");
    assert_eq!(merged.manifest.migration, outcome.plan);
    merged
}

fn rejected<'a>(outcome: &'a PatchOutcome, code: &str) -> &'a Diagnostic {
    assert_eq!(errors(&outcome.diagnostics), [code], "{:?}", outcome.diagnostics);
    assert!(outcome.merged.is_none() && outcome.plan.is_none() && outcome.migrations.is_empty());
    outcome.diagnostics.iter().find(|d| d.code == code).unwrap()
}

#[derive(Deserialize)]
struct Oracle {
    verify: Verify,
    #[serde(default)]
    request: Request,
}

#[derive(Deserialize)]
#[serde(untagged)]
enum Verify { Ok(String), Errors(Vec<String>) }

#[derive(Default, Deserialize)]
struct Request {
    #[serde(default)]
    grant: Vec<String>,
}

#[test]
fn patch_corpus_verification() {
    let mut dirs: Vec<_> = fs::read_dir(corpus_dir()).unwrap().map(|dir| dir.unwrap().path()).filter(|path| path.is_dir()).collect();
    dirs.sort();
    assert!(!dirs.is_empty(), "empty patch corpus");
    for dir in dirs {
        let case = Case::from_dir(&dir);
        let oracle: Oracle = serde_json::from_slice(&fs::read(dir.join("expect.json")).unwrap()).unwrap();
        let outcome = case.live.verify(&case.source, &case.file, &oracle.request.grant);
        match oracle.verify {
            Verify::Ok(ok) => {
                assert_eq!(ok, "ok", "{}", dir.display());
                assert!(errors(&outcome.diagnostics).is_empty(), "{}: {:?}", dir.display(), outcome.diagnostics);
                assert_eq!(merged(&outcome).manifest.base_ir_hash.as_deref(), Some(case.live.base.ir_hash.as_str()));
            }
            Verify::Errors(expected) => {
                assert_eq!(errors(&outcome.diagnostics), expected, "{}: {:?}", dir.display(), outcome.diagnostics);
                assert!(outcome.merged.is_none() && outcome.plan.is_none() && outcome.migrations.is_empty(), "{}", dir.display());
            }
        }
    }
}

fn apply_hash_fix(case: &Case, diagnostic: &Diagnostic, found: &str, expected: &str) -> String {
    let [fix] = diagnostic.fixes.as_slice() else { panic!("expected one hash fix: {diagnostic:?}") };
    assert_eq!(fix.span.file, case.file);
    assert_eq!(slice(&case.source, &fix.span), format!("#{found}"));
    assert_eq!(fix.replacement, format!("#{expected}"));
    let mut fixed = case.source.clone();
    fixed.replace_range(fix.span.start..fix.span.end, &fix.replacement);
    fixed
}

fn slice<'a>(source: &'a str, span: &Span) -> &'a str {
    &source[span.start..span.end]
}

#[test]
fn anchors_are_checked_and_hash_fixes_replace_only_the_bad_token() {
    let case = Case::load("wrong_cell");
    assert_eq!(rejected(&case.verify(), "E_PATCH_CELL_MISMATCH").details, json!({"expected":"counter", "actual":"another"}));

    let case = Case::load("stale_base");
    let outcome = case.verify();
    let diagnostic = rejected(&outcome, "E_PATCH_STALE_BASE");
    let (found, expected) = ("0000000000000000", case.live.base.ir_hash.as_str());
    assert_eq!(diagnostic.details["expected"], expected);
    assert_eq!(diagnostic.details["actual"], found);
    assert!(diagnostic.fixes[0].description.to_ascii_lowercase().contains("re-read"));
    let fixed = apply_hash_fix(&case, diagnostic, found, expected);
    let fixed = case.live.verify(&fixed, &case.file, &[]);
    assert_ne!(merged(&fixed).ir_hash, case.live.base.ir_hash);

    let case = Case::load("wrong_same_schema_migrate_hash");
    let outcome = case.verify();
    let diagnostic = rejected(&outcome, "E_PATCH_HASH_MISMATCH");
    let (found, expected) = (&case.live.ir.types["Detached"].type_hash, &case.live.ir.types["CounterState"].type_hash);
    assert_eq!(diagnostic.details, json!({"type":"CounterState", "expected":expected, "actual":found}));
    let fixed = apply_hash_fix(&case, diagnostic, found, expected);
    let fixed = case.live.verify(&fixed, &case.file, &[]);
    assert_eq!(merged(&fixed).ir_hash, case.live.base.ir_hash);
    assert_eq!(fixed.plan.unwrap().plan[0].kind, MigrationKind::User);
}

#[test]
fn hash_fixes_inside_a_migration_address_only_the_token() {
    let case = Case::load("enum_removed_variant");
    let hash = &case.live.ir.types["Mode"].type_hash;
    let mut patch = case.source.replace("match old {",
        "let before: Mode\n #deadbeef = Mode\n #deadbeef ::Idle;\n match old {")
        .replace(&format!("Mode#{hash}::Ready =>"), "Mode\n #deadbeef ::Ready =>");
    let outcome = case.live.verify(&patch, &case.file, &[]);
    let errors: Vec<_> = outcome.diagnostics.iter().filter(|d| d.severity == Severity::Error).collect();
    assert_eq!(errors.len(), 3, "{errors:?}");
    for diagnostic in errors.into_iter().rev() {
        assert_eq!(diagnostic.code, "E_PATCH_HASH_MISMATCH");
        let [fix] = diagnostic.fixes.as_slice() else { panic!("{diagnostic:?}") };
        assert_eq!(slice(&patch, &fix.span), "#deadbeef");
        assert_eq!(fix.replacement, format!("#{hash}"));
        patch.replace_range(fix.span.start..fix.span.end, &fix.replacement);
    }
    merged(&case.live.verify(&patch, &case.file, &[]));
}

#[test]
fn replacements_keep_position_and_append_in_patch_order() {
    let case = Case::load("remove_unused");
    let patch = case.live.template(r#"patch counter base #{{ir_hash}} {
        fn z() -> i64 { return 7; }
        remove fn increment;
        fn counter.step(inout s: CounterState, dt: f64) -> void { s.count += z(); }
        fn a() -> i64 { return 8; }
    }"#);
    let outcome = case.live.verify(&patch, &case.file, &[]);
    let new = merged(&outcome);
    assert!(!new.manifest.functions.contains_key("increment"));
    assert_ne!(new.fn_body_hashes["counter.step"], case.live.base.fn_body_hashes["counter.step"]);
    assert_eq!(new.fn_body_hashes["counter.init"], case.live.base.fn_body_hashes["counter.init"]);
    let source = &new.source;
    assert!(source.find("fn counter.init").unwrap() < source.find("fn counter.step").unwrap());
    assert!(source.find("fn counter.step").unwrap() < source.find("fn z").unwrap());
    assert!(source.find("fn z").unwrap() < source.find("fn a").unwrap());
    assert!(outcome.plan.is_none() && outcome.migrations.is_empty());

    let case = Case::load("remove_unknown");
    assert_eq!(rejected(&case.verify(), "E_PATCH_REMOVE_UNKNOWN").details["name"], "absent");
    let case = Case::load("no_op");
    rejected(&case.verify(), "E_PATCH_NOOP");
    let case = Case::load("code_only");
    let code = case.verify();
    assert_ne!(merged(&code).fn_body_hashes["counter.step"], case.live.base.fn_body_hashes["counter.step"]);
    assert!(code.plan.is_none() && code.migrations.is_empty());
}

#[test]
fn inherited_error_points_to_canonical_live_source_and_does_not_consume_base() {
    let case = Case::load("inherited_function_broken");
    let outcome = case.verify();
    let diagnostic = rejected(&outcome, "E_UNKNOWN_FIELD");
    let base = &case.live.base;
    assert_eq!(diagnostic.span.file, format!("<live:counter@{}>", &base.ir_hash[..8]));
    assert_eq!(diagnostic.details["inherited"], true);
    assert_eq!(diagnostic.details["field"], "count");
    assert_eq!(diagnostic.details["fields"], json!(["total"]));
    assert!(diagnostic.message.contains("inherited"));
    let prefix = "return s.";
    let start = base.source.find("return s.count").unwrap() + prefix.len();
    assert_eq!(diagnostic.span.start, start);
    assert_eq!(slice(&base.source, &diagnostic.span), "count");
    let before = &base.source[..start];
    assert_eq!(diagnostic.span.line, before.lines().count());
    assert_eq!(diagnostic.span.col, before.lines().last().unwrap().chars().count() + 1);
    assert_eq!(diagnostic.span.end_line, diagnostic.span.line);
    assert_eq!(diagnostic.span.end_col, diagnostic.span.col + "count".len());

    let fixed = format!("{}\n    remove fn is_positive;\n}}", case.source.trim_end().strip_suffix('}').unwrap());
    let outcome = case.live.verify(&fixed, &case.file, &[]);
    let new = merged(&outcome);
    assert_eq!(new.manifest.base_ir_hash.as_deref(), Some(base.ir_hash.as_str()));
    assert!(!new.manifest.functions.contains_key("is_positive"));
    assert!(outcome.plan.is_some());
}

#[test]
fn patch_invariants_are_inherited_replaced_or_cleared() {
    for (name, expected) in [
        ("invariant_inherited", &["state.count >= 0"][..]),
        ("invariant_replaced", &["state.count <= 4"][..]),
        ("invariant_cleared", &[][..]),
    ] {
        let case = Case::load(name);
        let outcome = case.verify();
        let found: Vec<_> = merged(&outcome).manifest.invariants.iter().map(|i| i.expr.as_str()).collect();
        assert_eq!(found, expected, "{name}");
    }
    for name in ["invariant_clear_repeated", "invariant_clear_then_replace", "invariant_replace_then_clear"] {
        let case = Case::load(name);
        let outcome = case.verify();
        let diagnostic = rejected(&outcome, "E_PATCH_INVARIANT_LIST");
        assert_eq!(diagnostic.span.file, case.file);
    }
}

#[test]
fn caps_report_only_missing_authority_and_use_both_grant_lists() {
    let case = Case::load("capability_escalation");
    let patch = case.source.replace("caps: [log];", "caps: [log, clock];");
    let verify = |granted: &[String], extra: &[String]| {
        case.live.verify_with_grants(&patch, &case.file, granted, extra, &Options::default())
    };
    let outcome = verify(&[], &[]);
    assert_eq!(rejected(&outcome, "E_PATCH_CAP_ESCALATION").details["missing"], json!(["clock", "log"]));
    let outcome = verify(&["clock".into()], &[]);
    assert_eq!(rejected(&outcome, "E_PATCH_CAP_ESCALATION").details["missing"], json!(["log"]));
    let outcome = verify(&["clock".into()], &["log".into()]);
    assert_eq!(merged(&outcome).manifest.caps, ["clock", "log"]);
}

#[test]
fn migration_and_hook_diagnostics_include_the_failing_contract() {
    let live = Live::new(include_str!("../../al-syntax/tests/fmt/counter.al"), "counter.al");
    let patch = live.template(r#"patch counter base #{{ir_hash}} {
        struct CounterState { count: u64, boost: i64 }
        remove invariants;
        fn counter.init() -> CounterState { return CounterState { count: 0, boost: 1 }; }
        fn counter.step(inout s: CounterState, dt: f64) -> void {}
    }"#);
    let outcome = live.verify(&patch, "shape.al", &[]);
    let details = &rejected(&outcome, "E_PATCH_MISSING_MIGRATE").details;
    assert_eq!(details["from_type"], "CounterState");
    assert_eq!(details["to_type"], "CounterState");
    assert_eq!(details["added_fields"], json!(["boost"]));
    assert_eq!(details["removed_fields"], json!(["step_size"]));
    assert_eq!(details["retyped_fields"], json!([{"field":"count", "from":"i64", "to":"u64"}]));

    let case = Case::load("underivable_field");
    let outcome = case.verify();
    let details = &rejected(&outcome, "E_MIGRATE_UNDERIVABLE").details;
    assert_eq!(details["fields"], json!(["boost"]));

    let case = Case::load("migrate_unknown_type");
    let outcome = case.verify();
    let details = &rejected(&outcome, "E_MIGRATE_UNKNOWN_TYPE").details;
    assert_eq!(*details, json!({"type":"Missing", "expected":null, "actual":case.live.base.manifest.state_type_hash}));

    let case = Case::load("migrate_impure");
    assert_eq!(rejected(&case.verify(), "E_IMPURE_MIGRATE").details, json!({"callee":"al_log_i64", "caps":["log"]}));
    let case = Case::load("migrate_unknown_old_field");
    let outcome = case.verify();
    let diagnostic = rejected(&outcome, "E_UNKNOWN_FIELD");
    assert_eq!(diagnostic.details, json!({"type":"CounterState", "field":"total", "fields":["count"]}));
    assert_eq!(diagnostic.span.file, case.file);
    assert_eq!(slice(&case.source, &diagnostic.span), "total");
    let case = Case::load("migrate_mutates_old");
    let outcome = case.verify();
    let details = &rejected(&outcome, "E_MUTATE_IN").details;
    assert_eq!(details["place"], "old.count");
    assert_eq!(details["binding"], "old");

    let case = Case::load("migrate_duplicate");
    assert_eq!(rejected(&case.verify(), "E_MIGRATE_DUPLICATE").details, json!({
        "from_type":"CounterState", "to_type":"CounterState",
    }));
    let case = Case::load("same_hash_root_repair");
    let patch = case.source.replace("return CounterState { count: old.count * 2 };", "assert old.count >= 0;");
    rejected(&case.live.verify(&patch, &case.file, &[]), "E_MISSING_RETURN");

    let case = Case::load("bad_hook_signature");
    assert_eq!(rejected(&case.verify(), "E_PATCH_BAD_HOOK_SIG").details, json!({
        "function":"counter.step", "expected":"fn counter.step(inout CounterState, f64) -> void",
        "found":"fn counter.step(in CounterState, f64) -> void",
    }));
}

#[test]
fn new_state_rechecks_invariants_and_all_lifecycle_signatures() {
    let case = Case::load("invariant_inherited");
    let patch = fs::read_to_string(corpus_dir().join("renamed_field/patch.al")).unwrap();
    let outcome = case.live.verify(&case.live.template(&patch), &case.file, &[]);
    let diagnostic = rejected(&outcome, "E_UNKNOWN_FIELD");
    assert_eq!(diagnostic.details["type"], "Tally");
    assert_eq!(diagnostic.details["field"], "count");
    assert_eq!(diagnostic.details["inherited"], true);
    assert_eq!(diagnostic.span.file, format!("<live:counter@{}>", &case.live.base.ir_hash[..8]));
    assert_eq!(slice(&case.live.base.source, &diagnostic.span), "count");

    for (item, hook, expected, found) in [
        ("remove fn counter.init;", "counter.init", "fn counter.init() -> CounterState", None),
        ("fn counter.destroy(in s: CounterState) -> void {}", "counter.destroy",
            "fn counter.destroy(inout CounterState) -> void", Some("fn counter.destroy(in CounterState) -> void")),
    ] {
        let patch = format!("patch counter base #{} {{ {item} }}", case.live.base.ir_hash);
        let outcome = case.live.verify(&patch, &case.file, &[]);
        let details = &rejected(&outcome, "E_PATCH_BAD_HOOK_SIG").details;
        assert_eq!(details["function"], hook);
        assert_eq!(details["expected"], expected);
        assert_eq!(details["found"], json!(found));
    }
}

fn step(plan: &MigrationPlan, from: &str, to: &str, kind: MigrationKind) -> usize {
    let matching: Vec<_> = plan.plan.iter().enumerate()
        .filter_map(|(i, s)| (s.from_type == from && s.to_type == to && s.kind == kind).then_some(i)).collect();
    let [index] = matching.as_slice() else { panic!("expected one {kind:?} step {from} -> {to}: {plan:?}") };
    *index
}

fn root(outcome: &PatchOutcome, live: &Live, kind: MigrationKind) -> usize {
    let new = merged(outcome);
    let plan = outcome.plan.as_ref().expect("missing migration plan");
    let index = plan.plan.len() - 1;
    let root = &plan.plan[index];
    assert_eq!(root.kind, kind);
    assert_eq!(root.from_type, live.base.manifest.state_type);
    assert_eq!(root.to_type, new.manifest.state_type);
    assert_eq!(plan.from_state_hash, live.base.manifest.state_type_hash);
    assert_eq!(plan.to_state_hash, new.manifest.state_type_hash);
    for s in &plan.plan {
        assert_eq!(s.from, live.ir.types[&s.from_type].type_hash);
        assert_eq!(new.manifest.types[&s.to].name, s.to_type);
    }
    assert_eq!(root.from, plan.from_state_hash);
    assert_eq!(root.to, plan.to_state_hash);
    index
}

fn slots<'a>(migration: &CheckedMigrate, source: &'a str) -> Vec<&'a str> {
    let PatchItemKind::Migrate { body, .. } = &migration.body.decl.kind else { panic!("expected a migrate body") };
    let mut slots = Vec::new();
    visit_block_exprs(body, |expr| slots.push(slice(source, &expr.span)));
    assert_eq!(slots.len(), migration.body.expression_types.len());
    slots
}

#[test]
fn worked_counter_example_records_lineage_and_typed_spread() {
    let live = Live::new(include_str!("../../al-syntax/tests/fmt/counter.al"), "counter.al");
    let source = include_str!("../../al-syntax/tests/fmt/patch_v2.al");
    let outcome = live.verify(source, "patch_v2.al", &[]);
    assert!(errors(&outcome.diagnostics).is_empty(),
        "counter base IR #{}, CounterState #{}: {:?}", live.base.ir_hash,
        live.base.manifest.state_type_hash, outcome.diagnostics);
    assert_eq!(merged(&outcome).manifest.base_ir_hash.as_deref(), Some(live.base.ir_hash.as_str()));
    let root = root(&outcome, &live, MigrationKind::User);
    let plan = outcome.plan.as_ref().unwrap();
    let identity = step(plan, "i64", "i64", MigrationKind::Identity);
    assert!(identity < root);
    let [migration] = outcome.migrations.as_slice() else { panic!("expected one checked user conversion") };
    assert_eq!(migration.plan_index, root);
    let slots = slots(migration, source);
    let literal = slots.iter().position(|&s| s == "CounterState { multiplier: 2, ..old }").unwrap();
    assert_eq!(migration.body.expression_types[literal], "CounterState");
    assert_eq!(migration.body.field_conversions[&literal], [
        ("count".to_owned(), identity), ("step_size".to_owned(), identity),
    ]);
}

#[test]
fn field_rename_records_explicit_conversion_and_old_vs_new_types() {
    let case = Case::load("renamed_field");
    let outcome = case.verify();
    let root = root(&outcome, &case.live, MigrationKind::User);
    let identity = step(outcome.plan.as_ref().unwrap(), "i64", "i64", MigrationKind::Identity);
    assert!(identity < root);
    let [migration] = outcome.migrations.as_slice() else { panic!("expected one checked user conversion") };
    assert_eq!(migration.plan_index, root);
    let slots = slots(migration, &case.source);
    let conversion = slots.iter().position(|&s| s == "migrate(in old.count)").unwrap();
    let old = slots.iter().position(|&s| s == "old").unwrap();
    assert_eq!(migration.body.conversions.len(), 1);
    assert_eq!(migration.body.conversions[&conversion], identity);
    assert_eq!(migration.body.expression_types[conversion], "i64");
    assert_eq!(migration.body.expression_types[old], format!("CounterState#{}", case.live.base.manifest.state_type_hash));
    assert_eq!(merged(&outcome).manifest.state_type, "Tally");
}

#[test]
fn enum_derivation_maps_variant_names_through_arrays_and_options() {
    let case = Case::load("enum_added_variant");
    let outcome = case.verify();
    let derived_root = root(&outcome, &case.live, MigrationKind::DerivedStruct);
    let plan = outcome.plan.as_ref().unwrap();
    let enumeration = step(plan, "Mode", "Mode", MigrationKind::DerivedEnum);
    let option = step(plan, "Option<Mode>", "Option<Mode>", MigrationKind::Option);
    let array = step(plan, "[Option<Mode>; 3]", "[Option<Mode>; 3]", MigrationKind::Array);
    assert!(enumeration < option && option < array && array < derived_root);
    assert!(outcome.migrations.is_empty());

    let case = Case::load("enum_removed_variant");
    let without_user = format!("{}\n}}", case.source.split_once("    migrate Mode#").unwrap().0);
    let outcome = case.live.verify(&without_user, &case.file, &[]);
    let details = &rejected(&outcome, "E_MIGRATE_UNDERIVABLE").details;
    assert_eq!(details["missing_variants"], json!(["Retired"]));
    let outcome = case.verify();
    let root = root(&outcome, &case.live, MigrationKind::DerivedStruct);
    let user = step(outcome.plan.as_ref().unwrap(), "Mode", "Mode", MigrationKind::User);
    assert!(user < root);
    let [migration] = outcome.migrations.as_slice() else { panic!("expected one checked user conversion") };
    assert_eq!(migration.plan_index, user);
    let hash = &case.live.ir.types["Mode"].type_hash;
    assert_eq!(migration.body.old_types["Mode"], *hash);
    let slots = slots(migration, &case.source);
    let old = slots.iter().position(|&s| s == "old").unwrap();
    let new = slots.iter().position(|&s| s == "Mode::Ready").unwrap();
    assert_eq!(migration.body.expression_types[old], format!("Mode#{hash}"));
    assert_eq!(migration.body.expression_types[new], "Mode");
}

#[test]
fn arena_elements_are_migrated_even_when_the_root_hash_is_unchanged() {
    for (name, target, same_hash) in [
        ("arena_preserves_handles", "Particle", false),
        ("arena_retargets_handles", "Grain", false),
        ("same_hash_arena_repair", "Particle", true),
    ] {
        let case = Case::load(name);
        let outcome = if name == "arena_preserves_handles" {
            let patch = case.live.template(r#"patch counter base #{{ir_hash}} {
                struct Particle { mass: i64, drag: f64, energy: f64 }

                fn counter.init() -> ArenaState {
                    let mut parts: Arena<Particle> = arena_new();
                    let h = arena_alloc(inout parts, Particle { mass: 5, drag: 0.1, energy: 0.0 });
                    return ArenaState { parts: move parts, first: h, other: None, stale: h, total: 0, reused: [None; 2] };
                }

                migrate Particle#{{type_hash:Particle}} -> Particle (old) {
                    return Particle { drag: 0.1, energy: 0.0, ..old };
                }
            }"#);
            case.live.verify(&patch, &case.file, &[])
        } else {
            case.verify()
        };
        let root = root(&outcome, &case.live, MigrationKind::DerivedStruct);
        let plan = outcome.plan.as_ref().unwrap();
        let user = step(plan, "Particle", target, MigrationKind::User);
        let arena = step(plan, "Arena<Particle>", &format!("Arena<{target}>"), MigrationKind::Arena);
        assert!(user < arena && arena < root, "{name}: {plan:?}");
        assert_eq!(plan.from_state_hash == plan.to_state_hash, same_hash, "{name}");
        assert_eq!(outcome.migrations.iter().map(|m| m.plan_index).collect::<Vec<_>>(), [user]);
        if target != "Particle" {
            let handle = step(plan, "Handle<Particle>", "Handle<Grain>", MigrationKind::Handle);
            assert!(user < handle && handle < root);
        }
        if same_hash {
            assert_eq!(merged(&outcome).ir_hash, case.live.base.ir_hash);
        }
    }

    let case = Case::load("same_hash_root_repair");
    let outcome = case.verify();
    assert_eq!(root(&outcome, &case.live, MigrationKind::User), 0);
    assert_eq!(merged(&outcome).ir_hash, case.live.base.ir_hash);
}

#[test]
fn unused_migration_warns_only_when_warnings_are_enabled() {
    let case = Case::load("unused_migrate");
    let outcome = case.verify();
    assert_eq!(root(&outcome, &case.live, MigrationKind::Identity), 0);
    assert!(outcome.migrations.is_empty());
    let mut unused = outcome.diagnostics.iter().filter(|d| d.code == "W_MIGRATE_UNUSED");
    let warning = unused.next().expect("unreachable migration must warn");
    assert!(unused.next().is_none());
    assert_eq!((warning.code, warning.severity), ("W_MIGRATE_UNUSED", Severity::Warning));
    assert_eq!(warning.details["from_type"], "Detached");
    assert_eq!(warning.details["to_type"], "Detached");
    let quiet = case.live.verify_with_grants(&case.source, &case.file, &[], &[], &Options { warnings:false });
    assert!(quiet.diagnostics.is_empty(), "{:?}", quiet.diagnostics);
    assert_eq!(merged(&quiet).ir_json, merged(&outcome).ir_json);
}

#[test]
fn copying_an_old_value_requires_the_same_type_identity_not_just_the_same_size() {
    let live = Live::new(include_str!("../../al-syntax/tests/fmt/counter.al"), "counter.al");
    let patch = live.template(r#"patch counter base #{{ir_hash}} {
        struct CounterState { count: i64, step_size: u64 }
        fn counter.step(inout s: CounterState, dt: f64) -> void {}
        migrate CounterState#{{type_hash:CounterState}} -> CounterState (old) { return old; }
    }"#);
    let outcome = live.verify(&patch, "copy.al", &[]);
    let diagnostic = rejected(&outcome, "E_TYPE_MISMATCH");
    assert_eq!(slice(&patch, &diagnostic.span), "old");
    assert_eq!(diagnostic.details["expected"], "CounterState");
    assert_eq!(diagnostic.details["found"], format!("CounterState#{}", live.base.manifest.state_type_hash));
}
