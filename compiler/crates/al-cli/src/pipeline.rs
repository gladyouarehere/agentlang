//! The compiler pipeline shared by the offline commands and by `run`, `verify` and `patch`:
//! read, parse, lower, verify, finalize and build.

use std::os::unix::fs::DirBuilderExt;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU64, Ordering};

use al_check::{Options, PatchOutcome, Platform, verify_patch};
use al_codegen_c::{BuildOptions, BundleReport, CodegenError, PatchBuild, build_bundle, build_patch_bundle};
use al_ir::{FinalIr, ProgramIr};
use al_syntax::{FileKind, Patch, Program};
use serde_json::{Value, json};

use crate::output::{Ctx, EXIT_DIAGNOSTICS, EXIT_TARGET, Failure};

/// A source file and the label its diagnostics carry.
pub struct Source {
    pub path: PathBuf,
    pub label: String,
    pub text: String,
    pub bytes: Vec<u8>,
}

pub fn read_source(ctx: &mut Ctx, path: &str) -> Result<Source, Failure> {
    read_source_at(ctx, path, PathBuf::from(path))
}

pub fn read_source_at(ctx: &mut Ctx, label: &str, path: PathBuf) -> Result<Source, Failure> {
    let bytes = std::fs::read(&path).map_err(|e| Failure::io(label, "read", &e))?;
    // The lexer reports invalid UTF-8 with a position; keep the bytes lossless for it.
    let text = String::from_utf8(bytes.clone()).unwrap_or_else(|_| String::from_utf8_lossy(&bytes).into_owned());
    let source = Source { path, label: label.to_string(), text, bytes };
    ctx.add_source(&source.label, &source.text);
    Ok(source)
}

/// Parses a file; parse errors are recorded and stop the pipeline.
pub fn parse(ctx: &mut Ctx, src: &Source) -> Result<Program, Failure> {
    parse_bytes(ctx, &src.bytes, &src.label)
}

pub fn parse_bytes(ctx: &mut Ctx, bytes: &[u8], label: &str) -> Result<Program, Failure> {
    let (ast, diagnostics) = al_syntax::parse_program(bytes, label);
    let errors = ctx.extend(diagnostics);
    match ast {
        Some(ast) if !errors => Ok(ast),
        _ => Err(Failure::diagnostics(&ctx.diagnostics)),
    }
}

fn file_kind_error(ctx: &mut Ctx, ast: &Program, expected: &str) -> Failure {
    let span = ast.span.clone();
    let message = if expected == "program" { "Expected a complete program, not a patch" } else { "Expected a patch, not a program" };
    ctx.extend([al_syntax::Diagnostic {
        code: "E_FILE_KIND", severity: al_syntax::diag::Severity::Error, message: message.into(), span,
        details: json!({"expected": expected}), fixes: Vec::new(),
    }]);
    Failure::diagnostics(&ctx.diagnostics)
}

/// Lowers and verifies a complete program. On success the IR is elaborated (ready to build).
pub fn check(ctx: &mut Ctx, ast: Program) -> Result<ProgramIr, Failure> {
    if !matches!(ast.kind, FileKind::Program(_)) { return Err(file_kind_error(ctx, &ast, "program")); }
    let (mut ir, diagnostics) = al_ir::lower(ast);
    if ctx.extend(diagnostics) { return Err(Failure::diagnostics(&ctx.diagnostics)); }
    let diagnostics = al_check::check_program(&mut ir, Platform::base(), &Options::default());
    if ctx.extend(diagnostics) { return Err(Failure::diagnostics(&ctx.diagnostics)); }
    Ok(ir)
}

/// Reads, parses and verifies a program file.
pub fn check_file(ctx: &mut Ctx, path: &str) -> Result<ProgramIr, Failure> {
    let src = read_source(ctx, path)?;
    let ast = parse(ctx, &src)?;
    check(ctx, ast)
}

pub fn finalize(ir: &ProgramIr) -> Result<FinalIr, Failure> {
    al_ir::finalize(ir, None).map_err(|e| Failure::internal(format!("cannot finalize the verified program: {e}")))
}

/// Maps a build failure: generated code the C compiler rejects and unsupported profiles are compile
/// diagnostics (exit 1); an unwritable bundle destination (`E_IO`) and internal errors are exit 3.
pub fn codegen_failure(e: CodegenError) -> Failure {
    let exit = if matches!(e.code, "E_INTERNAL" | "E_IO") { EXIT_TARGET } else { EXIT_DIAGNOSTICS };
    Failure::new(exit, e.code, e.message, e.details)
}

pub fn build(ir: &ProgramIr, out_dir: &Path) -> Result<BundleReport, Failure> {
    build_bundle(ir, Platform::base(), out_dir, &BuildOptions::default()).map_err(codegen_failure)
}

