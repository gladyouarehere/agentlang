#!/bin/sh
here=$(cd "$(dirname "$0")" && pwd) || exit 1
. "${E2E_LIB:-$here/../lib}/common.sh"
examples=$E2E_LIB/../../../examples

live_fingerprint() {
    for query in inspect state history; do
        al "$query" "$E2E_ID"; assert_exit 0
        printf '%s\n' "$AL_OUT"
    done
}

error_diagnostic() {
    printf '%s\n' "$AL_OUT" | python3 -c '
import json, sys
reply = json.load(sys.stdin)
print(json.dumps(next(d for d in reply["diagnostics"] if d["severity"] == "error")))
'
}

static_rejection() {
    for command in verify patch; do
        al "$command" "$E2E_ID" "$1"
        assert_exit 1
        assert_field "$AL_OUT" command "$command"
        assert_field "$AL_OUT" error.code "$2"
        case "$2" in
            E_PATCH_STALE_BASE)
                diagnostic=$(error_diagnostic) || e2e_fail 'missing stale-base diagnostic'
                assert_field "$diagnostic" details.expected "$live_hash"
                assert_field "$diagnostic" details.actual "$stale_base"
                ;;
            E_MISSING_FIELD)
                diagnostic=$(error_diagnostic) || e2e_fail 'missing inherited diagnostic'
                assert_field "$diagnostic" details.inherited true
                assert_field "$diagnostic" details.missing '["mass"]'
                assert_field "$diagnostic" span.file "<live:sim@$(printf '%.8s' "$live_hash")>"
                line=$(json_field "$diagnostic" span.line) || e2e_fail 'missing inherited line'
                case $(printf '%s\n' "$live_source" | sed -n "${line}p") in
                    *'return Particle {'*) ;;
                    *) e2e_fail "inherited diagnostic did not point to the running particle constructor" ;;
                esac
                ;;
        esac
        after=$(live_fingerprint) || exit 1
        [ "$after" = "$before" ] || e2e_fail "$command $1 ($2) changed the paused process: $after"
    done
}

proof_3() (
    e2e_init
    sim=$examples/live_sim
    e2e_start "$sim/sim.al" --paused --grant log
    e2e_template "$sim/patch_add_drag.al" "$E2E_TMP/stale.al" "$E2E_ID"
    al verify "$E2E_ID" "$E2E_TMP/stale.al"; assert_exit 0
    stale_base=$(json_field "$AL_OUT" result.base_ir_hash) || exit 1

    cat > "$E2E_TMP/add_entry.al" <<EOF
patch sim base #$stale_base {
    fn sim.particle_count(in w: World) -> usize { return arena_len(in w.particles); }
}
EOF
    al patch "$E2E_ID" "$E2E_TMP/add_entry.al" --probation-ticks 0; assert_exit 0
    world_hash=$(json_field "$AL_OUT" result.state_type_hash) || exit 1
    live_hash=$(json_field "$AL_OUT" result.ir_hash) || exit 1
    al source "$E2E_ID"; assert_exit 0
    live_source=$(json_field "$AL_OUT" result.text) || exit 1
    al tick "$E2E_ID" 1; assert_exit 0
    before=$(live_fingerprint) || exit 1
    static_rejection "$E2E_TMP/stale.al" E_PATCH_STALE_BASE

    e2e_template "$sim/patch_add_drag.al" "$E2E_TMP/drag.al" "$E2E_ID"
    al verify "$E2E_ID" "$E2E_TMP/drag.al"; assert_exit 0
    sed "s/migrate Particle#[0-9a-f]*/migrate Particle#$world_hash/" \
        "$E2E_TMP/drag.al" > "$E2E_TMP/wrong_migrate.al" || exit 1
    static_rejection "$E2E_TMP/wrong_migrate.al" E_PATCH_HASH_MISMATCH
    for fixture in \
        missing_migrate:E_PATCH_MISSING_MIGRATE \
        alias:E_ALIAS_CONFLICT \
        move:E_USE_AFTER_MOVE \
        caps:E_PATCH_CAP_ESCALATION \
        extern:E_EXTERN_UNKNOWN \
        inherited:E_MISSING_FIELD
    do
        name=${fixture%:*}
        e2e_template "$sim/patch_bad_static_$name.al" "$E2E_TMP/$name.al" "$E2E_ID"
        static_rejection "$E2E_TMP/$name.al" "${fixture#*:}"
    done

    e2e_stop "$E2E_ID"
    e2e_assert_clean
)

