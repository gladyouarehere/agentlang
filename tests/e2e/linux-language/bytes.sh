#!/bin/sh
# Byte buffers in live state (DESIGN.md §10.6, §10.6.2, A62): a running program appends bytes,
# including zero, across capacity growth; the buffer is inspected, checkpointed, reopened and
# migrated; a failed migration and a failed allocation keep the complete old contents. Run from
# the repository root:
#
#   sh tests/e2e/linux-language/bytes.sh
#
# Each case prints one machine-readable line `{"case": NAME, ...}` on stdout.
#
#   grow                 300 ticks push i % 256 (zero at 0 and 256) through the capacity steps
#                        16 ... 512, an `exec` call appends three zeros; `state` shows the exact
#                        lowercase hex, paginates by bytes, `eval` and `call` read single bytes
#   bounds               an out-of-range read in an `eval` call is E_EVAL_TRAP with TRAP_INDEX_OOB at
#                        its source site; nothing changes
#   checkpoint_reopen    the ALSTATE1 payload is u32 len + the exact bytes (independent decoder);
#                        stop, `--restore`: the same generation and the identical buffer
#   migrate              a patch adds a field; `..old` copies the buffer, a loop over `in old.data`
#                        computes the new field; the migrated state survives stop and `--restore`
#   failed_migration     a migration copies every byte, then reads past the end: E_MIGRATION_TRAP,
#                        not rolled back, generation and the complete buffer unchanged
#   oom_park             under --mem-limit a tick that cannot grow the buffer traps TRAP_OOM; the
#                        cell parks with the buffer at its last successful length and contents
#   types                Bytes is owned: `eval state.data` is E_EVAL_RESULT_NOT_COPY, a Bytes
#                        argument E_CALL_ARG_UNSUPPORTED, Arena<Bytes> E_ARENA_ELEM_NOT_COPY; the
#                        canonical IR node and manifest layout; `fmt --check` round trip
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

# expected_hex N [EXTRA...]: lowercase hex of the bytes i % 256 for i in 0..N, then EXTRA bytes.
expected_hex() {
    python3 -c '
import sys
n = int(sys.argv[1])
data = bytes(i % 256 for i in range(n)) + bytes(int(x) for x in sys.argv[2:])
print(data.hex())
' "$@"
}

# full_state TARGET: the complete state value (every byte, no pagination), as JSON.
full_state() {
    al state "$1" --limit 100000
    assert_exit 0
    assert_field "$AL_OUT" result.truncated false
    json_field "$AL_OUT" result.value
}

prog=$E2E_TMP/log.al
cat >"$prog" <<'AL'
/// A growing binary log: one byte per tick.
struct Log {
    data: Bytes,
    ticks: u64,
}

cell log {
    state: Log;
    caps: [];
}

fn log.init() -> Log {
    let mut b = bytes_new();
    bytes_push(inout b, 0);
    return Log { data: move b, ticks: 0 };
}

fn log.step(inout s: Log, dt: f64) -> void {
    s.ticks += 1;
    bytes_push(inout s.data, truncate<u8>(s.ticks));
}

fn log.append(inout s: Log, v: u8, n: u64) -> usize {
    for i in 0..n {
        bytes_push(inout s.data, v);
    }
    return bytes_len(in s.data);
}

fn log.at(in s: Log, i: usize) -> u8 {
    return bytes_get(in s.data, i);
}

fn log.count(in s: Log, in other: Bytes) -> usize {
    return bytes_len(in other);
}
AL
store=$E2E_TMP/store

# ---- grow --------------------------------------------------------------------------------------
e2e_start "$prog" --paused --store "$store"
al tick log 300
assert_exit 0
assert_field "$AL_OUT" result.tick 300
al call log append 0 3
assert_exit 0
assert_field "$AL_OUT" result.value 304
want=$(expected_hex 301 0 0 0)
value=$(full_state log)
json_eval "$value" "v['data'] == {'len': 304, 'hex': '$want'} and v['ticks'] == 300"
# The first container takes the page; offsets and limits count bytes (§8.7).
al state log
assert_exit 0
json_eval "$AL_OUT" "v['result']['total'] == 304 and v['result']['truncated'] is True and v['result']['value']['data']['hex'] == '$(expected_hex 64)'"
al state log --path data --offset 254 --limit 4
assert_exit 0
json_eval "$AL_OUT" "v['result']['type'] == 'Bytes' and v['result']['value'] == {'len': 304, 'hex': 'feff0001'} and v['result']['total'] == 304"
al eval log 'bytes_get(in state.data, 256)'
assert_exit 0
assert_field "$AL_OUT" result.value 0
al eval log 'bytes_len(in state.data)'
assert_exit 0
assert_field "$AL_OUT" result.value 304
al call log at 255
assert_exit 0
assert_field "$AL_OUT" result.value 255
result grow len=304 zero_at='[0, 256, 301, 302, 303]' hex_bytes=304 page='"feff0001"'

