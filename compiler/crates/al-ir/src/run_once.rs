//! Run-once programs: the main block of top-level statements (DESIGN.md §10.6.1).

use al_syntax::{Block, ExprKind, FileKind, Item, ItemKind, Program};

use crate::{qname, walk};

/// The frame, drop-plan and diagnostic name of the main block; never a function name.
pub const MAIN_BLOCK: &str = "@main";
/// The name of the implicit cell of a run-once program.
pub const RUN_ONCE_CELL: &str = "main";
/// The placeholder state type of a run-once program.
pub const RUN_ONCE_STATE: &str = "bool";
/// The built-in that writes one line to standard output, and the platform import it lowers to.
pub const PRINTLN: &str = "println";
pub const STDOUT_CAP: &str = "stdout";
pub const STDOUT_IMPORT: &str = "al_stdout_line";
pub const STDOUT_IMPORT_SIG: &str = "fn al_stdout_line(in str) caps [stdout] -> void";

/// The main block of a program, if it has one (the first, when a split program has several).
pub fn main_block(items: &[Item]) -> Option<&Block> {
    items.iter().find_map(|item| match &item.kind { ItemKind::Main(block) => Some(block), _ => None })
}

/// Whether `callee` names the `println` built-in.
pub fn is_println(callee: &al_syntax::QName) -> bool {
    callee.member.is_none() && callee.name == PRINTLN
}

/// The requested capabilities of a main block: the union of the capabilities of the effectful
/// calls written directly in it, sorted and without duplicates.
pub fn main_caps(items: &[Item], block: &Block) -> Vec<String> {
    let mut caps = Vec::new();
    walk::visit_block_exprs(block, |expr| {
        let ExprKind::Call(callee, _) = &expr.kind else { return };
        if is_println(callee) {
            caps.push(STDOUT_CAP.to_string());
            return;
        }
        let name = qname(callee);
        for item in items {
            let sig = match &item.kind {
                ItemKind::Function(f) => &f.signature,
                ItemKind::Extern(e) => &e.signature,
                _ => continue,
            };
            if qname(&sig.name) == name {
                caps.extend(sig.caps.iter().flatten().cloned());
                break;
            }
        }
    });
    caps.sort_unstable();
    caps.dedup();
    caps
}

/// Whether any expression of the program calls `println`.
pub fn uses_println(ast: &Program) -> bool {
    let mut used = false;
    walk::expressions(ast, |expr| {
        if let ExprKind::Call(callee, _) = &expr.kind && is_println(callee) { used = true; }
    });
    used
}

/// Whether a complete program is a run-once program.
pub fn is_run_once(ast: &Program) -> bool {
    matches!(&ast.kind, FileKind::Program(items) if main_block(items).is_some())
}
