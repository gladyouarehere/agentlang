//! DESIGN §§4.7–4.8: compare real step results and source-level traps with exact arithmetic.
mod common;

use common::*;
use std::process::Command;

#[test]
fn compiled_integers_match_exact_arithmetic() {
    let oracle = repo().join("compiler/crates/al-codegen-c/tests/numeric_differential/oracle.py");
    let host = mini_host(false);
    let ccs = compilers();
    assert!(!ccs.is_empty(), "need gcc or clang");
    for ty in ["i8", "u8", "i16", "u16", "i32", "u32", "i64", "u64", "usize"] {
        let output = Command::new("python3").arg("-I").arg(&oracle).arg(ty).output().unwrap();
        assert!(output.status.success(), "{}", String::from_utf8_lossy(&output.stderr));
        let source = String::from_utf8(output.stdout).unwrap();
        let ir = program(&source);
        for cc in &ccs {
            for opt in ["-O0", "-O2"] {
                let dir = TempDir::new("numeric");
                let bundle = build(&ir, dir.path(), cc, opt, &[])
                    .unwrap_or_else(|e| panic!("{ty} {cc} {opt}: {e}: {}\n{source}", e.details));
                let output = Command::new("python3").arg("-I").arg(&oracle).arg(ty).arg(&host)
                    .arg(bundle.binary).output().unwrap();
                assert!(output.status.success(), "{ty} {cc} {opt}: {}\n{source}",
                    String::from_utf8_lossy(&output.stderr));
            }
        }
    }
}