# ---- bounds ------------------------------------------------------------------------------------
al call log at 304
[ "$AL_RC" -ne 0 ] || e2e_fail "reading index 304 of 304 bytes succeeded: $AL_OUT"
assert_field "$AL_OUT" error.code E_EVAL_TRAP
assert_field "$AL_OUT" error.details.fault.trap TRAP_INDEX_OOB
assert_field "$AL_OUT" error.details.fault.expr 'bytes_get(in s.data, i)'
[ "$(full_state log)" = "$value" ] || e2e_fail "a failed read changed the state"
result bounds code='"E_EVAL_TRAP"' trap='"TRAP_INDEX_OOB"' state_unchanged=true

# ---- checkpoint_reopen -------------------------------------------------------------------------
al checkpoint log
assert_exit 0
checkpoint=$(json_field "$AL_OUT" result.path)
python3 -c '
import struct, sys
data = open(sys.argv[1], "rb").read()
assert data[:8] == b"ALSTATE1", "magic"
n = struct.unpack_from("<H", data, 8)[0]
pos = 10 + n + 24 + 128
m = struct.unpack_from("<Q", data, pos)[0]
payload = data[pos + 8:pos + 8 + m]
assert len(data) == pos + 8 + m + 4, "trailer"
length = struct.unpack_from("<I", payload, 0)[0]
expect = bytes(i % 256 for i in range(301)) + bytes(3)
assert length == 304 and payload[4:4 + length] == expect, "buffer bytes"
assert struct.unpack_from("<Q", payload, 4 + length)[0] == 300 and m == 4 + length + 8, "ticks"
' "$checkpoint" || e2e_fail "the checkpoint does not hold the buffer as u32 len + bytes"
al inspect log --brief
assert_exit 0
gen=$(json_field "$AL_OUT" result.generation)
e2e_stop log
e2e_start log --store "$store" --restore --paused
al inspect log --brief
assert_exit 0
assert_field "$AL_OUT" result.generation "$gen"
[ "$(full_state log)" = "$value" ] || e2e_fail "the reopened buffer differs: $(full_state log)"
result checkpoint_reopen payload='"u32 len + bytes"' restored_len=304 identical=true

# ---- migrate -----------------------------------------------------------------------------------
cat >"$E2E_TMP/sum.tmpl.al" <<'AL'
patch log base #{{ir_hash}} {
    struct Log {
        data: Bytes,
        ticks: u64,
        sum: u64,
    }

    fn log.init() -> Log {
        return Log { data: bytes_new(), ticks: 0, sum: 0 };
    }

    migrate Log#{{type_hash:Log}} -> Log (old) {
        let mut total: u64 = 0;
        for i in 0..bytes_len(in old.data) {
            total += cast<u64>(bytes_get(in old.data, i));
        }
        return Log { sum: total, ..old };
    }
}
AL
e2e_template "$E2E_TMP/sum.tmpl.al" "$E2E_TMP/sum.al" log
al patch log "$E2E_TMP/sum.al" --probation-ticks 0
assert_exit 0
sum=$(python3 -c 'print(sum(i % 256 for i in range(301)))')
migrated=$(full_state log)
json_eval "$migrated" "v['data'] == {'len': 304, 'hex': '$want'} and v['ticks'] == 300 and v['sum'] == $sum"
e2e_stop log
e2e_start log --store "$store" --restore --paused
[ "$(full_state log)" = "$migrated" ] || e2e_fail "the migrated buffer did not survive a restart"
result migrate sum="$sum" copied_len=304 survives_restart=true

