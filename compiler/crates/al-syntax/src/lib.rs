pub mod ast;
pub mod diag;

mod formatter;
mod lexer;
mod parser;
mod project;

pub use ast::*;
pub use diag::{DIAG_CODES, Diagnostic, Span};
pub use formatter::{SpanKind, SpanMap, SpanMapping, fmt_expr, fmt_program, fmt_program_spanned};
pub use lexer::{Token, TokenKind, lex};
pub use parser::{parse_expr, parse_program, parse_stmts, parse_type};
pub use project::{compose_program, parse_project};
