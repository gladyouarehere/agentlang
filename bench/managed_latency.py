"""Run via examples/managed-counter/run.sh --bench-managed with bench-managed release binaries."""
import json
from pathlib import Path
import shutil
import sys
from time import monotonic_ns

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests/e2e/managed'))
from qualify import Client, Demo, DemoError, main

# Same occupied arena payload as the standalone 1 MiB benchmark, no clock grant.
SEED = '''struct P { a: u64, b: u64, c: u64, d: u64 }
struct S { marker: u64, ps: Arena<P> }
cell counter { state: S; caps: []; invariant: arena_len(in state.ps) == 32768; }
fn counter.init() -> S {
    let mut ps: Arena<P> = arena_new();
    for i in 0u64..32768u64 { arena_alloc(inout ps, P { a: i, b: i, c: i, d: i }); }
    return S { marker: 0, ps: move ps };
}
fn counter.step(inout s: S, dt: f64) -> void { s.marker = 0; }
'''
PATCH = 'patch counter base #@BASE@ { fn counter.step(inout s: S, dt: f64) -> void { s.marker = 73; } }'


def require(condition, message):
    if not condition:
        raise DemoError(message)


class Benchmark(Demo):
    def run_demo(self):
        self.check_namespace()
        self.provision()
        self.probe_sandbox()
        seed = Path(self.op_dir, 'counter.al')
        seed.unlink()
        seed.write_text(SEED)
        seed.chmod(0o400)
        g = Client(self)
        samples = []
        for i in range(21):
            self.start_daemon(initial=True)
            log = Path(self.daemon['log'])
            params = g.patch(PATCH, nonce='00' * 16)
            if i == 0:
                base = params
            require(base == params, 'sample input changed')
            require(g.agent('state', {'path': 'marker'})['result']['value'] == 0, 'not a fresh seed')
            offset = log.stat().st_size  # exclude the bootstrap build
            start = monotonic_ns()
            receipt = g.agent('submit', params)['result']
            elapsed = monotonic_ns() - start
            with log.open('rb') as f:
                f.seek(offset)
                phases = [line.split() for line in f if line.startswith(b'bench ')]
            require([p[1] for p in phases] == [b'build_ns', b'host_ns'], 'expected one build and one host patch; use --features bench-managed')
            row = {p[1].decode(): int(p[2]) for p in phases}
            require(0 < row['build_ns'] and 0 < row['host_ns'] and sum(row.values()) <= elapsed, 'inconsistent clocks')
            require(receipt['status'] == 'committed' and receipt['generation'] == 2, 'no second generation')
            for restart in (False, True):
                if restart:
                    self.stop_daemon()
                    self.start_daemon(initial=False)
                src = g.agent('source')['result']
                require(src['commit_id'] == receipt['commit_id'] and src['ir_hash'] != params['base_ir_hash']
                        and 's.marker = 73;' in src['text'], 'wrong live source')
                require(g.agent('proposal', {'proposal_id': receipt['proposal_id']})['result'] == receipt, 'wrong receipt')
                require(g.agent('state', {'path': 'marker'})['result']['value'] == 73, 'patch did not run')
                page = g.agent('state', {'path': 'ps', 'offset': 32767, 'limit': 1})['result']['value']
                require(page['len'] == 32768 and page['items'][0]['value'] == dict.fromkeys('abcd', 32767), 'wrong payload')
            self.stop_daemon()
            shutil.rmtree(self.store)  # discard only this sample's store on the launcher's private tmpfs
            samples.append({**row, 'agent_ns': elapsed})
        columns = {k: sorted(s[k] for s in samples) for k in samples[0]}
        print(json.dumps({'samples': samples, 'median_ns': {k: v[10] for k, v in columns.items()},
                          'p95_ns': {k: v[19] for k, v in columns.items()}, 'base_ir_hash': base['base_ir_hash'],
                          'operator_uid': self.operator[0], 'agent_uid': self.agent[0]}))


if __name__ == '__main__':
    sys.exit(main(Benchmark))
