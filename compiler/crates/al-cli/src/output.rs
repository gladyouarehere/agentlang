//! The output contract of DESIGN.md §8.3: one JSON envelope on stdout with `--json`, concise text
//! otherwise, and the fixed exit codes.

use std::collections::HashMap;
use std::io::{self, Write};
use std::path::PathBuf;

use al_syntax::Diagnostic;
use al_syntax::diag::Severity;
use serde_json::{Map, Value, json};

/// Success.
pub const EXIT_OK: u8 = 0;
/// Verification or compile diagnostics; nothing was sent to a process.
pub const EXIT_DIAGNOSTICS: u8 = 1;
/// Usage error.
pub const EXIT_USAGE: u8 = 2;
/// Target not found or transport failure (also internal errors).
pub const EXIT_TARGET: u8 = 3;
/// The process refused the request or rolled it back, and continues unchanged.
pub const EXIT_REFUSED: u8 = 4;

/// A failed command: the `error` object of the envelope and the exit code.
#[derive(Debug, Clone)]
pub struct Failure {
    pub exit: u8,
    pub code: String,
    pub message: String,
    pub details: Value,
}

impl Failure {
    pub fn new(exit: u8, code: impl Into<String>, message: impl Into<String>, details: Value) -> Self {
        Failure { exit, code: code.into(), message: message.into(), details }
    }

    pub fn with_detail(mut self, key: &str, value: Value) -> Self {
        if !self.details.is_object() { self.details = json!({}); }
        self.details[key] = value;
        self
    }

    pub fn usage(message: impl Into<String>, usage: &str) -> Self {
        Failure::new(EXIT_USAGE, "E_USAGE", message, json!({"usage": usage}))
    }

    pub fn io(path: impl Into<PathBuf>, action: &str, e: &io::Error) -> Self {
        let path = path.into();
        Failure::new(EXIT_TARGET, "E_IO", format!("cannot {action} {}: {e}", path.display()),
            json!({"path": path, "action": action, "os_error": e.to_string()}))
    }

    pub fn internal(message: impl Into<String>) -> Self {
        Failure::new(EXIT_TARGET, "E_INTERNAL", message, json!({}))
    }

    /// A transport failure. It never claims that the server did or did not act on the request.
    pub fn transport(message: impl Into<String>, details: Value) -> Self {
        Failure::new(EXIT_TARGET, "E_TRANSPORT", message, details)
    }

    /// Compiler diagnostics stopped the command: the error names the first error diagnostic.
    pub fn diagnostics(diagnostics: &[Diagnostic]) -> Self {
        let errors: Vec<_> = diagnostics.iter().filter(|d| d.severity == Severity::Error).collect();
        let first = errors.first();
        let code = first.map_or("E_INTERNAL", |d| d.code);
        let message = match (errors.len(), first) {
            (1, Some(d)) => d.message.clone(),
            (n, Some(d)) => format!("{} (and {} more error{})", d.message, n - 1, if n == 2 { "" } else { "s" }),
            _ => "verification failed without a diagnostic".into(),
        };
        Failure::new(EXIT_DIAGNOSTICS, code, message, json!({"errors": errors.len()}))
    }
}

/// A successful command: the `result` object and an optional human rendering of it.
pub struct Success {
    pub result: Value,
    pub human: Option<String>,
    /// Print `human` byte for byte, without the line terminator that text mode otherwise adds:
    /// the output is an artifact (canonical `ir.json` or `.al`) whose bytes are hashed (§3).
    pub verbatim: bool,
}

impl Success {
    pub fn with_human(result: Value, human: impl Into<String>) -> Self {
        Success { result, human: Some(human.into()), verbatim: false }
    }

    /// Text mode prints exactly `bytes`, so redirecting stdout reproduces the artifact.
    pub fn verbatim(result: Value, bytes: impl Into<String>) -> Self {
        Success { result, human: Some(bytes.into()), verbatim: true }
    }
}

pub type Outcome = Result<Success, Failure>;

/// What every command sees: the global options and the diagnostics collected so far.
pub struct Ctx {
    pub json: bool,
    pub socket_dir: Option<PathBuf>,
    pub diagnostics: Vec<Diagnostic>,
    /// Source text per diagnostic file label, for rendering source lines.
    pub sources: HashMap<String, String>,
}

impl Ctx {
    pub fn new(json: bool, socket_dir: Option<PathBuf>) -> Self {
        Ctx { json, socket_dir, diagnostics: Vec::new(), sources: HashMap::new() }
    }

