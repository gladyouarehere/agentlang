//! Composition of an ordered multi-file program (DESIGN.md §10.1).
//!
//! Each member is parsed on its own, so a token or declaration cannot straddle
//! files and every location stays member-local. Composition then appends the
//! members' items into one ordinary [`Program`]: no new syntax kind, source
//! marker or file name reaches the tree that is formatted, lowered or hashed.

use std::mem::take;

use crate::ast::{Comment, FileKind, Node, Patch, Program};
use crate::diag::{Diagnostic, Span};
use crate::parser::parse_program;

/// Parse ordered project members, each given as its diagnostic label (the
/// manifest parent joined with the member spelling) and its raw source bytes,
/// and compose them with [`compose_program`].
///
/// Like [`parse_program`], an erroneous project yields diagnostics but no tree.
/// Every member is parsed, so the diagnostics of all members are reported, in
/// member order and each with that member's own label and offsets. An empty
/// member list yields neither a program nor a diagnostic: a project manifest
/// lists at least one source.
pub fn parse_project<I, F, B>(members: I) -> (Option<Program>, Vec<Diagnostic>)
where
    I: IntoIterator<Item = (F, B)>,
    F: AsRef<str>,
    B: AsRef<[u8]>,
{
    let mut fragments = Vec::new();
    let mut diagnostics = Vec::new();
    for (file, source) in members {
        match parse_program(source, file.as_ref()) {
            (Some(Node { kind: FileKind::Patch(patch), .. }), _) => diagnostics.push(patch_member(&patch)),
            (Some(fragment), _) => fragments.push(fragment),
            (None, errors) => diagnostics.extend(errors),
        }
    }
    let mut fragments = fragments.into_iter();
    match fragments.next() {
        Some(first) if diagnostics.is_empty() => match compose_program(first, fragments) {
            Ok(program) => (Some(program), diagnostics),
            Err(errors) => (None, errors),
        },
        _ => (None, diagnostics),
    }
}

/// Compose independently parsed fragments, in order, into one program.
///
/// Items keep their order and all of their source-only anchors (`span`,
/// `focus`, `parts`, capability edit locations), which still refer to the
/// member they were parsed from. A fragment's unattached end-of-file comments
/// are carried, across empty and comment-only members, before the next item's
/// own leading comments; whatever remains after the last item is the program
/// footer. Inline trailing comments stay on their node.
///
/// The composed program's own span is the last member's end of file, so a
/// whole-program diagnostic without a more precise location anchors at a real
/// position rather than at a range spanning several files.
///
/// A patch is not a program fragment: each one is rejected with `E_FILE_KIND`
/// at its `patch` keyword in its own member.
pub fn compose_program(first: Program, rest: impl IntoIterator<Item = Program>) -> Result<Program, Vec<Diagnostic>> {
    let mut items = Vec::new();
    let mut carried: Vec<Comment> = Vec::new();
    let mut errors = Vec::new();
    let mut eof = first.span.clone();
    for fragment in std::iter::once(first).chain(rest) {
        eof = fragment.span.clone();
        let Node { kind, trivia, .. } = fragment;
        match kind {
            FileKind::Program(fragment_items) => {
                for (index, mut item) in fragment_items.into_iter().enumerate() {
                    if index == 0 && !carried.is_empty() {
                        carried.append(&mut item.trivia.leading);
                        item.trivia.leading = take(&mut carried);
                    }
                    items.push(item);
                }
                carried.extend(trivia.leading);
                carried.extend(trivia.end);
            }
            FileKind::Patch(patch) => errors.push(patch_member(&patch)),
        }
    }
    if !errors.is_empty() {
        return Err(errors);
    }
    let mut program = Node::new(FileKind::Program(items), eof.at_end());
    program.trivia.end = carried;
    Ok(program)
}

/// `E_FILE_KIND` at the `patch` keyword that begins a member's declaration.
fn patch_member(patch: &Patch) -> Diagnostic {
    let span = &patch.span;
    let keyword = Span { end: span.start + 5, end_line: span.line, end_col: span.col + 5, ..span.clone() };
    let mut diag = Diagnostic::error("E_FILE_KIND", keyword, "Expected a complete program, not a patch");
    diag.details = serde_json::json!({"expected": "program"});
    diag
}
