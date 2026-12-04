mod common;

use std::fs;
use std::path::PathBuf;
use std::process::Command;

use al_check::{Options, Platform, check_eval, check_exec, verify_patch};
use al_codegen_c::{
    BuildOptions, FrameBound, PatchBuild, StackReport, build_patch_bundle, build_unit,
    qualify_stack, read_stack_usage,
};
use al_syntax::FileKind;
use common::{TempDir, build, program};

const F: u64 = 256 * 1024;
const CHECKED_OVERHEAD: u64 = 8 + 8 + 128; // Return address, saved frame pointer, red zone.
const UNCHECKED_OVERHEAD: u64 = 16; // Return address and alignment at an unchecked call.

fn checked<'a>(stack: &'a StackReport, name: &str) -> &'a FrameBound {
    stack.checked.iter().find(|f| f.function == name)
        .unwrap_or_else(|| panic!("missing {name} in {stack:?}"))
}

const BOUNDARY_C: &str = r#"
#include <stddef.h>
#include <stdint.h>

__attribute__((noinline))
static unsigned int scratch(size_t i, unsigned char byte)
{
    _Alignas(16) volatile unsigned char bytes[FRAME_BYTES];
    if (i >= sizeof bytes) return 0;
    bytes[i] = byte;
    return bytes[i];
}

unsigned int entry(uintptr_t limit, size_t i, unsigned char byte)
{
    if ((uintptr_t)__builtin_frame_address(0) < limit) return 0;
    return scratch(i, byte) + 1u;
}
"#;

fn boundary_object(dir: &TempDir, cc: &str, bytes: u64) -> PathBuf {
    fs::write(dir.path().join("boundary.c"), BOUNDARY_C).unwrap();
    let out = Command::new(cc)
        .args(["-std=c17", "-O2", "-fPIC", "-shared", "-fvisibility=hidden", "-fstack-usage",
            "-mno-red-zone", "-fno-stack-protector", "-fno-omit-frame-pointer",
            "-mno-omit-leaf-frame-pointer"])
        .arg(format!("-DFRAME_BYTES={bytes}"))
        .args(["boundary.c", "-o", "boundary.so"])
        .current_dir(dir.path()).output().unwrap();
    assert!(out.status.success(), "{cc}: {}", String::from_utf8_lossy(&out.stderr));
    dir.path().join("boundary.so")
}

#[test]
fn final_object_limit_is_inclusive() {
    for cc in ["gcc", "clang"] {
        // GCC and Clang report different fixed frame costs. Measure those independently of the
        // qualifier, then change the real buffer size by whole ABI alignment slots.
        let baseline = TempDir::new("stack-baseline");
        let bytes = 64 * 1024;
        boundary_object(&baseline, cc, bytes);
        let frames = read_stack_usage(baseline.path(), cc).unwrap();
        let frame = |name| frames.iter().find(|(n, _)| n == name).unwrap().1;
        let exact_bytes = bytes + F - (frame("entry") + frame("scratch") + CHECKED_OVERHEAD + UNCHECKED_OVERHEAD);
        assert_eq!(exact_bytes % 16, 0, "{cc}: {frames:?}");
        let roots = ["entry".into()];

        let exact = TempDir::new("stack-at-limit");
        let object = boundary_object(&exact, cc, exact_bytes);
        let stack = qualify_stack(exact.path(), &object, &roots, cc)
            .unwrap_or_else(|e| panic!("{cc}: {e}: {}", e.details));
        assert_eq!(stack.limit, F, "{cc}");
        assert_eq!(stack.max_bound, F, "{cc}: {stack:?}");
        assert_eq!(checked(&stack, "entry").bound, F, "{cc}: {stack:?}");

        let above = TempDir::new("stack-above-limit");
        let object = boundary_object(&above, cc, exact_bytes + 16);
        let err = qualify_stack(above.path(), &object, &roots, cc).unwrap_err();
        assert_eq!(err.code, "E_CC_FAILED", "{cc}: {err}");
        assert_eq!(err.details["function"], "entry", "{cc}: {err}");
        assert_eq!(err.details["limit"], F, "{cc}: {err}");
        assert_eq!(err.details["bound"], F + 16, "{cc}: {err}");
    }
}

const AGGREGATES: &str = "\
struct Packet { bytes: [u8; 32768] }
struct State { at: usize, total: u8, cold: [u8; 262144] }
cell c { state: State; caps: []; }
fn c.init() -> State { return State { at: 1, total: 7, cold: [0; 262144] }; }
fn pack(byte: u8) -> Packet { return Packet { bytes: [byte; 32768] }; }
fn consume(p: Packet, at: usize, a: u64, b: u64, c0: u64, d: u64, e: u64, f: u64, g: u64, h: u64) -> u8 {
    return p.bytes[at] ^ truncate<u8>(a ^ b ^ c0 ^ d ^ e ^ f ^ g ^ h);
}
fn c.step(inout s: State, dt: f64) -> void {
    let packet = pack(s.total);
    s.total = consume(packet, s.at, 1, 2, 3, 4, 5, 6, 7, 8);
}
";

