use std::fmt::Write as _;
use std::io::Write as _;
use std::process::{Command, Stdio};

use al_ir::{TypeTable, intern_type, layouts};
use al_syntax::{Diagnostic, FileKind, ItemKind, parse_program};
use sha2::{Digest, Sha256};

fn analyze(source: &str) -> (TypeTable, Vec<Diagnostic>) {
    let (ast, mut diagnostics) = parse_program(source, "layout.al");
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    let table = layouts(&ast.unwrap(), &mut diagnostics);
    (table, diagnostics)
}

fn valid(source: &str) -> TypeTable {
    let (table, diagnostics) = analyze(source);
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    table
}

#[test]
fn layouts_match_c17() {
    let table = valid(r#"
        enum Flag { On, Off }
        struct Tail { wide: u64, small: u8 }
        struct Padded { a: u8, b: u64, c: u16 }
        struct Packed { a: i8, b: bool, c: u8 }
        struct Nested { pre: bool, sub: Padded, post: Tail }
        struct Node { next: Option<Handle<Node>>, tag: u16 }
        struct State {
            owned: Arena<Node>, many: [Tail; 2], option: Option<Padded>,
            flags: [Flag; 5], tiny: Option<u8>, matrix: [[u16; 3]; 2],
            word: Option<u64>,
        }
        struct OwnedArray { children: [Arena<Node>; 3] }
    "#);
    let mut c = String::from(r#"
        #include "agentlang_rt.h"
        typedef uint32_t Flag;
        typedef struct { uint64_t wide; uint8_t small; } Tail;
        typedef struct { uint8_t a; uint64_t b; uint16_t c; } Padded;
        typedef struct { int8_t a; bool b; uint8_t c; } Packed;
        typedef struct { bool pre; Padded sub; Tail post; } Nested;
        typedef struct { uint8_t tag; al_handle_t value; } MaybeHandle;
        typedef struct { MaybeHandle next; uint16_t tag; } Node;
        typedef Tail TailPair[2];
        typedef Flag Flags[5];
        typedef uint16_t Row[3];
        typedef Row Matrix[2];
        typedef struct { uint8_t tag; Padded value; } MaybePadded;
        typedef struct { uint8_t tag; uint8_t value; } MaybeByte;
        typedef struct { uint8_t tag; uint64_t value; } MaybeWord;
        typedef struct {
            al_arena_t owned; TailPair many; MaybePadded option;
            Flags flags; MaybeByte tiny; Matrix matrix;
            MaybeWord word;
        } State;
        typedef al_arena_t Arenas[3];
        typedef struct { Arenas children; } OwnedArray;
    "#);
    for (name, c_name) in [
        ("bool", "bool"), ("u8", "uint8_t"), ("i8", "int8_t"),
        ("u16", "uint16_t"), ("i16", "int16_t"), ("u32", "uint32_t"),
        ("i32", "int32_t"), ("u64", "uint64_t"), ("i64", "int64_t"),
        ("usize", "size_t"), ("f32", "float"), ("f64", "double"),
        ("Flag", "Flag"), ("Tail", "Tail"), ("Padded", "Padded"), ("Packed", "Packed"),
        ("Nested", "Nested"), ("Node", "Node"), ("State", "State"),
        ("Handle<Node>", "al_handle_t"), ("Arena<Node>", "al_arena_t"),
        ("Option<Handle<Node>>", "MaybeHandle"), ("Option<Padded>", "MaybePadded"),
        ("Option<u8>", "MaybeByte"), ("Option<u64>", "MaybeWord"),
        ("[Tail; 2]", "TailPair"), ("[Flag; 5]", "Flags"),
        ("[u16; 3]", "Row"), ("[[u16; 3]; 2]", "Matrix"),
        ("[Arena<Node>; 3]", "Arenas"), ("OwnedArray", "OwnedArray"),
    ] {
        let ty = &table[name];
        writeln!(c, "_Static_assert(sizeof({c_name}) == {}, \"size of {name}\");", ty.size).unwrap();
        writeln!(c, "_Static_assert(_Alignof({c_name}) == {}, \"alignment of {name}\");", ty.align).unwrap();
        for field in &ty.fields {
            writeln!(c, "_Static_assert(offsetof({c_name}, {}) == {}, \"offset of {name}.{}\");",
                field.name, field.offset, field.name).unwrap();
        }
        if let Some(offset) = ty.payload_offset {
            writeln!(c, "_Static_assert(offsetof({c_name}, value) == {offset}, \"payload of {name}\");").unwrap();
        }
    }
    let word = &table["Option<u64>"];
    assert_eq!((word.size, word.align, word.payload_offset), (16, 8, Some(8)));
    assert!(table["Nested"].copy);
    assert!(table["Node"].copy);
    assert!(!table["State"].copy);
    assert!(!table["OwnedArray"].copy);
    let mut probed = false;
    for compiler in ["gcc", "clang", "cc"] {
        if compiler == "cc" && probed { break; }
        let mut cc = match Command::new(compiler)
            .args(["-std=c17", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-fsyntax-only", "-x", "c", "-"])
            .arg(concat!("-I", env!("CARGO_MANIFEST_DIR"), "/../../../runtime/include"))
            .stdin(Stdio::piped()).stderr(Stdio::piped()).spawn()
        {
            Ok(child) => child,
            Err(error) if compiler != "cc" && error.kind() == std::io::ErrorKind::NotFound => continue,
            Err(error) => panic!("{compiler}: {error}"),
        };
        let input = cc.stdin.take().unwrap().write_all(c.as_bytes());
        let result = cc.wait_with_output().unwrap();
        assert!(result.status.success(), "{compiler}: {}", String::from_utf8_lossy(&result.stderr));
        input.unwrap();
        probed = true;
    }
}

#[test]
fn type_golden_hashes() {
    let table = valid(r#"
        enum Flag { On, Off }
        struct Node { tag: u8, next: Option<Handle<Node>> }
        struct Storage { items: [Node; 2], pool: Arena<Node> }
    "#);
    for line in include_str!("golden/types.tsv").lines() {
        let parts: Vec<_> = line.splitn(3, '\t').collect();
        let [name, expected_hash, preimage] = parts[..] else { panic!("Invalid vector: {line}") };
        assert_eq!(format!("{:x}", Sha256::digest(preimage.as_bytes())), expected_hash, "{name} fixture");
        assert_eq!(table[name].type_hash, expected_hash, "{name}");
    }
}

#[test]
fn by_value_hashes_propagate_but_handle_types_are_shallow() {
    let program = |fields: &str| valid(&format!(r#"
        struct Data {{ {fields} }}
        struct Inline {{ data: Data }}
        struct Array {{ data: [Data; 2] }}
        struct Maybe {{ data: Option<Data> }}
        struct Pool {{ data: Arena<Data> }}
        struct Ref {{ data: Handle<Data> }}
    "#));
    let original = program("a: u8, b: u16");
    for fields in ["a: u8, b: u16, c: bool", "b: u16, a: u8", "a: u8, renamed: u16", "a: u8, b: i16"] {
        let changed = program(fields);
        for name in ["Data", "Inline", "Array", "Maybe", "Pool", "[Data; 2]", "Option<Data>", "Arena<Data>"] {
            assert_ne!(original[name].type_hash, changed[name].type_hash, "{name}: {fields}");
        }
        for name in ["Handle<Data>", "Ref", "u8", "u16"] {
            assert_eq!(original[name].type_hash, changed[name].type_hash, "{name}: {fields}");
        }
    }
}

#[test]
fn recursion_distinguishes_value_dependencies_from_handles() {
    let table = valid(r#"
        struct A { next: Handle<B> }
        struct B { prev: Option<Handle<A>>, self_ref: Handle<B> }
        struct C { many: Handle<[C; 2]> }
    "#);
    assert_eq!(table["A"].size, 8);
    assert_eq!(table["B"].size, 20);
    assert_eq!(table["[C; 2]"].size, 16);
    let (table, diagnostics) = analyze(r#"
        struct A { b: B }
        struct B { a: [A; 2] }
        struct Ref { a: Option<Handle<A>> }
        struct Pool { a: Arena<Pool> }
        struct Direct { field: Direct }
    "#);
    assert_eq!(diagnostics.iter().map(|d| d.code).collect::<Vec<_>>(), ["E_LAYOUT_CYCLE"; 3]);
    for name in ["A", "B", "Ref", "Pool", "Direct", "Handle<A>", "Option<Handle<A>>"] {
        assert!(!table.contains_key(name), "{name} has no valid layout");
    }
}

#[test]
fn invalid_declarations_and_storage_have_specific_diagnostics() {
    for (source, expected) in [
        ("struct Empty {}", "E_EMPTY_STRUCT"),
        ("struct S { x: u8 } enum S { Item }", "E_DUPLICATE_DEF"),
        ("struct S { x: u8, x: u16 }", "E_DUPLICATE_FIELD"),
        ("enum E { X, X }", "E_DUPLICATE_DEF"),
        ("struct S { a: Arena<[Arena<u8>; 2]> }", "E_ARENA_ELEM_NOT_COPY"),
        ("struct S { a: Option<Arena<u8>> }", "E_OPTION_ELEM_NOT_COPY"),
        ("struct S { a: [u8; 0] }", "E_ARRAY_LEN_ZERO"),
        ("struct S { a: Handle<[u8; 0]> }", "E_ARRAY_LEN_ZERO"),
        ("struct S { a: [u64; 4294967295] }", "E_TARGET_UNSUPPORTED"),
        ("struct S { a: [u8; 4294967296] }", "E_TARGET_UNSUPPORTED"),
        ("struct S { a: Option<[u8; 4294967295]> }", "E_TARGET_UNSUPPORTED"),
        ("struct S { a: Arena<[u8; 4294967295]> }", "E_TARGET_UNSUPPORTED"),
        ("struct S { a: u64, b: [u8; 4294967287] }", "E_TARGET_UNSUPPORTED"),
        ("struct S { a: [u8; 256u8] }", "E_LITERAL_RANGE"),
        ("struct S { a: [u8; 0x100u8] }", "E_LITERAL_RANGE"),
        ("struct S { a: [u8; 128i8] }", "E_LITERAL_RANGE"),
        ("struct S { a: [u8; 4294967296u32] }", "E_LITERAL_RANGE"),
        ("struct S { a: [u8; 18446744073709551616usize] }", "E_LITERAL_RANGE"),
        ("struct S { a: [u8; 0u8] }", "E_ARRAY_LEN_ZERO"),
        ("struct S { a: [u8; 4294967296u64] }", "E_TARGET_UNSUPPORTED"),
        ("fn f() -> void { let x = [0u8; 256u8]; }", "E_LITERAL_RANGE"),
        ("fn f() -> void { let x = [0u8; 0b1_0000_0000u8]; }", "E_LITERAL_RANGE"),
        ("struct S { a: Option<str> }", "E_STR_NOT_STORABLE"),
        ("struct S { a: Handle<str> }", "E_STR_NOT_STORABLE"),
        ("fn f(in s: str) -> void {}", "E_STR_NOT_STORABLE"),
        ("fn f() -> str {}", "E_STR_NOT_STORABLE"),
        ("extern \"C\" fn log(s: str) -> void;", "E_STR_NOT_STORABLE"),
        ("struct S { a: Handle<Missing> }", "E_UNKNOWN_TYPE"),
        ("fn f(x: Missing) -> void {}", "E_UNKNOWN_TYPE"),
        ("fn f() -> Missing {}", "E_UNKNOWN_TYPE"),
        ("fn f() -> void { let x: Missing = 1; }", "E_UNKNOWN_TYPE"),
        ("fn f() -> void { let x = cast<Missing>(1); }", "E_UNKNOWN_TYPE"),
        ("fn f() -> void { let x = Missing { a: 1 }; }", "E_UNKNOWN_TYPE"),
        ("fn f() -> void { let x = Missing::Variant; }", "E_UNKNOWN_TYPE"),
        ("cell c { state: Missing; }", "E_UNKNOWN_TYPE"),
    ] {
        let (_, diagnostics) = analyze(source);
        assert_eq!(diagnostics.iter().map(|d| d.code).collect::<Vec<_>>(), [expected], "{source}: {diagnostics:?}");
    }
    let table = valid("extern \"C\" fn al_log_str(in msg: str) caps [log] -> void;");
    assert!(!table.contains_key("str"));
    assert!(!table.contains_key("void"));
}

#[test]
fn suffixed_array_lengths_that_fit_their_type_count_like_unsuffixed_ones() {
    let table = valid("struct S { a: [u8; 255u8], b: [u8; 256], c: [u16; 0xffu8], d: [bool; 127i8] }");
    assert_eq!(table["[u8; 255]"].count, Some(255));
    assert_eq!(table["[u8; 256]"].count, Some(256));
    assert_eq!(table["[u16; 255]"].size, 510);
    assert_eq!(table["[bool; 127]"].count, Some(127));
    assert_eq!(valid("struct T { e: [u8; 4294967295u32] }")["[u8; 4294967295]"].size, u32::MAX);
    let (_, diagnostics) = analyze("struct S {\n    a: [u8; 256u8],\n}");
    let diagnostic = &diagnostics[0];
    assert_eq!((diagnostic.code, diagnostic.span.line, diagnostic.span.col), ("E_LITERAL_RANGE", 2, 13));
    assert_eq!(diagnostic.details, serde_json::json!({"type": "u8", "digits": "256"}));
}

#[test]
fn standalone_patch_defers_inherited_layouts_but_checks_local_declarations() {
    let (table, diagnostics) = analyze(r#"
        patch c base #12345678 {
            state: Inherited;
            struct Pending { a: Inherited, b: Handle<Base> }
            struct Complete { a: bool }
            struct Bad { a: [u16; 0] }
            fn c.f(in s: Inherited) -> Base { return Base { n: 1 }; }
        }
    "#);
    assert_eq!(diagnostics.iter().map(|d| d.code).collect::<Vec<_>>(), ["E_ARRAY_LEN_ZERO"]);
    assert!(table.contains_key("Complete"));
    assert!(!table.contains_key("Pending"));
}

#[test]
fn checker_can_intern_a_new_nested_composite() {
    let mut table = valid("struct Node { flag: bool }");
    let (ast, diagnostics) = parse_program("struct S { new: Option<[Handle<Node>; 3]> }", "layout.al");
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    let FileKind::Program(items) = ast.unwrap().kind else { unreachable!() };
    let ItemKind::Struct(decl) = &items[0].kind else { unreachable!() };
    intern_type(&mut table, &decl.fields[0].kind.1).unwrap();
    let option = &table["Option<[Handle<Node>; 3]>"];
    assert_eq!((option.size, option.align, option.payload_offset), (28, 4, Some(4)));
    assert_eq!(table["[Handle<Node>; 3]"].elem.as_deref(), Some("Handle<Node>"));
}