assert_counter() {
    al inspect "$E2E_ID" --brief; assert_exit 0
    assert_field "$AL_OUT" result.generation "$1"
    assert_field "$AL_OUT" result.ir_hash "$2"
    assert_field "$AL_OUT" result.status paused
    assert_field "$AL_OUT" result.tick "$4"
    al state "$E2E_ID"; assert_exit 0
    assert_field "$AL_OUT" result.type_hash "$state_hash"
    assert_field "$AL_OUT" result.value "{\"count\": $3, \"step_size\": 1}"
}

assert_commit() {
    assert_exit 0
    assert_field "$AL_OUT" result.old_gen 1
    assert_field "$AL_OUT" result.new_gen "$1"
    assert_field "$AL_OUT" result.base_ir_hash "$base"
    assert_field "$AL_OUT" result.ir_hash "$2"
    assert_field "$AL_OUT" result.migrated false
    assert_field "$AL_OUT" result.probation_ticks 0
}

assert_history() {
    al history "$E2E_ID"; assert_exit 0
    entries=$(printf '%s\n' "$AL_OUT" | python3 -c '
import json, sys
for e in json.load(sys.stdin)["result"]["entries"]:
    print(e["kind"], e["status"], e["gen"], e["parent_gen"], e["ir_hash"], e.get("error", "-"), e["note"] or "-")
') || e2e_fail 'cannot read history'
    expected=$(printf '%s\n' "$@")
    [ "$entries" = "$expected" ] || e2e_fail "$label history: expected\n$expected\ngot\n$entries"
}

verified_hash() {
    al verify "$E2E_ID" "$1"; assert_exit 0
    assert_field "$AL_OUT" result.base_ir_hash "$base"
    json_field "$AL_OUT" result.ir_hash
}

launch_racers() {
    # Both processes wait on EOF before starting the CLI. Keep replies separate by writer.
    race_replies=$(python3 - "$AGENTLANG" "$E2E_ID" <<'PY'
import json, os, pathlib, subprocess, sys

agentlang, target = sys.argv[1:]
directory = pathlib.Path(os.environ["E2E_TMP"])
start, release = os.pipe()
writers = {}
try:
    for name in ("a", "b"):
        writers[name] = subprocess.Popen([
            "sh", "-c", 'read -r _; exec "$@"', "writer",
            agentlang, "--json", "patch", target, str(directory / f"{name}.al"),
            "--probation-ticks", "0", "--note", name,
        ], stdin=start, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    os.close(release)
    release = None
    replies = {}
    for name, process in writers.items():
        out, err = process.communicate(timeout=20)
        replies[name] = {"rc": process.returncode, "out": json.loads(out), "err": err}
    print(json.dumps(replies))
finally:
    os.close(start)
    if release is not None:
        os.close(release)
    for process in writers.values():
        if process.poll() is None:
            process.kill()
        process.wait()
PY
    ) || e2e_fail 'could not collect concurrent writer replies'
}

read_racer() {
    AL_OUT=$(json_field "$race_replies" "$1.out") || exit 1
    AL_ERR=$(json_field "$race_replies" "$1.err") || exit 1
    AL_RC=$(json_field "$race_replies" "$1.rc") || exit 1
}

assert_local_stale() {
    assert_exit 1
    assert_field "$AL_OUT" error.code E_PATCH_STALE_BASE
    diagnostic=$(error_diagnostic) || e2e_fail 'missing stale-base diagnostic'
    assert_field "$diagnostic" details.expected "$1"
    assert_field "$diagnostic" details.actual "$base"
}

writer_schedule() (
    label=$1/$2
    e2e_init
    # Include CLI scratch in the case's cleanup even if a writer times out.
    export TMPDIR=$E2E_TMP
    e2e_start "$examples/counter/counter.al" --paused
    al inspect "$E2E_ID" --brief; assert_exit 0
    base=$(json_field "$AL_OUT" result.ir_hash) || exit 1
    state_hash=$(json_field "$AL_OUT" result.state_type_hash) || exit 1
    assert_counter 1 "$base" 41 0

    case "$1" in
        valid) a_template=$here/rejects/patch_add_three.al ;;
        migration)
            a_template=$E2E_LIB/../counter/fixtures/patch_migrate_trap.al
            probation=0 error=E_MIGRATION_TRAP phase=migrate trap_name=TRAP_INT_OVERFLOW
            rolled_back=false attempt_status=rejected attempt_gen=None next_gen=2
            ;;
        probation)
            a_template=$E2E_LIB/../counter/fixtures/patch_write999_trap.al
            probation=1 error=E_PROBATION_TRAP phase=probation trap_name=TRAP_ASSERT
            rolled_back=true attempt_status=rolled_back attempt_gen=2 next_gen=3
            ;;
    esac
    a=$E2E_TMP/a.al b=$E2E_TMP/b.al
    e2e_template "$a_template" "$a" "$E2E_ID"
    e2e_template "$examples/counter/patch_code_only.al" "$b" "$E2E_ID"
    a_hash=$(verified_hash "$a") || exit 1
    b_hash=$(verified_hash "$b") || exit 1
    [ "$a_hash" != "$b_hash" ] && [ "$a_hash" != "$base" ] && [ "$b_hash" != "$base" ] \
        || e2e_fail "$label: writers must prepare distinct, program-changing patches"
    start="start superseded 1 None $base - -"

    case "$2" in
        race)
            launch_racers
            read_racer a
            if [ "$AL_RC" -eq 0 ]; then
                winner=a loser=b active=$a_hash lost=$b_hash next_count=44
            else
                winner=b loser=a active=$b_hash lost=$a_hash next_count=43
            fi
            read_racer "$winner"
            assert_commit 2 "$active"
            read_racer "$loser"
            if [ "$AL_RC" -eq 4 ]; then
                assert_field "$AL_OUT" error.code E_PATCH_STALE_BASE
                assert_field "$AL_OUT" error.details.rolled_back false
                assert_field "$AL_OUT" error.details.active_ir_hash "$active"
                assert_field "$AL_OUT" error.details.base_ir_hash "$base"
                assert_field "$AL_OUT" error.details.ir_hash "$lost"
                assert_history "$start" "patch active 2 1 $active - $winner" \
                    "patch rejected None 2 $lost E_PATCH_STALE_BASE $loser"
            else
                assert_local_stale "$active"
                assert_history "$start" "patch active 2 1 $active - $winner"
            fi
            generation=2
            ;;
        a-first)
            # The first command's reply is the completion barrier before B submits.
            al patch "$E2E_ID" "$a" --snapshot full --probation-ticks "$probation" --note a
            assert_exit 4
            assert_field "$AL_OUT" error.code "$error"
            assert_field "$AL_OUT" error.details.rolled_back "$rolled_back"
            assert_field "$AL_OUT" error.details.ir_hash "$a_hash"
            assert_field "$AL_OUT" error.details.base_ir_hash "$base"
            assert_field "$AL_OUT" error.details.fault.phase "$phase"
            assert_field "$AL_OUT" error.details.fault.trap "$trap_name"
            assert_counter 1 "$base" 41 0

            al patch "$E2E_ID" "$b" --probation-ticks 0 --note b
            assert_commit "$next_gen" "$b_hash"
            assert_history "$start" "patch $attempt_status $attempt_gen 1 $a_hash $error a" \
                "patch active $next_gen 1 $b_hash - b"
            generation=$next_gen active=$b_hash next_count=43
            ;;
        b-first)
            # Same original A file, but B must have completed before A tries it.
            al patch "$E2E_ID" "$b" --probation-ticks 0 --note b
            assert_commit 2 "$b_hash"
            assert_counter 2 "$b_hash" 41 0
            al patch "$E2E_ID" "$a" --snapshot full --probation-ticks "$probation" --note a
            assert_local_stale "$b_hash"
            assert_history "$start" "patch active 2 1 $b_hash - b"
            generation=2 active=$b_hash next_count=43
            ;;
    esac

    assert_counter "$generation" "$active" 41 0
    al tick "$E2E_ID" 1; assert_exit 0
    assert_field "$AL_OUT" result.ticks_run 1
    assert_counter "$generation" "$active" "$next_count" 1
    e2e_stop "$E2E_ID"
    e2e_assert_clean
)

proof_6() {
    for schedule in valid:race migration:a-first probation:a-first migration:b-first probation:b-first; do
        writer_schedule "${schedule%:*}" "${schedule#*:}" || {
            rc=$?
            [ "$rc" -eq 77 ] || echo "FAIL Proof 6 schedule $schedule" >&2
            return "$rc"
        }
    done
}

run_proof() {
    "$1"
    rc=$?
    case $rc in
        0) echo "PASS $2" ;;
        77) : ;;
        *) echo "FAIL $2" >&2 ;;
    esac
    return "$rc"
}

status=0
run_proof proof_3 'Proof 3: static rejection' || status=$?
[ "$status" -ne 77 ] || exit 77
run_proof proof_6 'Proof 6: no lost updates' || {
    rc=$?
    [ "$status" -ne 0 ] || status=$rc
}
exit "$status"
