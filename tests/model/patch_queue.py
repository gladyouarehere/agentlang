"""Bounded patch queue checker. Run directly; no host, compiler or packages needed."""

from itertools import permutations
from typing import NamedTuple


BUSY = 'E_CELL_BUSY'
STALE = 'E_PATCH_STALE_BASE'
MIGRATE = 'E_MIGRATION_TRAP'
TRAP = 'E_PROBATION_TRAP'
BASE = ('P', 1, (41,))  # program, generation, state fields in schema order


class State(NamedTuple):
    phase: tuple
    result: tuple          # (outcome, history generation or read fields) per client
    before: tuple          # replies already delivered at each invocation
    queue: tuple = ()
    live: tuple = BASE     # published image; private candidate is never read by RPC
    high: int = 1          # highest generation ever activated
    trial: tuple = ()      # candidate fields; () also represents incomplete migration
    snapshot: tuple = ()   # retained old image, including its program and generation


def put(items, i, value):
    return items[:i] + (value,) + items[i + 1:]


def initial(n):
    return State(('new',) * n, (None,) * n, (0,) * n)


def successors(s, failures):
    idle = all(p in ('new', 'queued', 'reply', 'done') for p in s.phase)
    for i, p in enumerate(s.phase):
        def go(phase, **changes):
            return s._replace(phase=put(s.phase, i, phase), **changes)

        def finish(code, value=None, **changes):
            return go('reply', result=put(s.result, i, (code, value)), **changes)

        if p == 'new':
            predecessors = sum(1 << j for j, q in enumerate(s.phase) if q == 'done')
            yield i, 'submit', go('queued', queue=s.queue + (i,),
                                  before=put(s.before, i, predecessors))
        elif p == 'queued':
            yield i, 'timeout', finish(BUSY, queue=tuple(j for j in s.queue if j != i))
            if idle and s.queue[0] == i:
                yield i, 'dequeue', go('read' if i == 2 else 'base', queue=s.queue[1:])
        elif p == 'base':
            if s.live[0] != 'P':
                yield i, 'stale', finish(STALE)
            else:
                yield i, 'base-ok', go('migrate' if i == 0 else 'clone')
        elif p == 'migrate':
            if failures:
                yield i, 'migration-trap', finish(MIGRATE)
            yield i, 'migrate', go('activate', trial=s.live[2] + (2,), snapshot=s.live)
        elif p == 'clone':
            # Immutable tuples model two independent copies for code-only probation.
            yield i, 'clone', go('activate', trial=s.live[2], snapshot=s.live)
        elif p == 'activate':
            yield i, 'activate', go('probation', high=s.high + 1)
        elif p == 'probation':
            if failures:
                yield i, 'trial-999', go('rollback', trial=(999,) + s.trial[1:])
            count, *rest = s.trial
            yield i, 'tick', go('commit', trial=(count + i + 1, *rest))
        elif p == 'commit':
            image = ('AB'[i], s.high, s.trial)
            yield i, 'commit', finish('ok', s.high, live=image, trial=(), snapshot=())
        elif p == 'rollback':
            yield i, 'rollback', finish(TRAP, s.high, live=s.snapshot, trial=(), snapshot=())
        elif p == 'read':
            yield i, 'read', finish('read', s.live[2])
        elif p == 'reply':
            yield i, 'reply', go('done')


def serial(s):
    """Independent atomic specification: no queue, candidate, phases or snapshots."""
    for order in permutations(range(len(s.result))):
        live, high, seen = BASE, 1, 0
        for i in order:
            if s.before[i] & ~seen:
                break
            seen |= 1 << i
            code, value = s.result[i]
            if code == BUSY:
                expected = BUSY, None
            elif i == 2:
                expected = 'read', live[2]
            elif live[0] != 'P':
                expected = STALE, None
            elif i == 0 and code == MIGRATE:
                expected = MIGRATE, None
            else:
                high += 1
                if code == TRAP:
                    expected = TRAP, high
                else:
                    live = (('A', high, (42, 2)) if i == 0 else ('B', high, (43,)))
                    expected = 'ok', high
            if (code, value) != expected:
                break
        else:
            if (live, high) == (s.live, s.high):
                return True
    return False


def violation(s, i, action, t):
    if s.result[i] == (BUSY, None) and action != 'reply':
        return 'cancelled operation executed'
    if action == 'timeout' and s.phase[i] != 'queued':
        return 'timeout won after dequeue'
    if action in ('migrate', 'migration-trap', 'clone') and s.live[0] != 'P':
        return 'stale candidate passed the base gate'
    if t.live != s.live and action != 'commit':
        return 'uncommitted image published'
    if action == 'read' and t.result[i][1] not in ((41,), (42, 2), (43,)):
        return 'trial or partial state returned'
    if t.high != s.high + (action == 'activate'):
        return 'generation consumed outside activation or reused'


def search(n, failures):
    start = initial(n)
    parents = {start: None}
    todo = [start]
    outcomes = set()
    terminals = 0

    def fail(reason, s, last=None):
        trace = [last] if last else []
        while parents[s]:
            s, step = parents[s]
            trace.append(step)
        raise AssertionError(f'{reason}: ' + ' '.join(reversed(trace)))

    while todo:
        s = todo.pop()
        if all(p == 'done' for p in s.phase):
            if not serial(s):
                fail('no real-time serial explanation', s)
            terminals += 1
            outcomes.add(s.result)
            continue
        enabled = False
        for i, action, t in successors(s, failures):
            enabled = True
            step = 'ABR'[i] + ':' + action
            problem = violation(s, i, action, t)
            if problem:
                fail(problem, s, step)
            if t not in parents:
                parents[t] = s, step
                todo.append(t)
        if not enabled:
            fail('nonterminal deadlock', s)
    print(f'{"ABR"[:n]} failures={failures}: {len(parents)} states; '
          f'{terminals} terminal histories; {len(outcomes)} result combinations')
    return outcomes


def self_check():
    s = initial(3)
    cancelled = s._replace(result=((BUSY, None), None, None))
    assert violation(cancelled, 0, 'dequeue', cancelled)
    leaked = s._replace(result=(None, None, ('read', (999, 2))))
    assert violation(s, 2, 'read', leaked)
    assert not serial(s._replace(result=((TRAP, 2), (BUSY, None), ('read', (999, 2))), high=2))
    # Old value read *after* A's successful reply cannot be linearized before A.
    committed = s._replace(result=(('ok', 2), (STALE, None), ('read', (41,))),
                           high=2, live=('A', 2, (42, 2)))
    assert serial(committed) and not serial(committed._replace(before=(0, 0, 1)))


if __name__ == '__main__':
    self_check()
    search(1, False)
    search(1, True)
    search(2, True)
    results = search(3, True)
    for result in sorted(map(str, results)):
        print(result)
    for a, b, fields in [(('ok', 2), (STALE, None), (42, 2)),
                         ((STALE, None), ('ok', 2), (43,)),
                         ((MIGRATE, None), ('ok', 2), (43,)),
                         ((TRAP, 2), ('ok', 3), (43,)),
                         (('ok', 3), (TRAP, 2), (42, 2)),
                         ((BUSY, None), (BUSY, None), (41,))]:
        assert (a, b, ('read', fields)) in results, (a, b, fields)
