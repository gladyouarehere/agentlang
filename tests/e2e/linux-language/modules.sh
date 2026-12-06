#!/bin/sh
# Named libraries across local projects (DESIGN.md §10.6, §10.6.6): a command-line program built
# from two library projects that both declare a private `helper`, as does the program itself.
# Run from the repository root:
#
#   sh tests/e2e/linux-language/modules.sh
#
# Each case prints one machine-readable line `{"case": NAME, ...}` on stdout.
#
#   cli               `agentlang run app/app.alproj` composes `text` and `stats` (which imports
#                     `text`) and prints the expected lines; the three helpers do not collide
#   pack              `pack` emits qualified canonical source; checking that single file gives the
#                     project's ir_hash, and `fmt` leaves it unchanged
#   checkout_identity the libraries moved to another directory and the tree copied elsewhere:
#                     identical packed bytes and ir_hash; no path reaches the packed source
#   visibility        a private library function used by the program, and a program function used
#                     by a library: E_PRIVATE_ITEM at the authored member location
#   missing_import    an unlisted library, a module used without `import`, and `import` in a
#                     single file: E_IMPORT_MISSING
#   cyclic_import     two libraries importing each other: E_IMPORT_CYCLE with the cycle
#   module_items      a cell in a library: E_MODULE_ITEM
#   manifests         a library selected as the program, two manifests with one name, and v1 with
#                     `libraries`: E_USAGE (exit 2); a v1 manifest still builds the same program
#   live_diff         a running cell built from a project with a library: `diff` derives
#                     `fn text::helper`, `apply --base` changes it in the same process and keeps state
: "${E2E_LIB:=$(cd "$(dirname "$0")/../lib" && pwd)}"
. "$E2E_LIB/common.sh"
e2e_init