/// The facts of a bundle the result of `build`, `run` and `patch` report.
pub fn bundle_facts(report: &BundleReport) -> Value {
    json!({
        "cell_name": report.manifest.cell_name,
        "ir_hash": report.manifest.ir_hash,
        "base_ir_hash": report.manifest.base_ir_hash,
        "state_type": report.manifest.state_type,
        "state_type_hash": report.manifest.state_type_hash,
        "bundle_hash": report.bundle_hash,
        "dir": report.dir,
        "binary": report.binary,
        "manifest": report.dir.join("manifest.json"),
        "cc": report.profile.identity(),
    })
}

/// A private scratch directory for bundles that only live until the host has copied the binary
/// into its generation directory. Removed on drop.
pub struct Scratch(pub PathBuf);

static SCRATCH: AtomicU64 = AtomicU64::new(0);

impl Scratch {
    pub fn new(what: &str) -> Result<Self, Failure> {
        let base = std::path::absolute(std::env::temp_dir()).map_err(|e| Failure::io(".", "resolve", &e))?;
        for _ in 0..100 {
            let n = SCRATCH.fetch_add(1, Ordering::Relaxed);
            let nanos = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.subsec_nanos());
            let dir = base.join(format!("agentlang-{what}-{}-{nanos}-{n}", std::process::id()));
            match std::fs::DirBuilder::new().mode(0o700).create(&dir) {
                Ok(()) => return Ok(Scratch(dir)),
                Err(e) if e.kind() == std::io::ErrorKind::AlreadyExists => continue,
                Err(e) => return Err(Failure::io(dir, "create", &e)),
            }
        }
        Err(Failure::new(EXIT_TARGET, "E_IO", "cannot create a private build directory", json!({"dir": base})))
    }
}

impl Drop for Scratch {
    fn drop(&mut self) { let _ = std::fs::remove_dir_all(&self.0); }
}

/// The running program as fetched from a host.
pub struct Live {
    pub cell_name: String,
    pub ir: ProgramIr,
    pub ir_hash: String,
    pub granted: Vec<String>,
    pub generation: Value,
}

impl Live {
    pub fn verify(&self, patch: &Patch, extra_grants: &[String]) -> PatchOutcome {
        verify_patch(&self.ir, &self.granted, extra_grants, patch, Platform::base(), &Options::default())
    }
}

/// A verified patch.
pub struct Verified {
    pub source: String,
    pub outcome: PatchOutcome,
}

/// Reads and verifies a patch file against the live program. Verification errors are recorded
/// in `ctx` and returned as exit 1.
pub fn verify(ctx: &mut Ctx, live: &Live, path: &str, extra_grants: &[String]) -> Result<Verified, Failure> {
    let source = read_source(ctx, path)?;
    let ast = parse(ctx, &source)?;
    let patch = into_patch(ctx, ast)?;
    checked_patch(ctx, source.text, live.verify(&patch, extra_grants))
}

pub fn into_patch(ctx: &mut Ctx, ast: Program) -> Result<Patch, Failure> {
    match ast.kind {
        FileKind::Patch(p) => Ok(p),
        FileKind::Program(_) => Err(file_kind_error(ctx, &ast, "patch")),
    }
}

pub fn checked_patch(ctx: &mut Ctx, source: String, mut outcome: PatchOutcome) -> Result<Verified, Failure> {
    let errors = ctx.extend(std::mem::take(&mut outcome.diagnostics));
    if errors || outcome.merged.is_none() {
        if !errors { return Err(Failure::internal("the patch verifier returned neither a program nor an error")); }
        return Err(Failure::diagnostics(&ctx.diagnostics));
    }
    Ok(Verified { source, outcome })
}

/// The result facts of a verified patch.
pub fn verified_facts(v: &Verified, live: &Live) -> Value {
    let merged = v.outcome.merged.as_ref().expect("verified");
    json!({
        "cell_name": merged.manifest.cell_name,
        "base_ir_hash": live.ir_hash,
        "ir_hash": merged.ir_hash,
        "state_type": merged.manifest.state_type,
        "state_type_hash": merged.manifest.state_type_hash,
        "migrates": v.outcome.plan.is_some(),
        "caps": merged.manifest.caps,
    })
}

pub fn build_patch(live: &Live, v: &Verified, out_dir: &Path) -> Result<BundleReport, Failure> {
    let build = PatchBuild::new(&live.ir, &v.outcome, &v.source).map_err(codegen_failure)?;
    build_patch_bundle(&build, Platform::base(), out_dir, &BuildOptions::default()).map_err(codegen_failure)
}
