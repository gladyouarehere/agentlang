# Patch a running counter

From the repository root, build with `make` on a supported host. Run this shell block from the same directory (requires `jq`). The counter starts paused at 41. Zero probation ticks make each change visible separately from the next tick.

```sh
(
set -eu
al=./compiler/target/debug/agentlang
example=examples/counter
tmp=$(mktemp -d)
id=
trap '[ -z "$id" ] || "$al" stop "$id" --json; rm -rf "$tmp"' EXIT
export AGENTLANG_RUNTIME_DIR="$tmp/rt"
mkdir -m 700 "$AGENTLANG_RUNTIME_DIR"
started=$("$al" run "$example/counter.al" --paused --detach --json)
id=$(printf '%s' "$started" | jq -er .result.id)

# Read the running source and pin the code-only patch to that generation.
"$al" source "$id" --json
live=$("$al" inspect "$id" --brief --json)
base=$(printf '%s' "$live" | jq -er .result.ir_hash)
sed "s/{{ir_hash}}/$base/g" "$example/patch_code_only.al" > "$tmp/code.al"
"$al" patch "$id" "$tmp/code.al" --probation-ticks 0 --json
"$al" tick "$id" 1 --json
"$al" state "$id" --json            # count: 43 instead of 42

# Take both migration anchors from one inspection of the new generation.
live=$("$al" inspect "$id" --brief --json)
base=$(printf '%s' "$live" | jq -er .result.ir_hash)
old=$(printf '%s' "$live" | jq -er .result.state_type_hash)
sed -e "s/{{ir_hash}}/$base/g" -e "s/{{type_hash:CounterState}}/$old/g" \
    "$example/patch_v2_migrate.al" > "$tmp/migrate.al"
"$al" patch "$id" "$tmp/migrate.al" --probation-ticks 0 --json
"$al" state "$id" --json            # count: 43, step_size: 1, multiplier: 2
"$al" tick "$id" 1 --json
"$al" state "$id" --json            # count: 45
)
```

`..old` copies the existing `count` and `step_size`; the new initializer does not run during migration. If another writer changes the program after `inspect`, the base hash is stale. Read the new source and review the patch before trying again.