#[test]
fn object_charges_aggregate_result_storage_and_outgoing_arguments() {
    let ir = program(AGGREGATES);
    for cc in ["gcc", "clang"] {
        let dir = TempDir::new("stack-aggregates");
        let built = build(&ir, dir.path(), cc, "-O0", &[])
            .unwrap_or_else(|e| panic!("{cc}: {e}: {}", e.details));
        let stack = built.stack.unwrap();
        let step = checked(&stack, "al_ce_1_c_step");
        // The caller holds pack's result and an outgoing by-value copy, plus four stack-passed
        // scalar arguments (ctx and the other five scalar arguments fit in integer registers).
        assert!(step.frame >= 2 * 32768 + 4 * 8, "{cc}: {step:?}");
        assert!(step.bound < 2 * 32768 + 4096, "{cc}: {step:?}");
        // These wrappers and callees forward their result pointer or use the caller's argument
        // area; they must not be charged for another copy of a large aggregate.
        for name in ["al_g_init", "al_g_step", "al_ce_1_c_init", "al_fn_pack", "al_fn_consume"] {
            let frame = checked(&stack, name);
            assert!((CHECKED_OVERHEAD..4096).contains(&frame.bound), "{cc}: {frame:?}");
        }
    }
}

const LIVE: &str = "\
struct Item { x: u8 }
struct Group { items: [Item; 2] }
struct State { group: Group, at: usize }
cell c { state: State; caps: []; }
fn c.init() -> State { return State { group: Group { items: [Item { x: 7 }; 2] }, at: 0 }; }
fn c.step(inout s: State, dt: f64) -> void {}
";
const LOCAL: u64 = 48 * 1024;

#[test]
fn eval_and_exec_bound_wrappers_and_body_storage_separately() {
    let live = program(LIVE);
    let eval = check_eval(&live, &format!("[state.group.items[0].x; {F}]")).unwrap();
    let exec = check_exec(&live, &format!(
        "let bytes = [state.group.items[0].x; {LOCAL}]; state.group.items[0].x = bytes[state.at];"
    ), None).unwrap();
    for cc in ["gcc", "clang"] {
        let dir = TempDir::new("stack-unit");
        let opts = BuildOptions { cc: Some(cc.into()), opt: "-O0".into(), ..BuildOptions::default() };
        for (unit, local) in [(&eval, 0), (&exec, LOCAL)] {
            let stack = build_unit(&live, unit, Platform::base(), dir.path(), &opts)
                .unwrap_or_else(|e| panic!("{cc} {:?}: {e}: {}", unit.kind(), e.details)).stack.unwrap();
            // The aggregate eval writes into caller-provided result storage. The exec materializes
            // a real local in its checked body, not in the descriptor wrapper that calls it.
            let wrapper = checked(&stack, "al_g_run");
            let body = checked(&stack, "al_g_unit");
            assert!((CHECKED_OVERHEAD..4096).contains(&wrapper.bound), "{cc} {:?}: {wrapper:?}", unit.kind());
            assert!((local + CHECKED_OVERHEAD..local + 4096).contains(&body.bound), "{cc} {:?}: {body:?}", unit.kind());
        }
    }
}

#[test]
fn migration_wrapper_charges_derived_frames_but_stops_at_user_check() {
    let live = program(LIVE);
    let ir_hash = al_ir::finalize(&live, None).unwrap().ir_hash;
    let item_hash = &live.types["Item"].type_hash;
    let source = format!("\
patch c base #{ir_hash} {{
    struct Item {{ x: u8, y: u8 }}
    fn c.init() -> State {{ return State {{ group: Group {{ items: [Item {{ x: 7, y: 0 }}; 2] }}, at: 0 }}; }}
    migrate Item#{item_hash} -> Item (old) {{
        let bytes = [old.x; {LOCAL}];
        return Item {{ x: bytes[0], y: bytes[1] }};
    }}
}}
");
    let (ast, diagnostics) = al_syntax::parse_program(&source, "stack-patch.al");
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    let FileKind::Patch(decl) = ast.unwrap().kind else { panic!("expected a patch") };
    let platform = Platform::base();
    let outcome = verify_patch(&live, &[], &[], &decl, platform, &Options { warnings: false });
    let patch = PatchBuild::new(&live, &outcome, &source)
        .unwrap_or_else(|e| panic!("{e}: {:?}", outcome.diagnostics));
    let plan = &outcome.plan.as_ref().unwrap().plan;
    let symbol = |ty| format!("al_m_{}", plan.iter().position(|s| s.to_type == ty).unwrap());
    let root = symbol("State");
    let user = symbol("Item");

    for cc in ["gcc", "clang"] {
        let dir = TempDir::new("stack-migration");
        let opts = BuildOptions { cc: Some(cc.into()), opt: "-O0".into(), ..BuildOptions::default() };
        let stack = build_patch_bundle(&patch, platform, dir.path(), &opts)
            .unwrap_or_else(|e| panic!("{cc}: {e}: {}", e.details)).stack.unwrap();
        let derived = stack.unchecked.iter().find(|f| f.function == root).unwrap();
        let wrapper = checked(&stack, "al_g_migrate");
        let conversion = checked(&stack, &user);
        assert!(derived.bound >= derived.frame + UNCHECKED_OVERHEAD, "{cc}: {derived:?}");
        assert_eq!(wrapper.bound, wrapper.frame + CHECKED_OVERHEAD + derived.bound, "{cc}: {stack:?}");
        assert!(wrapper.bound < 4096, "{cc}: {wrapper:?}");
        assert!((LOCAL + CHECKED_OVERHEAD..LOCAL + 4096).contains(&conversion.bound), "{cc}: {conversion:?}");
    }
}
