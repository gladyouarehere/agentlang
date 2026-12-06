#!/bin/sh
# Run from the repository root: sh tests/e2e/linux-language/resources.sh
. "${E2E_LIB:=$(cd "$(dirname "$0")/../lib" && pwd)}/common.sh"
[ "$(uname -s)" = Linux ] || e2e_skip 'eventfd requires Linux'
e2e_init

prog=$E2E_TMP/events.al
store=$E2E_TMP/store
cat >"$prog" <<'AL'
struct EventCounter { unused: u8 }

extern "C" fn al_event_open() caps [event] -> Handle<EventCounter>;
extern "C" fn al_event_add(h: Handle<EventCounter>, n: u64) caps [event] -> i64;
extern "C" fn al_event_take(h: Handle<EventCounter>) caps [event] -> i64;
extern "C" fn al_event_close(h: Handle<EventCounter>) caps [event] -> bool;

struct EventState {
    live: Handle<EventCounter>,
    alias: Handle<EventCounter>,
    seen: i64,
}

cell events {
    state: EventState;
    caps: [event];
}

fn events.init() caps [event] -> EventState {
    let h = al_event_open();
    return EventState { live: h, alias: h, seen: 0 };
}

fn events.step(inout s: EventState, dt: f64) -> void {}

fn events.add(in s: EventState, n: u64) caps [event] -> i64 {
    return al_event_add(s.live, n);
}

fn events.take(in s: EventState) caps [event] -> i64 {
    return al_event_take(s.live);
}

fn events.close(in s: EventState) caps [event] -> bool {
    return al_event_close(s.live);
}

fn events.reopen(inout s: EventState) caps [event] -> i64 {
    s.live = al_event_open();
    return al_event_take(s.live);
}

fn events.reject_alias(in s: EventState) caps [event] -> bool {
    return al_event_add(s.alias, 99) == -9 && al_event_take(s.alias) == -9 && !al_event_close(s.alias);
}
AL

call_expect() {
    expected=$1
    shift
    al call "$E2E_ID" "$@"
    assert_exit 0
    assert_field "$AL_OUT" result.value "$expected"
}

patch_template() {
    e2e_template "$E2E_TMP/template.al" "$E2E_TMP/patch.al" "$E2E_ID"
    al patch "$E2E_ID" "$E2E_TMP/patch.al" --snapshot full --probation-ticks "$1"
}

read_state() {
    al state "$E2E_ID"
    assert_exit 0
}

e2e_start "$prog" --paused --store "$store" --grant event
read_state
original=$(json_field "$AL_OUT" result.value.live) || e2e_fail 'missing initial handle'
slot=$(json_field "$original" index) || e2e_fail 'missing initial slot'
gen=$(json_field "$original" gen) || e2e_fail 'missing initial generation'
call_expect 0 add 17

# A successful code-only edit consumes the counter already queued in the kernel.
cat >"$E2E_TMP/template.al" <<'AL'
patch events base #{{ir_hash}} {
    fn events.step(inout s: EventState, dt: f64) caps [event] -> void {
        s.seen = al_event_take(s.live);
    }
}
AL
patch_template 0
assert_exit 0
assert_field "$AL_OUT" result.migrated false
al tick "$E2E_ID" 1
assert_exit 0
read_state
assert_field "$AL_OUT" result.value.seen 17
assert_field "$AL_OUT" result.value.live "$original"

# A layout-changing migration really runs, then traps on the old state's value.
call_expect 0 add 23
cat >"$E2E_TMP/template.al" <<'AL'
patch events base #{{ir_hash}} {
    struct EventState {
        live: Handle<EventCounter>,
        alias: Handle<EventCounter>,
        seen: i64,
        extra: i64,
    }

    migrate EventState#{{type_hash:EventState}} -> EventState (old) {
        return EventState { extra: old.seen + 9223372036854775807, ..old };
    }

    fn events.init() caps [event] -> EventState {
        let h = al_event_open();
        return EventState { live: h, alias: h, seen: 0, extra: 0 };
    }
}
AL
patch_template 0
assert_exit 4
assert_field "$AL_OUT" error.code E_MIGRATION_TRAP
assert_field "$AL_OUT" error.details.fault.phase migrate
assert_field "$AL_OUT" error.details.fault.trap TRAP_INT_OVERFLOW
read_state
assert_field "$AL_OUT" result.value.live "$original"
call_expect 23 take

# The trial writes the parent counter, closes it, opens another and then traps.
cat >"$E2E_TMP/template.al" <<'AL'
patch events base #{{ir_hash}} {
    fn events.step(inout s: EventState, dt: f64) caps [event] -> void {
        assert al_event_add(s.live, 31) == 0;
        assert al_event_close(s.live);
        s.live = al_event_open();
        assert al_event_take(s.live) == -11;
        assert s.seen == 0;
    }
}
AL
patch_template 1
assert_exit 4
assert_field "$AL_OUT" error.code E_PROBATION_TRAP
assert_field "$AL_OUT" error.details.rolled_back true
assert_field "$AL_OUT" error.details.fault.expr 'assert s.seen == 0'
read_state
assert_field "$AL_OUT" result.value.live "$original"
call_expect 31 take
call_expect 0 add 5
call_expect 5 take

# Separate close and open calls allow the host to reuse the committed free slot.
call_expect true close
call_expect -11 reopen
read_state
assert_field "$AL_OUT" result.value.live.index "$slot"
new_gen=$(json_field "$AL_OUT" result.value.live.gen) || e2e_fail 'missing replacement generation'
[ "$new_gen" != "$gen" ] || e2e_fail 'reused slot kept its old generation'
call_expect 0 add 7
call_expect true reject_alias
call_expect 7 take

# Both the live token and the old alias are revoked, not replayed into the new host.
call_expect 0 add 41
al checkpoint "$E2E_ID"
assert_exit 0
e2e_stop "$E2E_ID"
e2e_start events --paused --store "$store" --restore --grant event
assert_field "$AL_OUT" result.store.restored true
read_state
assert_field "$AL_OUT" result.value.seen 17
for field in live alias; do
    assert_field "$AL_OUT" "result.value.$field.index" 0
    assert_field "$AL_OUT" "result.value.$field.gen" 0
done
call_expect -9 take
call_expect -11 reopen
call_expect 0 add 13
call_expect true reject_alias
call_expect 13 take

e2e_stop "$E2E_ID"
e2e_assert_clean
echo 'PASS resources: live edit, migration trap, probation rollback, slot reuse, cold reacquisition'