# ---- failed_migration --------------------------------------------------------------------------
cat >"$E2E_TMP/broken.tmpl.al" <<'AL'
patch log base #{{ir_hash}} {
    migrate Log#{{type_hash:Log}} -> Log (old) {
        let mut copy = bytes_new();
        let n = bytes_len(in old.data);
        for i in 0..n {
            bytes_push(inout copy, bytes_get(in old.data, i));
        }
        bytes_push(inout copy, bytes_get(in old.data, n));
        return Log { data: move copy, ticks: old.ticks, sum: old.sum };
    }
}
AL
e2e_template "$E2E_TMP/broken.tmpl.al" "$E2E_TMP/broken.al" log
al inspect log --brief
assert_exit 0
gen=$(json_field "$AL_OUT" result.generation)
al patch log "$E2E_TMP/broken.al" --probation-ticks 0
[ "$AL_RC" -ne 0 ] || e2e_fail "the trapping migration was applied: $AL_OUT"
assert_field "$AL_OUT" error.code E_MIGRATION_TRAP
assert_field "$AL_OUT" error.details.rolled_back false
assert_field "$AL_OUT" error.details.fault.trap TRAP_INDEX_OOB
assert_field "$AL_OUT" error.details.fault.phase migrate
al inspect log --brief
assert_exit 0
assert_field "$AL_OUT" result.generation "$gen"
[ "$(full_state log)" = "$migrated" ] || e2e_fail "a failed migration changed the buffer: $(full_state log)"
al tick log 1
assert_exit 0
after=$(full_state log)
json_eval "$after" "v['data']['len'] == 305 and v['data']['hex'] == '$want' + '2d'"
result failed_migration code='"E_MIGRATION_TRAP"' rolled_back=false old_len=304 continues=true
e2e_stop log

# ---- oom_park ----------------------------------------------------------------------------------
cat >"$E2E_TMP/burst.al" <<'AL'
struct Burst {
    data: Bytes,
}

cell burst {
    state: Burst;
    caps: [];
}

fn burst.init() -> Burst {
    return Burst { data: bytes_new() };
}

fn burst.step(inout s: Burst, dt: f64) -> void {
    for i in 0..1000u64 {
        bytes_push(inout s.data, truncate<u8>(bytes_len(in s.data) % 251));
    }
}
AL
e2e_start "$E2E_TMP/burst.al" --paused --mem-limit 20000
al tick burst 20
al inspect burst --brief
assert_exit 0
assert_field "$AL_OUT" result.status parked
assert_field "$AL_OUT" result.last_fault.trap TRAP_OOM
assert_field "$AL_OUT" result.tick 16
parked=$(full_state burst)
oom_hex=$(python3 -c 'print(bytes(i % 251 for i in range(16384)).hex())')
json_eval "$parked" "v['data'] == {'len': 16384, 'hex': '$oom_hex'}"
result oom_park trap='"TRAP_OOM"' status='"parked"' kept_len=16384 limit=20000
e2e_stop burst

# ---- types -------------------------------------------------------------------------------------
e2e_start "$prog" --paused
al eval log 'state.data'
assert_exit 1
assert_field "$AL_OUT" error.code E_EVAL_RESULT_NOT_COPY
al call log count '"00"'
[ "$AL_RC" -ne 0 ] || e2e_fail "a Bytes argument was accepted: $AL_OUT"
assert_field "$AL_OUT" error.code E_CALL_ARG_UNSUPPORTED
e2e_stop log
cat >"$E2E_TMP/pool.al" <<'AL'
struct Pool {
    blobs: Arena<Bytes>,
}

cell pool {
    state: Pool;
    caps: [];
}

fn pool.init() -> Pool {
    return Pool { blobs: arena_new() };
}

fn pool.step(inout s: Pool, dt: f64) -> void {
}
AL
al check "$E2E_TMP/pool.al"
assert_exit 1
json_eval "$AL_OUT" "[(d['code'], d['span']['line'], d['span']['col']) for d in v['diagnostics'] if d['severity'] == 'error'][0] == ('E_ARENA_ELEM_NOT_COPY', 2, 18)"
al fmt "$prog" --check
assert_exit 0
"$AGENTLANG" ir "$prog" >"$E2E_TMP/ir.json" 2>"$E2E_TMP/ir.err" || e2e_fail "ir: $(cat "$E2E_TMP/ir.err")"
grep -q '"type_kind":"bytes"' "$E2E_TMP/ir.json" || e2e_fail "no bytes type node in the IR"
al build "$prog" -o "$E2E_TMP/log.albundle"
assert_exit 0
json_eval "$(cat "$E2E_TMP/log.albundle/manifest.json")" "[t for t in v['types'].values() if t['name'] == 'Bytes'] == [{'name': 'Bytes', 'kind': 'bytes', 'copy': False, 'size': 16, 'align': 8}]"
result types eval='"E_EVAL_RESULT_NOT_COPY"' call='"E_CALL_ARG_UNSUPPORTED"' arena='"E_ARENA_ELEM_NOT_COPY"' layout='{"kind": "bytes", "size": 16, "align": 8}'
e2e_assert_clean
