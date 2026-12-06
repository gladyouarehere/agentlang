#!/bin/sh
# Owned text nested in a sequence survives a checkpoint, migration and snapshot rollback.
: "${E2E_LIB:=$(cd "$(dirname "$0")/../lib" && pwd)}"
. "$E2E_LIB/common.sh"
e2e_init

cat >"$E2E_TMP/words.al" <<'AL'
struct Words {
    names: Seq<String>,
    ticks: u64,
}

cell words {
    state: Words;
    caps: [];
}

fn words.init() -> Words {
    return Words { names: seq_new(), ticks: 0 };
}

fn words.step(inout s: Words, dt: f64) -> void {
    if s.ticks == 0 {
        seq_push(inout s.names, string_from("é\0🙂"));
        seq_push(inout s.names, string_new());
    } else {
        string_push_str(inout s.names[0], "!");
    }
    s.ticks += 1;
}
AL

expect_initial() {
    al state words --limit 100
    assert_exit 0
    printf '%s' "$AL_OUT" | python3 -c '
import json, sys
value = json.load(sys.stdin)["result"]["value"]
assert value == {"names": [{"chars": 3, "text": "é\0🙂"}, {"chars": 0, "text": ""}], "ticks": 1}, value
' || e2e_fail "nested text changed: $AL_OUT"
}

e2e_start "$E2E_TMP/words.al" --paused --store "$E2E_TMP/store" --snapshots 2
al tick words 1
assert_exit 0
expect_initial
al checkpoint words
assert_exit 0
e2e_stop words
e2e_start words --store "$E2E_TMP/store" --restore --paused --snapshots 2
expect_initial

cat >"$E2E_TMP/patch.tmpl.al" <<'AL'
patch words base #{{ir_hash}} {
    struct Words {
        names: Seq<String>,
        ticks: u64,
        version: u64,
    }

    migrate Words#{{type_hash:Words}} -> Words (old) {
        return Words { version: 7, ..old };
    }

    fn words.init() -> Words {
        return Words { names: seq_new(), ticks: 0, version: 7 };
    }

    fn words.step(inout s: Words, dt: f64) -> void {
        string_push_str(inout s.names[0], "?");
        s.ticks += 1;
    }
}
AL
e2e_template "$E2E_TMP/patch.tmpl.al" "$E2E_TMP/patch.al" words
al patch words "$E2E_TMP/patch.al" --probation-ticks 0
assert_exit 0
al tick words 1
assert_exit 0
al state words --limit 100
assert_exit 0
printf '%s' "$AL_OUT" | python3 -c '
import json, sys
value = json.load(sys.stdin)["result"]["value"]
assert value == {"names": [{"chars": 4, "text": "é\0🙂?"}, {"chars": 0, "text": ""}], "ticks": 2, "version": 7}, value
' || e2e_fail "nested text migration failed: $AL_OUT"
al rollback words --mode snapshot --probation-ticks 0
assert_exit 0
expect_initial
e2e_stop words

generic=$E2E_TMP/generic
mkdir "$generic"
cat >"$generic/bag.al" <<'AL'
pub struct Bag { values: Seq<Element> }
AL
cat >"$generic/texts.alproj" <<'JSON'
{"format":"agentlang.project/v3","name":"texts","element_type":"String","sources":["bag.al"]}
JSON
cat >"$generic/app.alproj" <<'JSON'
{"format":"agentlang.project/v2","sources":["app.al"],"libraries":["texts.alproj"]}
JSON
cat >"$generic/app.al" <<'AL'
import texts;
let mut bag = texts::Bag { values: seq_new() };
seq_push(inout bag.values, string_from("é"));
println(in bag.values[0]);
AL
"$AGENTLANG" run "$generic/app.alproj" >"$E2E_TMP/generic.out" 2>"$E2E_TMP/generic.err" ||
    e2e_fail "generic String program failed: $(cat "$E2E_TMP/generic.err")"
printf 'é\n' >"$E2E_TMP/generic.expected"
cmp "$E2E_TMP/generic.expected" "$E2E_TMP/generic.out" ||
    e2e_fail "generic String output differed"
e2e_assert_clean
printf '%s\n' 'nested UTF-8 strings: checkpoint, migration, rollback and generic specialization passed'
