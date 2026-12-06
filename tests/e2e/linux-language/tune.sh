#!/bin/sh
# Compare the fixed application workloads against the pre-tuning reference.
set -eu
root=$(cd "$(dirname "$0")/../../.." && pwd)
result=$(mktemp)
trap 'rm -f "$result"' EXIT HUP INT TERM
sh "$root/tests/e2e/linux-language/perf.sh" > "$result"
python3 - "$root/bench/linux-application-reference.json" "$result" <<'PY'
import json
import sys

with open(sys.argv[1]) as f:
    before = json.load(f)
with open(sys.argv[2]) as f:
    after = json.load(f)

conditions = ("system", "cpu_model", "cpu", "original_affinity", "cc", "rustc", "python", "build")
mismatch = [key for key in conditions if before["machine"][key] != after["machine"][key]]
if mismatch or before["dataset"] != after["dataset"] or before["budgets"] != after["budgets"]:
    raise SystemExit(f"reference is not comparable: machine={mismatch}, dataset/budgets must match")
print(json.dumps({"before": before, "after": after}, sort_keys=True))
missed = [key for key, passed in after["within_budget"].items() if not passed]
if missed:
    raise SystemExit(f"release budgets missed: {', '.join(missed)}")
PY
