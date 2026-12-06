#!/bin/sh
# One library serves both a run-once CLI and a live cell. Only its public handlers register.
: "${E2E_LIB:=$(cd "$(dirname "$0")/../lib" && pwd)}"
. "$E2E_LIB/common.sh"
e2e_init
work=$E2E_TMP/app
fixture=$E2E_LIB/../../conformance/meta
cp -R "$fixture" "$work" || e2e_fail copy
lib=$work/ops/handlers.al
manifest=$work/ops/ops.alproj
cli=$work/cli.alproj
live=$work/live.alproj
printf '%s\n' '{"format":"agentlang.project/v2","sources":["live.al"],"libraries":["ops/ops.alproj"]}' >"$live"
cat >"$work/live.al" <<'AL'
import ops;
struct Calls { count: u64 }
cell cli { state: Calls; caps: [args, stdout]; }
fn cli.init() -> Calls { return Calls { count: 0 }; }
fn cli.step(inout s: Calls, dt: f64) -> void {}
fn cli.run(inout s: Calls) caps [args, stdout] -> u8 {
    s.count += 1;
    let word = arg(0);
    match ops::dispatch(in word) {
        Some(status) => { return status; },
        None => { return 64; },
    }
}
AL
status() {
    want=$1; shift
    al run "$cli" -- "$@"
    assert_exit "$want"
    assert_field "$AL_OUT" result.exit_status "$want"
}
# Empty set, then one real command. A same-length private helper must stay inaccessible.
printf 'fn hide() -> u8 { return 7; }\n' >"$lib"
status 64 hide
cp "$fixture/ops/handlers.al" "$lib" || e2e_fail copy
status 7 ping
[ "$AL_ERR" = pong ] || e2e_fail "ping output: $AL_ERR"
status 64 hide
status 64 pin
status 64 Ping
status 64 ''
status 64 "$(printf '\377ing')"

al run "$live" --paused --detach -- pong
assert_exit 0
E2E_ID=$(json_field "$AL_OUT" result.id)
al inspect "$E2E_ID"
assert_exit 0
base=$(json_field "$AL_OUT" result.ir_hash)
al call "$E2E_ID" run
assert_exit 0
assert_field "$AL_OUT" result.value 64

# Add just a definition. The existing CLI and the running cell now dispatch the new name.
printf 'pub fn pong() -> u8 { return 23; }\n' >>"$lib"
status 23 pong
al check "$cli"
assert_exit 0
hash=$(json_field "$AL_OUT" result.ir_hash)
cp -R "$work" "$E2E_TMP/copy" || e2e_fail copy
al check "$E2E_TMP/copy/cli.alproj"
assert_exit 0
assert_field "$AL_OUT" result.ir_hash "$hash"
al pack "$cli"
assert_exit 0
json_field "$AL_OUT" result.text >"$E2E_TMP/packed.al" || e2e_fail pack
al check "$E2E_TMP/packed.al"
assert_exit 0
assert_field "$AL_OUT" result.ir_hash "$hash"
al apply "$E2E_ID" "$live" --base "$base" --probation-ticks 0
assert_exit 0
al inspect "$E2E_ID"
assert_exit 0
assert_field "$AL_OUT" result.generation 2
edited=$(json_field "$AL_OUT" result.ir_hash)
al call "$E2E_ID" run
assert_exit 0
assert_field "$AL_OUT" result.value 23
al state "$E2E_ID"
assert_exit 0
assert_field "$AL_OUT" result.value.count 2

# A rejected edit leaves the previous registration and state usable.
printf 'pub fn bad(n: u8) -> u8 { return n; }\n' >>"$lib"
al apply "$E2E_ID" "$live" --base "$edited" --probation-ticks 0
assert_exit 1
assert_field "$AL_OUT" diagnostics.0.code E_MODULE_ITEM
assert_field "$AL_OUT" diagnostics.0.span.line 4
assert_field "$AL_OUT" diagnostics.0.span.col 8
case $(json_field "$AL_OUT" diagnostics.0.span.file) in */ops/handlers.al) ;; *) e2e_fail "wrong source: $AL_OUT" ;; esac
assert_field "$AL_OUT" diagnostics.0.details.name bad
al call "$E2E_ID" run
assert_exit 0
assert_field "$AL_OUT" result.value 23
e2e_stop "$E2E_ID"
e2e_assert_clean

printf 'pub fn bad() -> bool { return true; }\n' >"$lib"
al check "$cli"
assert_exit 1
assert_field "$AL_OUT" diagnostics.0.code E_MODULE_ITEM
printf 'fn dispatch() -> u8 { return 1; }\n' >"$lib"
al check "$cli"
assert_exit 1
assert_field "$AL_OUT" diagnostics.0.details.name dispatch
printf 'pub fn noisy() -> u8 { println("no"); return 0; }\n' >"$lib"
al check "$cli"
assert_exit 1
assert_field "$AL_OUT" diagnostics.0.code E_CAP_MISSING
printf 'pub fn noisy() caps [stdout] -> u8 { println("no"); return 0; }\n' >"$lib"
al run "$cli" --grant args -- noisy
assert_exit 4
assert_field "$AL_OUT" error.code E_CAP_NOT_GRANTED
printf '%s\n' '{"format":"agentlang.project/v2","sources":["cli.al"],"commands":true}' >"$cli"
al check "$cli"
assert_exit 2
assert_field "$AL_OUT" error.details.reason schema
printf '%s\n' '{"format":"agentlang.project/v2","name":"ops","commands":null,"sources":["handlers.al"]}' >"$manifest"
al check "$live"
assert_exit 2
assert_field "$AL_OUT" error.details.reason schema
printf 'PASS meta: CLI, live registration, rejection, grants and reproducible IR %s\n' "$hash"
