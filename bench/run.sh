#!/bin/sh
# Benchmark suite (tk-fe5ae0): steady-state overhead, guard cost, patch latency, pause time,
# snapshot clone, eval and checkpoint cost. See bench/README.md.
#
#   bench/run.sh [--quick] [--json]
#
#   --quick   small run (under 60 s once built) used by `make test`; fails only on errors
#   --json    print one JSON document instead of the table
#
#   AGENTLANG       the agentlang binary (default: compiler/target/debug/agentlang)
#   AGENTLANG_HOST  the host binary (default: runtime/build/agentlang-host)
#   BENCH_BUILD     private build directory (default: build/bench, gitignored)
#   CARGO           cargo (default: cargo)
#
# Timings never fail the run: only build errors, run errors and wrong results do.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/.." && pwd)

quick=0 json=0
for arg in "$@"; do
    case $arg in
        --quick) quick=1 ;;
        --json) json=1 ;;
        *) echo "usage: bench/run.sh [--quick] [--json]" >&2; exit 2 ;;
    esac
done

: "${AGENTLANG:=$root/compiler/target/debug/agentlang}"
: "${AGENTLANG_HOST:=$root/runtime/build/agentlang-host}"
: "${BENCH_BUILD:=$root/build/bench}"
: "${CARGO:=cargo}"
case $AGENTLANG in /*) ;; *) AGENTLANG=$(pwd)/$AGENTLANG ;; esac
case $AGENTLANG_HOST in /*) ;; *) AGENTLANG_HOST=$(pwd)/$AGENTLANG_HOST ;; esac
case $BENCH_BUILD in /*) ;; *) BENCH_BUILD=$(pwd)/$BENCH_BUILD ;; esac
export AGENTLANG AGENTLANG_HOST BENCH_BUILD

for bin in "$AGENTLANG" "$AGENTLANG_HOST"; do
    if [ ! -x "$bin" ]; then
        echo "bench: $bin is not built (run make all)" >&2
        exit 1
    fi
done
command -v python3 >/dev/null || { echo "bench: python3 is required" >&2; exit 1; }

mkdir -p "$BENCH_BUILD"
out=$(mktemp -d "$BENCH_BUILD/run.XXXXXX")
trap 'rm -rf "$out"' EXIT
trap 'exit 130' INT TERM

mode_flag=
[ "$quick" -eq 1 ] && mode_flag=--quick

# The latency tool links the compiler crates; it is built into the compiler's (ignored) target
# directory so the already compiled dependencies are reused. Full runs use the release profile.
profile=debug
cargo_profile=
if [ "$quick" -eq 0 ]; then
    profile=release
    cargo_profile=--release
fi
echo "bench: building the latency tool ($profile)" >&2
CARGO_TARGET_DIR=$root/compiler/target "$CARGO" build --offline --locked --quiet $cargo_profile \
    --manifest-path "$here/latency/Cargo.toml" >&2
latency=$root/compiler/target/$profile/al-bench-latency

started=$(date +%s)
echo "bench: steady-state, guard and clone" >&2
python3 -I "$here/steady/steady.py" $mode_flag --agentlang "$AGENTLANG" >"$out/steady.json"
echo "bench: patch latency, pause, eval and checkpoint" >&2
"$latency" $mode_flag --agentlang "$AGENTLANG" --host "$AGENTLANG_HOST" >"$out/latency.json"
elapsed=$(( $(date +%s) - started ))

format=table
[ "$json" -eq 1 ] && format=json
python3 -I "$here/report.py" --format "$format" --mode "$([ "$quick" -eq 1 ] && echo quick || echo full)" \
    --elapsed-s "$elapsed" --root "$root" "$out/steady.json" "$out/latency.json"
