#!/bin/sh
. "$E2E_LIB/common.sh"
e2e_init
sim=$E2E_LIB/../../../examples/live_sim
e2e_start "$sim/sim.al" --paused --grant log

leader='state.particles[state.leader]'
follower='state.particles[unwrap(state.follower)]'
expect_true() {
    al eval "$E2E_ID" "$1"; assert_exit 0
    assert_field "$AL_OUT" result.value true
}

al tick "$E2E_ID" 1; assert_exit 0
expect_true "$leader.position == 14.0f32 && $follower.position == 2.0f32"
al state "$E2E_ID"; assert_exit 0
old_state=$AL_OUT

e2e_template "$sim/patch_add_drag.al" "$E2E_TMP/drag.al" "$E2E_ID"
al patch "$E2E_ID" "$E2E_TMP/drag.al" --probation-ticks 0; assert_exit 0
assert_field "$AL_OUT" result.migrated true
al state "$E2E_ID"; assert_exit 0
for field in leader follower; do
    assert_field "$AL_OUT" "result.value.$field" "$(json_field "$old_state" "result.value.$field")"
done
expect_true "$leader.position == 14.0f32 && $leader.drag == 0.5f32 && $leader.energy == 8.0f32"
expect_true "$follower.position == 2.0f32 && $follower.drag == 0.5f32 && $follower.energy == 2.0f32"
al tick "$E2E_ID" 1; assert_exit 0
expect_true "$leader.position == 16.0f32 && $leader.energy == 2.0f32 && $follower.position == 3.0f32 && $follower.energy == 0.5f32"
echo 'PASS proof 2: both stored handles still resolve to their particles after element migration'

al state "$E2E_ID"; assert_exit 0
snapshot=$(json_field "$AL_OUT" result.value) || e2e_fail 'missing state'
e2e_template "$sim/patch_bad_speed.al" "$E2E_TMP/bad.al" "$E2E_ID"
al patch "$E2E_ID" "$E2E_TMP/bad.al"; assert_exit 4
assert_field "$AL_OUT" error.code E_INVARIANT_VIOLATION
assert_field "$AL_OUT" error.details.rolled_back true
al state "$E2E_ID"; assert_exit 0
assert_field "$AL_OUT" result.value "$snapshot"
al tick "$E2E_ID" 1; assert_exit 0
expect_true "$leader.position == 17.0f32 && $follower.position == 3.5f32"
echo 'PASS live_sim: failed probation restores state and motion'
e2e_stop "$E2E_ID"
e2e_assert_clean