    pub fn add_source(&mut self, label: &str, text: &str) {
        self.sources.insert(label.to_string(), text.to_string());
    }

    /// Adds diagnostics; returns whether any of them is an error.
    pub fn extend(&mut self, diagnostics: impl IntoIterator<Item = Diagnostic>) -> bool {
        let mut error = false;
        for d in diagnostics {
            error |= d.severity == Severity::Error;
            self.diagnostics.push(d);
        }
        error
    }

    pub fn has_errors(&self) -> bool { self.diagnostics.iter().any(|d| d.severity == Severity::Error) }
}

/// Prints the outcome of `command` and returns its exit code. Write errors on stdout are ignored
/// (a closed pipe is not a reason to fail differently).
pub fn emit(ctx: &Ctx, command: &str, outcome: &Outcome) -> u8 {
    let diagnostics = serde_json::to_value(&ctx.diagnostics).unwrap_or_else(|_| json!([]));
    if ctx.json {
        let mut envelope = Map::new();
        envelope.insert("ok".into(), Value::Bool(outcome.is_ok()));
        envelope.insert("command".into(), Value::String(command.into()));
        match outcome {
            Ok(s) => { envelope.insert("result".into(), s.result.clone()); }
            Err(f) => {
                envelope.insert("error".into(), json!({"code": f.code, "message": f.message, "details": f.details}));
            }
        }
        envelope.insert("diagnostics".into(), diagnostics);
        let text = serde_json::to_string(&Value::Object(envelope)).unwrap_or_else(|_| {
            r#"{"ok":false,"command":"","error":{"code":"E_INTERNAL","message":"cannot encode the result","details":{}},"diagnostics":[]}"#.into()
        });
        let mut out = io::stdout().lock();
        let _ = writeln!(out, "{text}");
        let _ = out.flush();
    } else {
        let mut err = io::stderr().lock();
        for d in &ctx.diagnostics { let _ = write!(err, "{}", render_diagnostic(d, ctx.sources.get(&d.span.file))); }
        match outcome {
            Ok(s) => {
                let text = match &s.human {
                    Some(h) => h.clone(),
                    None => serde_json::to_string_pretty(&s.result).unwrap_or_default(),
                };
                let mut out = io::stdout().lock();
                if s.verbatim || text.ends_with('\n') {
                    let _ = out.write_all(text.as_bytes());
                } else if !text.is_empty() {
                    let _ = writeln!(out, "{text}");
                }
                let _ = out.flush();
            }
            Err(f) if f.exit == EXIT_DIAGNOSTICS && ctx.has_errors() => {
                let n = ctx.diagnostics.iter().filter(|d| d.severity == Severity::Error).count();
                let _ = writeln!(err, "error: {n} error{} reported", if n == 1 { "" } else { "s" });
            }
            Err(f) => {
                let _ = writeln!(err, "error[{}]: {}", f.code, f.message);
                if let Some(obj) = f.details.as_object() && !obj.is_empty() && f.exit != EXIT_DIAGNOSTICS {
                    let _ = writeln!(err, "  details: {}", serde_json::to_string(&f.details).unwrap_or_default());
                }
            }
        }
    }
    match outcome { Ok(_) => EXIT_OK, Err(f) => f.exit }
}

/// `severity[CODE]: message`, the location, the source line with a caret underline, and fixes.
pub fn render_diagnostic(d: &Diagnostic, source: Option<&String>) -> String {
    let severity = match d.severity { Severity::Error => "error", Severity::Warning => "warning" };
    let mut out = format!("{severity}[{}]: {}\n  --> {}:{}:{}\n", d.code, d.message, d.span.file, d.span.line, d.span.col);
    if let Some(line) = source.and_then(|s| s.lines().nth(d.span.line.saturating_sub(1))) {
        let number = d.span.line.to_string();
        let pad = " ".repeat(number.len());
        let width = if d.span.end_line == d.span.line { d.span.end_col.saturating_sub(d.span.col).max(1) } else {
            line.chars().count().saturating_sub(d.span.col - 1).max(1)
        };
        out.push_str(&format!("{pad} |\n{number} | {line}\n{pad} | {}{}\n", " ".repeat(d.span.col.saturating_sub(1)), "^".repeat(width)));
    }
    for fix in &d.fixes {
        out.push_str(&format!("  = fix: {} (replace {}:{} with `{}`)\n", fix.description, fix.span.line, fix.span.col, fix.replacement));
    }
    out
}