root=$(cd "$E2E_LIB/../../.." && pwd)
case $AGENTLANG in /*) ;; *) AGENTLANG=$root/$AGENTLANG ;; esac

result() {
    name=$1
    shift
    python3 -c '
import json, sys
out = {"case": sys.argv[1]}
for kv in sys.argv[2:]:
    k, _, v = kv.partition("=")
    out[k] = json.loads(v)
print(json.dumps(out, sort_keys=True))
' "$name" "$@"
}

# json_eval JSON PYTHON-EXPR: the expression over `v` (the parsed JSON) must be true.
json_eval() {
    printf '%s' "$1" | python3 -c '
import json, sys
v = json.load(sys.stdin)
sys.exit(0 if eval(sys.argv[1]) else 1)
' "$2" || e2e_fail "not ($2): $1"
}

# text_of JSON FILE: writes result.text of a reply to FILE byte for byte.
text_of() {
    printf '%s' "$1" | python3 -c '
import json, sys
open(sys.argv[1], "w", encoding="utf-8", newline="").write(json.load(sys.stdin)["result"]["text"])
' "$2" || e2e_fail "no result.text in: $1"
}

# diagnosed CODE FILE LINE: the last `al` failed with exit 1 and its first error is CODE at LINE of
# the member FILE (a path suffix).
diagnosed() {
    assert_exit 1
    json_eval "$AL_OUT" "[(d['code'], d['span']['file'].endswith('$2'), d['span']['line']) for d in v['diagnostics'] if d['severity'] == 'error'][0] == ('$1', True, $3)"
}

# ---- fixtures ----------------------------------------------------------------------------------
work=$E2E_TMP/work
mkdir -p "$work/libs/text" "$work/libs/stats" "$work/app"
cat >"$work/libs/text/text.alproj" <<'JSON'
{"format":"agentlang.project/v2","name":"text","sources":["words.al"]}
JSON
cat >"$work/libs/text/words.al" <<'AL'
/// Words in a line with `spaces` separators; blank lines have none.
pub fn words(spaces: u64, blank: bool) -> u64 {
    if blank {
        return 0;
    }
    return helper(spaces);
}

fn helper(spaces: u64) -> u64 {
    return spaces + 1;
}
AL
cat >"$work/libs/stats/stats.alproj" <<'JSON'
{"format":"agentlang.project/v2","name":"stats","sources":["verdict.al"],"libraries":["../text/text.alproj"]}
JSON
cat >"$work/libs/stats/verdict.al" <<'AL'
import text;

pub enum Verdict {
    Empty,
    Short(u64),
    Long(u64),
}

pub fn judge(spaces: u64, blank: bool) -> Verdict {
    let n = text::words(spaces, blank);
    if n == 0 {
        return Verdict::Empty;
    }
    if helper(n) {
        return Verdict::Long(n);
    }
    return Verdict::Short(n);
}

fn helper(n: u64) -> bool {
    return n > 3;
}
AL
cat >"$work/app/app.alproj" <<'JSON'
{"format":"agentlang.project/v2","sources":["main.al"],"libraries":["../libs/stats/stats.alproj","../libs/text/text.alproj"]}
JSON
cat >"$work/app/main.al" <<'AL'
import stats;
import text;

fn helper(v: stats::Verdict) caps [stdout] -> void {
    match v {
        stats::Verdict::Empty => {
            println("empty");
        }
        stats::Verdict::Short(n) => {
            if n == text::words(n - 1, false) {
                println("short");
            }
        }
        stats::Verdict::Long(_) => {
            println("long");
        }
    }
}

helper(stats::judge(0, true));
helper(stats::judge(2, false));
helper(stats::judge(9, false));
AL
expected='empty\nshort\nlong\n'
cp -R "$work" "$E2E_TMP/pristine"

# ---- cli ---------------------------------------------------------------------------------------
(cd "$work" && timeout 60 "$AGENTLANG" run app/app.alproj >"$E2E_TMP/cli.out" 2>"$E2E_TMP/cli.err")
rc=$?
[ "$rc" -eq 0 ] || e2e_fail "run app/app.alproj exited $rc: $(cat "$E2E_TMP/cli.err")"
printf "$expected" >"$E2E_TMP/expected"
cmp -s "$E2E_TMP/cli.out" "$E2E_TMP/expected" || e2e_fail "stdout is $(od -c "$E2E_TMP/cli.out" | head -5)"
al check "$work/app/app.alproj"
assert_exit 0
hash=$(json_field "$AL_OUT" result.ir_hash)
e2e_assert_clean
result cli stdout='"empty\nshort\nlong\n"' exit=0

# ---- pack --------------------------------------------------------------------------------------
al pack "$work/app/app.alproj"
assert_exit 0
assert_field "$AL_OUT" result.ir_hash "$hash"
text_of "$AL_OUT" "$E2E_TMP/packed.al"
for spelling in 'pub fn text::words(' 'fn text::helper(' 'fn stats::helper(' 'pub enum stats::Verdict {' \
    'fn helper(v: stats::Verdict)' 'return stats::Verdict::Long(n);' 'let n = text::words(spaces, blank);'; do
    grep -qF "$spelling" "$E2E_TMP/packed.al" || e2e_fail "packed source lacks $spelling: $(cat "$E2E_TMP/packed.al")"
done
! grep -q 'import ' "$E2E_TMP/packed.al" || e2e_fail "imports remain in the packed source"
# `text` is imported by `stats`, so it precedes it; the program's own items come last.
python3 -c '
import sys
t = open(sys.argv[1]).read()
order = [t.index(s) for s in ("fn text::helper", "pub enum stats::Verdict", "fn helper(v")]
sys.exit(0 if order == sorted(order) else 1)
' "$E2E_TMP/packed.al" || e2e_fail "modules are not in import post-order"
al check "$E2E_TMP/packed.al"
assert_exit 0
assert_field "$AL_OUT" result.ir_hash "$hash"
"$AGENTLANG" fmt "$E2E_TMP/packed.al" >"$E2E_TMP/refmt.al" 2>/dev/null || e2e_fail "fmt of the packed source failed"
cmp -s "$E2E_TMP/packed.al" "$E2E_TMP/refmt.al" || e2e_fail "the packed source is not canonical"
(cd "$E2E_TMP" && timeout 60 "$AGENTLANG" run packed.al >"$E2E_TMP/packed.out" 2>/dev/null) || e2e_fail "run packed.al failed"
cmp -s "$E2E_TMP/packed.out" "$E2E_TMP/expected" || e2e_fail "the packed program prints $(cat "$E2E_TMP/packed.out")"
result pack ir_hash="\"$hash\"" single_file_hash="\"$hash\"" canonical=true

# ---- checkout_identity -------------------------------------------------------------------------
moved=$E2E_TMP/elsewhere/deeper/checkout
mkdir -p "$moved/vendor"
cp -R "$work/app" "$moved/app"
cp -R "$work/libs/text" "$moved/vendor/text-lib"
cp -R "$work/libs/stats" "$moved/stats"
# Only the listing paths change; library names and sources do not.
sed 's#"../text/text.alproj"#"../vendor/text-lib/text.alproj"#' "$work/libs/stats/stats.alproj" >"$moved/stats/stats.alproj"
printf '{"format":"agentlang.project/v2","sources":["main.al"],"libraries":["../stats/stats.alproj","../vendor/text-lib/text.alproj"]}\n' \
    >"$moved/app/app.alproj"
al pack "$moved/app/app.alproj"
assert_exit 0
assert_field "$AL_OUT" result.ir_hash "$hash"
text_of "$AL_OUT" "$E2E_TMP/moved.al"
cmp -s "$E2E_TMP/packed.al" "$E2E_TMP/moved.al" || e2e_fail "moving the libraries changed the packed source"
! grep -qE 'vendor|elsewhere|alproj|libs/' "$E2E_TMP/packed.al" || e2e_fail "a path reached the packed source"
result checkout_identity ir_hash="\"$hash\"" identical_text=true

# ---- visibility --------------------------------------------------------------------------------
vis=$E2E_TMP/vis
cp -R "$E2E_TMP/pristine" "$vis"
sed -i 's/if n == text::words(n - 1, false) {/if n == text::helper(n - 1) {/' "$vis/app/main.al"
al check "$vis/app/app.alproj"
diagnosed E_PRIVATE_ITEM app/main.al 10
assert_field "$AL_OUT" diagnostics.0.details.name text::helper
assert_field "$AL_OUT" diagnostics.0.details.module text
cp "$E2E_TMP/pristine/app/main.al" "$vis/app/main.al"
# A library cannot reach into the program that imports it.
sed -i 's/return n > 3;/return n > root_limit();/' "$vis/libs/stats/verdict.al"
printf 'fn root_limit() -> u64 {\n    return 3;\n}\n' >>"$vis/app/main.al"
al check "$vis/app/app.alproj"
diagnosed E_PRIVATE_ITEM libs/stats/verdict.al 21
assert_field "$AL_OUT" diagnostics.0.details.from stats
result visibility private='"E_PRIVATE_ITEM"' root_from_library='"E_PRIVATE_ITEM"' exit=1

# ---- missing_import ----------------------------------------------------------------------------
miss=$E2E_TMP/miss
cp -R "$E2E_TMP/pristine" "$miss"
printf '{"format":"agentlang.project/v2","sources":["main.al"],"libraries":["../libs/stats/stats.alproj"]}\n' >"$miss/app/app.alproj"
al check "$miss/app/app.alproj"
diagnosed E_IMPORT_MISSING app/main.al 2
assert_field "$AL_OUT" diagnostics.0.details.available '["stats"]'
cp "$E2E_TMP/pristine/app/app.alproj" "$miss/app/app.alproj"
sed -i '/^import text;$/d' "$miss/app/main.al"
al check "$miss/app/app.alproj"
diagnosed E_IMPORT_MISSING app/main.al 9
assert_field "$AL_OUT" diagnostics.0.details.module text
printf 'import text;\nprintln("x");\n' >"$E2E_TMP/single.al"
al check "$E2E_TMP/single.al"
diagnosed E_IMPORT_MISSING single.al 1
result missing_import unlisted='"E_IMPORT_MISSING"' unimported='"E_IMPORT_MISSING"' single_file='"E_IMPORT_MISSING"'

# ---- cyclic_import -----------------------------------------------------------------------------
cyc=$E2E_TMP/cyc
cp -R "$E2E_TMP/pristine" "$cyc"
printf '{"format":"agentlang.project/v2","name":"text","sources":["words.al"],"libraries":["../stats/stats.alproj"]}\n' \
    >"$cyc/libs/text/text.alproj"
printf 'import stats;\n' >>"$cyc/libs/text/words.al"
al check "$cyc/app/app.alproj"
diagnosed E_IMPORT_CYCLE libs/text/words.al 12
assert_field "$AL_OUT" diagnostics.0.details.cycle '["stats", "text", "stats"]'
result cyclic_import code='"E_IMPORT_CYCLE"' cycle='["stats", "text", "stats"]'

# ---- module_items ------------------------------------------------------------------------------
items=$E2E_TMP/items
cp -R "$E2E_TMP/pristine" "$items"
printf 'struct S {\n    n: u64,\n}\n\ncell c {\n    state: S;\n}\n' >>"$items/libs/text/words.al"
al check "$items/app/app.alproj"
diagnosed E_MODULE_ITEM libs/text/words.al 16
assert_field "$AL_OUT" diagnostics.0.details.item cell
result module_items code='"E_MODULE_ITEM"' item='"cell"'

# ---- manifests ---------------------------------------------------------------------------------
al check "$work/libs/text/text.alproj"
assert_exit 2
assert_field "$AL_OUT" error.code E_USAGE
assert_field "$AL_OUT" error.details.reason library
man=$E2E_TMP/man
cp -R "$E2E_TMP/pristine" "$man"
mkdir "$man/libs/text2"
cp "$man/libs/text/words.al" "$man/libs/text2/words.al"
cp "$man/libs/text/text.alproj" "$man/libs/text2/text.alproj"
printf '{"format":"agentlang.project/v2","sources":["main.al"],"libraries":["../libs/stats/stats.alproj","../libs/text2/text.alproj"]}\n' \
    >"$man/app/app.alproj"
al check "$man/app/app.alproj"
assert_exit 2
assert_field "$AL_OUT" error.details.reason conflict
assert_field "$AL_OUT" error.details.name text
printf '{"format":"agentlang.project/v1","sources":["main.al"],"libraries":[]}\n' >"$man/app/app.alproj"
al check "$man/app/app.alproj"
assert_exit 2
assert_field "$AL_OUT" error.details.reason schema
# v1 is unchanged, and v2 without name or libraries composes exactly like it.
mkdir "$man/plain"
printf 'fn helper() -> u64 {\n    return 2;\n}\n' >"$man/plain/a.al"
printf 'if helper() == 2 {\n    println("two");\n}\n' >"$man/plain/b.al"
printf '{"format":"agentlang.project/v1","sources":["a.al","b.al"]}\n' >"$man/plain/v1.alproj"
printf '{"format":"agentlang.project/v2","sources":["a.al","b.al"]}\n' >"$man/plain/v2.alproj"
al pack "$man/plain/v1.alproj"
assert_exit 0
v1=$AL_OUT
al pack "$man/plain/v2.alproj"
assert_exit 0
[ "$v1" = "$AL_OUT" ] || e2e_fail "v1 and v2 manifests pack differently: $v1 / $AL_OUT"
result manifests library='"library"' conflict='"conflict"' v1_libraries='"schema"' v1_equals_v2=true

# ---- live_diff ---------------------------------------------------------------------------------
live=$E2E_TMP/live
mkdir -p "$live/base/text" "$live/base/app"
printf '{"format":"agentlang.project/v2","name":"text","sources":["text.al"]}\n' >"$live/base/text/text.alproj"
cat >"$live/base/text/text.al" <<'AL'
enum Internal { Hidden }

pub struct Tally {
    words: u64,
}

pub fn add(inout t: Tally, spaces: u64) -> void {
    t.words = t.words + helper(spaces);
}

pub fn words_on_line(spaces: u64) -> u64 {
    return helper(spaces);
}

fn helper(spaces: u64) -> u64 {
    return spaces + 1;
}
AL
printf '{"format":"agentlang.project/v2","sources":["wc.al"],"libraries":["../text/text.alproj"]}\n' >"$live/base/app/app.alproj"
cat >"$live/base/app/wc.al" <<'AL'
import text;

struct Counter {
    tally: text::Tally,
    lines: u64,
}

cell wc {
    state: Counter;
}

fn wc.init() -> Counter {
    return Counter { tally: text::Tally { words: 0 }, lines: 0 };
}

fn wc.step(inout s: Counter, dt: f64) -> void {
    s.lines = s.lines + helper(dt);
}

fn wc.line(inout s: Counter, spaces: u64) -> u64 {
    text::add(inout s.tally, spaces);
    return s.tally.words;
}

fn helper(dt: f64) -> u64 {
    if dt > 1000.0 {
        return 0;
    }
    return 0;
}
AL
cp -R "$live/base" "$live/edit"
e2e_start "$live/base/app/app.alproj" --paused
pid=$E2E_PID
al eval "$E2E_ID" 'text::words_on_line(2u64)'
assert_exit 0
assert_field "$AL_OUT" result.value 3
al exec "$E2E_ID" 'return text::words_on_line(4u64);' --returns u64
assert_exit 0
assert_field "$AL_OUT" result.value 5
al eval "$E2E_ID" 'text::helper(1u64)'
assert_exit 1
assert_field "$AL_OUT" error.code E_PRIVATE_ITEM
al exec "$E2E_ID" 'return 0;' --returns text::Internal
assert_exit 1
assert_field "$AL_OUT" error.code E_PRIVATE_ITEM
al call "$E2E_ID" line 2
assert_exit 0
assert_field "$AL_OUT" result.value 3
al inspect "$E2E_ID"
base=$(json_field "$AL_OUT" result.ir_hash)
sed -i 's/return spaces + 1;/return spaces * 2 + 1;/' "$live/edit/text/text.al"
al diff "$live/base/app/app.alproj" "$live/edit/app/app.alproj"
assert_exit 0
assert_field "$AL_OUT" result.base_ir_hash "$base"
assert_field "$AL_OUT" result.changed '["text::helper"]'
json_field "$AL_OUT" result.text | grep -qF 'fn text::helper(spaces: u64) -> u64 {' || e2e_fail "the derived patch lacks fn text::helper: $AL_OUT"
edited=$(json_field "$AL_OUT" result.ir_hash)
al apply "$E2E_ID" "$live/edit/app/app.alproj" --base "$base" --probation-ticks 0
assert_exit 0
al inspect "$E2E_ID"
assert_field "$AL_OUT" result.ir_hash "$edited"
assert_field "$AL_OUT" result.generation 2
kill -0 "$pid" 2>/dev/null || e2e_fail "host $pid is gone after the edit"
al call "$E2E_ID" line 2
assert_exit 0
assert_field "$AL_OUT" result.value 8
al state "$E2E_ID"
assert_field "$AL_OUT" result.value.tally.words 8
e2e_stop "$E2E_ID"
e2e_assert_clean
result live_diff changed='["text::helper"]' same_pid=true words_before=3 words_after=8

echo "PASS modules: 9 cases"
