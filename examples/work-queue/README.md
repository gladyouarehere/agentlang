# A work queue split across files

One capability-free cell, `work_queue`, keeps a bounded FIFO of job ids. Its source is split across three members of [`queue.alproj`](queue.alproj). The manifest lists them in declaration order:

| Member | Contents | Uses |
|---|---|---|
| [`types.al`](types.al) | `QueueState`, the ring buffer. A comment at the end of the file carries over to the first operation. | — |
| [`queue/operations.al`](queue/operations.al) | `queue_capacity`, `queue_push`, `queue_pop`, `queue_front` | `QueueState` |
| [`cell.al`](cell.al) | the cell, its invariants, `init`/`step` and the entries | `QueueState`, the operations |

The program has one namespace, without imports. Moving complete declarations between members does not change the program as long as their order and comments stay the same.

## Behavior

The queue has a **capacity of 4 jobs**, fixed by `items: [i64; 4]`. `step` does nothing: only the entries change the queue.

| Entry | Result | Empty queue | Full queue |
|---|---|---|---|
| `enqueue <job>` | `true` if `job` was queued behind all queued jobs | queues it | `false`. The queued jobs are unchanged and `rejected` is incremented. |
| `dequeue` | `{"some": job}` for the oldest job, which is removed | `null`, no change | returns the oldest job |
| `peek` | the job `dequeue` would return, which stays queued | `null` | the oldest job |
| `size` | number of queued jobs, `0`–`4` | `0` | `4` |

In the state, `head` is the slot of the oldest job and `len` is the number of queued jobs. Slots outside the occupied window hold `0`. The invariants `head < 4` and `len <= 4` hold after every entry.

## Run it now

The v0.2.0 CLI does not read `.alproj` yet. The single-file equivalent [`tests/projects/work_queue/expected.al`](../../tests/projects/work_queue/expected.al) consists of the members in manifest order, canonically formatted. Run it from the repository root after `make build-compiler` (requires `jq`):

```sh
(
set -eu
al=./compiler/target/debug/agentlang
tmp=$(mktemp -d)
id=
trap '[ -z "$id" ] || "$al" stop "$id" --json >/dev/null; rm -rf "$tmp"' EXIT
export AGENTLANG_RUNTIME_DIR="$tmp/rt"
mkdir -m 700 "$AGENTLANG_RUNTIME_DIR"
id=$("$al" run tests/projects/work_queue/expected.al --paused --detach --json | jq -er .result.id)

"$al" call "$id" enqueue 101 --json | jq -c .result.value     # true
"$al" call "$id" enqueue 202 --json | jq -c .result.value     # true
"$al" call "$id" dequeue --json | jq -c .result.value         # {"some":101}
"$al" state "$id" --json | jq -c .result.value
# {"items":[0,202,0,0],"head":1,"len":1,"rejected":0}
)
```

When project input is available (planned for v0.3, [DESIGN.md §10.1](../../DESIGN.md#101-v03-reproducible-multi-file-programs)), `agentlang pack examples/work-queue/queue.alproj` should print exactly `expected.al`. `check`, `ir`, `build` and `run` will then accept `queue.alproj` directly. `build` writes `queue.albundle` by default. Write it to a temporary directory with `-o`. Do not commit bundles or stores.

## The reference edit: positive job ids

The seed accepts any `i64`, including `0`, the value of a free slot. The reference edit refuses job ids of `0` or less. It changes only `queue_push` in `queue/operations.al`:

```diff
 /// Appends `job` at the tail. Returns false and leaves every queued job in place when the
-/// queue is full; the refusal is counted in `rejected`.
+/// queue is full; the refusal is counted in `rejected`. Job ids are positive: 0 marks a free
+/// slot, so a job id of 0 or below is refused without being counted.
 fn queue_push(inout q: QueueState, job: i64) -> bool {
+    if job <= 0 {
+        return false;
+    }
     if q.len == queue_capacity() {
```

The edit only changes code: `QueueState` and its hash stay the same, so queued jobs remain in place. To observe it, queue jobs, apply the edit, then call the entries:

- **Before:** `enqueue -5` returns `true`.
- **Apply:** `apply` reports `changed: ["queue_push"]`, `migrated: false`, a generation one higher and `ir_hash` `72676cbf…`. The jobs that were queued are still in `state`.
- **After:** `enqueue 0` and `enqueue -1` return `false` and leave `rejected` and the queue unchanged. `enqueue 9` still returns `true`. `dequeue` returns the earlier jobs first, in their original order.

With v0.2.0, make the same change in the single-file program from one `source --json` reply, then apply it with `agentlang apply <id> edited.al --base <ir_hash from that reply>`. The oracle below performs exactly these steps.

The capacity is part of the state layout. Changing it needs a patch with an explicit `migrate` block for `QueueState`.

## Oracle

[`tests/projects/work_queue/oracle.py`](../../tests/projects/work_queue/oracle.py) runs the single-file program on the real standalone host. It compares each step with [`expectations.json`](../../tests/projects/work_queue/expectations.json) and covers:

- the empty queue and two enqueues;
- FIFO order and the capacity boundary;
- a refused enqueue on a full queue that keeps the queued jobs;
- draining the queue back to empty;
- the reference edit and a stale-base reapplication.

It also pins the seed and edited IR hashes. It checks that `expected.al` matches the members when they are joined and formatted with the single-file formatter. It never uses a project-aware command:

```sh
make build-compiler && python3 -B tests/projects/work_queue/oracle.py
```
