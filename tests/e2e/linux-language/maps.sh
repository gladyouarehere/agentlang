#!/bin/sh
# Text-key maps and sets: collisions, growth, equality, removal and durable order.
: "${E2E_LIB:=$(cd "$(dirname "$0")/../lib" && pwd)}"
. "$E2E_LIB/common.sh"
e2e_init
root=$(cd "$E2E_LIB/../../.." && pwd)
program=$root/tests/conformance/maps/counter.alproj
store=$E2E_TMP/store

al check "$program"
assert_exit 0
e2e_start "$program" --paused --store "$store"
al tick census 1
assert_exit 0
al call census equal
assert_exit 0
assert_field "$AL_OUT" result.value true
al call census valid
assert_exit 0
assert_field "$AL_OUT" result.value true

save_counts() {
    al state census --path counts --limit 128
    assert_exit 0
    printf '%s' "$AL_OUT" | python3 -c '
import json, sys
value = json.load(sys.stdin)["result"]["value"]
words = "a q a café q café b c d e f g h i j k l m n o p r s t u".split() + ["", "\0"]
expected = {}
for word in words:
    expected[word] = expected.get(word, 0) + 1
if sys.argv[2] == "reinserted":
    expected["q"] = expected.pop("q")
entries = [(e["key"]["text"], e["value"]) for e in value["entries"]]
assert entries == list(expected.items()), entries
assert len(value["buckets"]) == 64, value["buckets"]
with open(sys.argv[1], "w", encoding="utf-8") as out:
    json.dump(value, out, ensure_ascii=False, sort_keys=True)
' "$1" "$2" || e2e_fail 'map contents or iteration order differ'
}

save_names() {
    al state census --path names --limit 128
    assert_exit 0
    printf '%s' "$AL_OUT" | python3 -c '
import json, sys
value = json.load(sys.stdin)["result"]["value"]
words = "a q a café q café b c d e f g h i j k l m n o p r s t u".split() + ["", "\0"]
expected = list(dict.fromkeys(words))
if sys.argv[2] == "reinserted":
    expected.remove("q")
    expected.append("q")
entries = [e["key"]["text"] for e in value["storage"]["entries"]]
assert entries == expected, entries
with open(sys.argv[1], "w", encoding="utf-8") as out:
    json.dump(value, out, ensure_ascii=False, sort_keys=True)
' "$1" "$2" || e2e_fail 'set contents or iteration order differ'
}

save_text_values() {
    al state census --path texts --limit 128
    assert_exit 0
    printf '%s' "$AL_OUT" | python3 -c '
import json, sys
value = json.load(sys.stdin)["result"]["value"]
entries = {e["key"]["text"]: e["value"]["text"] for e in value["entries"]}
assert entries["a"] == "changed", entries
assert all(v == k for k, v in entries.items() if k != "a"), entries
with open(sys.argv[1], "w", encoding="utf-8") as out:
    json.dump(value, out, ensure_ascii=False, sort_keys=True)
' "$1" || e2e_fail 'owned map values differ'
}

save_counts "$E2E_TMP/before.json" initial
save_names "$E2E_TMP/names-before.json" initial
save_text_values "$E2E_TMP/texts-before.json"
al checkpoint census
assert_exit 0
e2e_stop census
e2e_start census --store "$store" --restore --paused
save_counts "$E2E_TMP/restored.json" initial
cmp "$E2E_TMP/before.json" "$E2E_TMP/restored.json" || e2e_fail 'checkpoint changed the map'
save_names "$E2E_TMP/names-restored.json" initial
cmp "$E2E_TMP/names-before.json" "$E2E_TMP/names-restored.json" || e2e_fail 'checkpoint changed the set'
save_text_values "$E2E_TMP/texts-restored.json"
cmp "$E2E_TMP/texts-before.json" "$E2E_TMP/texts-restored.json" || e2e_fail 'checkpoint changed owned values'
al call census equal
assert_exit 0
assert_field "$AL_OUT" result.value true
al call census membership
assert_exit 0
assert_field "$AL_OUT" result.value true

al call census set_a 99
assert_exit 0
al call census equal_keys
assert_exit 0
assert_field "$AL_OUT" result.value true
al call census equal
assert_exit 0
assert_field "$AL_OUT" result.value false
al call census set_a 2
assert_exit 0

al call census remove_q
assert_exit 0
assert_field "$AL_OUT" result.value true
al call census equal
assert_exit 0
assert_field "$AL_OUT" result.value false
al call census valid
assert_exit 0
assert_field "$AL_OUT" result.value true
al call census add_other
assert_exit 0
assert_field "$AL_OUT" result.value true
al call census equal_keys
assert_exit 0
assert_field "$AL_OUT" result.value false
al call census equal_names
assert_exit 0
assert_field "$AL_OUT" result.value false
al call census remove_other
assert_exit 0
assert_field "$AL_OUT" result.value true
al call census reinsert_q
assert_exit 0
assert_field "$AL_OUT" result.value true
al call census equal
assert_exit 0
assert_field "$AL_OUT" result.value true
save_counts "$E2E_TMP/reinserted.json" reinserted
save_names "$E2E_TMP/names-reinserted.json" reinserted
al checkpoint census
assert_exit 0
e2e_stop census
e2e_start census --store "$store" --restore --paused
save_counts "$E2E_TMP/reinserted-restored.json" reinserted
cmp "$E2E_TMP/reinserted.json" "$E2E_TMP/reinserted-restored.json" || e2e_fail 'checkpoint changed the reinserted map'
save_names "$E2E_TMP/names-reinserted-restored.json" reinserted
cmp "$E2E_TMP/names-reinserted.json" "$E2E_TMP/names-reinserted-restored.json" || e2e_fail 'checkpoint changed the reinserted set'
al call census equal
assert_exit 0
assert_field "$AL_OUT" result.value true
al call census membership
assert_exit 0
assert_field "$AL_OUT" result.value true
e2e_stop census

# A failed growth in a live step must not leave the index detached from its entries.
e2e_start "$program" --paused --mem-limit 50000
al tick census 1
assert_exit 0
al tick census 1
assert_exit 4
assert_field "$AL_OUT" error.details.fault.trap TRAP_OOM
al call census valid
assert_exit 0
assert_field "$AL_OUT" result.value true
e2e_stop census
e2e_assert_clean
printf '%s\n' 'PASS maps: text keys, collisions, growth, equality, deletion, restart and OOM'
