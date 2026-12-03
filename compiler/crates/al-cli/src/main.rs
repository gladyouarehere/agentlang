use std::io::{self, Write};
use std::process::ExitCode;

use al_syntax::diag::{DiagCodeInfo, Diagnostic};
use serde::Serialize;
use serde_json::{Map, Value};

pub const DIAG_CODES: &[DiagCodeInfo] = &[];

#[derive(Serialize)]
struct ErrorEnvelope<'a> {
    ok: bool,
    command: &'a str,
    error: CommandError,
    diagnostics: &'a [Diagnostic],
}

#[derive(Serialize)]
struct CommandError {
    code: &'static str,
    message: &'static str,
    details: Map<String, Value>,
}

fn main() -> io::Result<ExitCode> {
    let command = std::env::args_os()
        .skip(1)
        .find(|arg| arg != "--json")
        .unwrap_or_default();
    let envelope = ErrorEnvelope {
        ok: false,
        command: &command.to_string_lossy(),
        error: CommandError {
            code: "E_USAGE",
            message: "No commands are available yet",
            details: Map::new(),
        },
        diagnostics: &[],
    };

    let mut stdout = io::stdout().lock();
    serde_json::to_writer(&mut stdout, &envelope)?;
    writeln!(stdout)?;
    stdout.flush()?;
    Ok(ExitCode::from(2))
}
