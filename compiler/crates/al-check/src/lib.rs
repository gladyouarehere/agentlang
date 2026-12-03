mod caps;
mod platform;
mod structure;

use al_ir::ProgramIr;
use al_syntax::{Diagnostic, FileKind, ItemKind, Span, diag::{DiagCodeInfo, Severity}};
pub use platform::Platform;
pub use structure::check_structure;

/// Check the platform/effect contracts of a complete program, not its value types or borrows.
pub fn check_capabilities(ir: &ProgramIr, platform: &Platform) -> Vec<Diagnostic> {
    let FileKind::Program(items) = &ir.ast.kind else {
        return vec![error("E_FILE_KIND", &ir.ast.span, "Expected a complete program, not a patch", serde_json::json!({"expected":"program"}))];
    };
    let mut diagnostics = Vec::new();
    for item in items {
        if let ItemKind::Extern(ext) = &item.kind {
            platform.check_extern(ext, item.diagnostic_span(), &mut diagnostics);
        }
    }
    caps::check(items, platform, &mut diagnostics);
    diagnostics.sort_by_key(|d| d.span.start);
    diagnostics
}

fn error(code: &'static str, span: &Span, message: impl Into<String>, details: serde_json::Value) -> Diagnostic {
    Diagnostic { code, severity: Severity::Error, span: span.clone(), message: message.into(), details, fixes: Vec::new() }
}

macro_rules! codes {
    ($(($code:ident, $title:literal, $explanation:literal, $example:literal, $fix:literal)),+ $(,)?) => {
        pub const DIAG_CODES: &[DiagCodeInfo] = &[$(DiagCodeInfo { code: stringify!($code), title: $title,
            explanation: $explanation, example: $example, fix_hint: $fix }),+];
    };
}
codes![
    (E_CELL_COUNT, "Wrong cell count", "A complete program must declare exactly one cell.", "fn answer() -> i64 { return 42; }", "Declare one cell and its required hooks."),
    (E_HOOK_SIG, "Invalid lifecycle hook contract", "The cell needs one root state and matching init and step functions; destroy is optional.", "fn c.step(in s: State, dt: f64) -> void {}", "Use the expected hook signature for the cell's state."),
    (E_MISSING_RETURN, "Missing return path", "A non-void function must return on every path; a loop may execute zero times.", "fn f(b: bool) -> i64 { if b { return 1; } }", "Return a value on the path that falls through."),
    (E_BREAK_OUTSIDE_LOOP, "Loop control outside a loop", "Break and continue require an enclosing while or for loop.", "fn f() -> void { continue; }", "Remove the statement or move it into a loop."),
    (E_EXTERN_UNKNOWN, "Unknown import", "The platform does not export this name.", "extern \"C\" fn now() -> u64;", "Use an import from the selected platform manifest."),
    (E_EXTERN_SIG_MISMATCH, "Import signature mismatch", "Calling convention, parameter modes, types and return type must match the platform.", "extern \"C\" fn al_log_i64(x: u64) caps [log] -> void;", "Use the expected platform signature."),
    (E_EXTERN_CAP_MISMATCH, "Import capability mismatch", "An extern cannot change the effects of its provider.", "extern \"C\" fn al_clock_now_ns() -> u64;", "Declare exactly the capability listed by the platform."),
    (E_CAP_UNKNOWN, "Unknown capability", "This capability is not in the selected platform manifest.", "cell c { caps: [clok]; }", "Use a capability provided by the platform."),
    (E_CAP_MISSING, "Missing caller capability", "Every effect of a called function must be declared by its caller.", "fn now() -> u64 { return al_clock_now_ns(); }", "Declare the required capability on the caller or remove the effect."),
    (E_CELL_CAP_EXCEEDED, "Cell capability ceiling exceeded", "A hook or entry cannot declare a capability outside the cell's requested set.", "cell c { caps: []; } fn c.init() caps [clock] -> S { ... }", "Remove the effect or explicitly request it for the cell."),
    (E_IMPURE_INVARIANT, "Impure invariant", "An invariant may call only pure functions.", "invariant: al_clock_now_ns() > 0;", "Test stored state without an effectful call."),
    (W_CAP_UNUSED, "Unused function capability", "No call in the function body requires this declared capability.", "fn idle() caps [log] -> void {}", "Remove the unused capability."),
];

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fetched_ir_reports_both_passes_in_canonical_source_order() {
        let src = "fn  idle( ) caps [clock] -> void {} extern \"C\" fn missing() -> void;";
        let ast = al_syntax::parse_program(src, "local.al").0.unwrap();
        let (ir, errors) = al_ir::lower(ast);
        assert!(errors.is_empty(), "{errors:?}");
        let fetched = al_ir::parse(&al_ir::emit(&ir).unwrap()).unwrap();
        let (canonical, _) = al_ir::render_source(&fetched);
        let diagnostics = check_capabilities(&fetched, Platform::base());
        let locations: Vec<_> = diagnostics.iter().map(|d| {
            (d.code, d.span.file.as_str(), &canonical[d.span.start..d.span.end])
        }).collect();
        assert_eq!(locations, [("W_CAP_UNUSED", "source.al", "clock"), ("E_EXTERN_UNKNOWN", "source.al", "missing")]);
    }
}
