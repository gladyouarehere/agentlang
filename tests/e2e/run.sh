#!/bin/sh
# Runs every sub-suite tests/e2e/*/run.sh in name order, one result line each, and fails if any
# sub-suite failed. A sub-suite that exits 77 is reported as skipped (with its last stderr line).
#
#   E2E_SUITES_DIR  directory holding the sub-suites (default: this directory)
#   AGENTLANG       the agentlang binary (default: compiler/target/debug/agentlang)
#   AGENTLANG_HOST  the host binary the CLI starts (make asan points it at the sanitizer build)
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
suites=${E2E_SUITES_DIR:-$here}
: "${AGENTLANG:=$root/compiler/target/debug/agentlang}"
case $AGENTLANG in /*) ;; *) AGENTLANG=$(pwd)/$AGENTLANG ;; esac
if [ -n "${AGENTLANG_HOST:-}" ]; then
    case $AGENTLANG_HOST in /*) ;; *) AGENTLANG_HOST=$(pwd)/$AGENTLANG_HOST ;; esac
    export AGENTLANG_HOST
fi
export AGENTLANG E2E_LIB="$here/lib"
if [ ! -x "$AGENTLANG" ]; then
    echo "e2e: $AGENTLANG is not built (run make build-compiler)" >&2
    exit 1
fi

passed=0 failed=0 skipped=0
for script in "$suites"/*/run.sh; do
    [ -f "$script" ] || continue
    dir=$(dirname "$script")
    name=$(basename "$dir")
    [ "$name" = lib ] && continue
    log=$(mktemp)
    (cd "$dir" && sh ./run.sh) >"$log" 2>&1
    status=$?
    if [ "$status" -eq 0 ]; then
        grep -i '^PASS proof ' "$log" || :
        echo "PASS $name"
        passed=$((passed + 1))
    elif [ "$status" -eq 77 ]; then
        echo "SKIP $name ($(tail -n 1 "$log"))"
        skipped=$((skipped + 1))
    else
        echo "FAIL $name (exit $status)"
        sed 's/^/    /' "$log"
        failed=$((failed + 1))
    fi
    rm -f "$log"
done
echo "e2e: $passed passed, $failed failed, $skipped skipped"
[ "$failed" -eq 0 ]
