mod common;

use std::path::Path;
use std::process::Command;

use common::{TempDir, build, compilers, program};

const CELL: &str = r#"
extern "C" fn al_clock_now_ns() caps [clock] -> u64;
extern "C" fn al_log_str(in text: str) caps [log] -> void;

struct State { ticks: u8, value: u64 }

cell counter {
    state: State;
    caps: [clock, log];
    invariant: state.ticks <= 3;
    invariant: state.value > 0;
}

fn counter.init() -> State {
    return State { ticks: 0, value: 1 };
}

fn counter.step(inout s: State, dt: f64) caps [clock, log] -> void {
    s.ticks += 1;
    s.value += al_clock_now_ns() + cast<u64>(dt);
    if dt < 2.0 {
        al_log_str(in "a\0b");
    } else {
        al_log_str(in "x\0yz");
    }
    if s.ticks == 3 && dt < 2.0 {
        let divisor = cast<u64>(s.ticks - 3);
        s.value = s.value / divisor;
        assert false;
    }
}
"#;

fn run_probe(case: &str) {
    let ir = program(CELL);
    let compilers = compilers();
    assert!(!compilers.is_empty(), "the descriptor probe needs gcc or clang");
    for cc in compilers {
        let dir = TempDir::new(case);
        let bundle = build(&ir, dir.path(), cc, "-O2", &[])
            .unwrap_or_else(|e| panic!("{cc}: {e}: {}", e.details));
        let probe = dir.path().join("descriptor");
        let output = Command::new(cc)
            .args(["-std=c17", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-I"])
            .arg(&bundle.dir)
            .arg(Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/harness/descriptor.c"))
            .arg(bundle.binary.canonicalize().unwrap())
            .arg("-o")
            .arg(&probe)
            .output()
            .unwrap();
        assert!(output.status.success(), "{cc}: {}", String::from_utf8_lossy(&output.stderr));
        let output = Command::new(probe).arg(case).output().unwrap();
        assert!(output.status.success(), "{cc} {case}: {}: {}", output.status, String::from_utf8_lossy(&output.stderr));
    }
}

#[test]
fn descriptor_invariants_and_counted_string_import_work_in_two_contexts() {
    run_probe("abi");
}

#[test]
fn padded_state_and_interleaved_contexts_preserve_determinism() {
    run_probe("determinism");
}
