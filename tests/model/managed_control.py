#!/usr/bin/env python3
"""Bounded model of managed approval, same-IR repairs and lost replies (DESIGN.md §8.5.1, A45-A47).

Run directly; standard library only. Exit 0 prints coverage counts, exit 1 prints the shortest
violating trace (breadth-first search). See tests/model/managed/README.md for the vocabulary.
"""

import argparse
import json
import sys
from collections import Counter, deque
from pathlib import Path
from typing import NamedTuple

STALE = 'E_PATCH_STALE_BASE'
TRAP = 'E_PROBATION_TRAP'
BUSY = 'E_CELL_BUSY'
LOST = 'lost'          # E_TRANSPORT at the client: outcome unknown
UNKNOWN = 'unknown'    # E_BAD_REQUEST, details.reason "unknown_proposal"

IDS = ('R', 'G', 'S')
BASE_COMMIT, BASE_IR = 1, 'P'
# R is a same-IR repair (count + 1). S is R's source under a fresh nonce: a distinct ID that the
# agent may send by hand after losing R's reply. G is a distinct program that needs `log`.
PROPOSALS = {'R': ('P', (), 1), 'S': ('P', (), 1), 'G': ('Q', ('log',), 10)}
ROOT = (1, None, 'P', (), None, 41)   # commit_id, parent, ir_hash, grants, note, count


class Config(NamedTuple):
    name: str
    ids: tuple        # proposals the agent may submit
    faults: int       # crash, link-loss and reply-loss budget per path
    operator: int     # operator requests per path


# Exhaustive within each bound; the union of the three must reach every REQUIRED edge.
CONFIGS = (Config('all', IDS, 1, 2), Config('repair', ('R', 'S'), 2, 0),
           Config('grant', ('G',), 2, 2))
CFG = CONFIGS[0]
TERMINAL = ('committed', 'denied', 'failed', 'not_committed')
BUGS = ('ir-only-base', 'stale-before-lookup', 'reply-before-sync', 'dispatch-before-sync',
        'query-reads-tail', 'approve-ignores-decision', 'classify-before-reap', 'redispatch',
        'loss-as-failure')
REQUIRED = ('verify-ok', 'verify-stale', 'pending', 'committed', 'denied', 'trap', 'stale-submit',
            'stale-approve', 'busy', 'receipt-repeat', 'recovered-committed',
            'recovered-not_committed', 'ledger-tail-kept', 'ledger-tail-dropped',
            'journal-tail-kept', 'journal-tail-dropped', 'reply-lost', 'old-host-finished')


class State(NamedTuple):
    # Durable: synced journal of the host (§7.8) and synced control ledger of the daemon.
    journal: tuple = (ROOT,)
    ledger: tuple = ()          # (status, id, detail): detail is commit_id or error code
    # In flight: complete but unsynced tails, process memory and stream contents.
    jtail: object = None        # host commit record written, sync not yet returned
    ltail: object = None        # ledger record written, sync not yet returned
    daemon: str = 'ready'       # ready | recovering | down
    job: object = None          # (requester, id, phase, reply); phase sync|send|await|lost|reply
    host: str = 'up'            # up | down
    link: bool = True           # private host stream connected to the current daemon
    hjob: object = None         # (id, phase); phase probation|write|sync
    to_host: object = None      # dispatched id, deliverable even after the link breaks
    to_daemon: object = None    # (id, status, detail) host reply
    areq: object = None         # outstanding agent request (method, id)
    oreq: object = None         # outstanding operator request (method, id)
    # Observed: replies the clients actually received (last per agent id; every operator reply).
    aobs: tuple = (None, None, None)
    vobs: object = None
    oobs: tuple = ()
    sent: tuple = (0, 0, 0)     # dispatch messages per id (history counter)
    faults: int = 0


def put(items, i, value):
    return items[:i] + (value,) + items[i + 1:]


def latest(records, x):
    found = None
    for r in records:
        if r[1] == x:
            found = r
    return found


def receipt(r):
    status, _, detail = r
    return f'{status}:{detail}' if status in ('committed', 'failed') else status


def commits(s, x):
    rows = s.journal + ((s.jtail,) if s.jtail else ())
    return [c for c in rows if c[4] == x]


def head(s):
    return s.journal[-1]


def base_ok(s, bugs):
    cid, _, ir = head(s)[:3]
    return ir == BASE_IR and (cid == BASE_COMMIT or 'ir-only-base' in bugs)


def unreconciled(ledger):
    for x in IDS:
        r = latest(ledger, x)
        if r and r[0] == 'dispatching':
            yield x


def failure(value):
    return value in (STALE, 'denied', 'not_committed') or str(value).startswith('failed:')


def resolve(s, field, label, tag, **changes):
    """A crash or reap leaves an unsynced tail: enumerate both surviving prefixes."""
    tail = getattr(s, field)
    if tail is None:
        yield label, s._replace(**changes), None
        return
    durable = 'journal' if field == 'jtail' else 'ledger'
    kept = s._replace(**{durable: getattr(s, durable) + (tail,), field: None}, **changes)
    yield label + '[tail-kept]', kept, tag + '-tail-kept'
    yield label + '[tail-dropped]', s._replace(**{field: None}, **changes), tag + '-tail-dropped'


def answer(s, who, method, x, value, tag=None, **changes):
    """Deliver a reply, or lose it on the client stream (one fault)."""
    if who == 'agent':
        if method == 'verify':
            ok = s._replace(areq=None, vobs=value, **changes)
            bad = s._replace(areq=None, vobs=LOST, faults=s.faults + 1, **changes)
        else:
            i = IDS.index(x)
            ok = s._replace(areq=None, aobs=put(s.aobs, i, value), **changes)
            bad = s._replace(areq=None, aobs=put(s.aobs, i, LOST), faults=s.faults + 1, **changes)
    else:
        ok = s._replace(oreq=None, oobs=s.oobs + (value,), **changes)
        bad = s._replace(oreq=None, oobs=s.oobs + (LOST,), faults=s.faults + 1, **changes)
    yield f'daemon:reply:{who}:{method}:{x}', ok, tag
    if s.faults < CFG.faults:
        yield f'fault:reply-lost:{who}:{method}:{x}', bad, 'reply-lost'


def serve_agent(s, bugs):
    method, x = s.areq
    if method == 'proposal':
        r = latest(s.ledger, x)
        if 'query-reads-tail' in bugs and s.ltail and s.ltail[1] == x:
            r = s.ltail
        yield from answer(s, 'agent', method, x, receipt(r) if r else UNKNOWN)
    elif method == 'verify':
        if s.daemon != 'ready' or s.host != 'up' or not s.link:
            yield from answer(s, 'agent', method, x, BUSY, 'busy')
        elif base_ok(s, bugs):
            cand, added, _ = PROPOSALS[x]
            yield from answer(s, 'agent', method, x, f'verified:{cand}:{",".join(added)}',
                              'verify-ok')
        else:
            yield from answer(s, 'agent', method, x, STALE, 'verify-stale')
    elif s.job is None:  # submit: one mutation gate
        r = latest(s.ledger, x)
        ready = s.daemon == 'ready' and s.host == 'up' and s.link
        if ready and not base_ok(s, bugs) and (r is None or 'stale-before-lookup' in bugs):
            yield from answer(s, 'agent', method, x, STALE, 'stale-submit')
        elif r:
            yield from answer(s, 'agent', method, x, receipt(r), 'receipt-repeat')
        elif not ready:
            yield from answer(s, 'agent', method, x, BUSY, 'busy')
        elif PROPOSALS[x][1]:
            pending = any(latest(s.ledger, y) and latest(s.ledger, y)[0] == 'pending' for y in IDS)
            if pending:
                yield from answer(s, 'agent', method, x, BUSY, 'busy')
            elif 'reply-before-sync' in bugs:
                # mutant: answer at once; the job keeps syncing with nobody left to answer
                yield from answer(s, 'agent', method, x, 'pending', 'pending',
                                  ltail=('pending', x, None), job=('none', x, 'sync', None))
            else:
                yield 'daemon:submit:' + x, s._replace(ltail=('pending', x, None),
                                                       job=('agent', x, 'sync', None)), None
        else:
            phase = 'send' if 'dispatch-before-sync' in bugs else 'sync'
            yield 'daemon:submit:' + x, s._replace(ltail=('dispatching', x, None),
                                                   job=('agent', x, phase, None)), None


def serve_operator(s, bugs):
    method, x = s.oreq
    r = latest(s.ledger, x)
    status = r[0] if r else None
    if 'approve-ignores-decision' in bugs and method == 'approve' and status == 'denied':
        status = 'pending'
    if r is None:
        yield from answer(s, 'operator', method, x, UNKNOWN)
    elif status != 'pending':
        yield from answer(s, 'operator', method, x, receipt(r), 'receipt-repeat')
    elif s.job is not None:
        return  # one mutation gate: wait for the running job
    elif s.daemon != 'ready' or s.host != 'up' or not s.link:
        yield from answer(s, 'operator', method, x, BUSY, 'busy')
    elif method == 'deny':
        yield 'daemon:deny:' + x, s._replace(ltail=('denied', x, None),
                                             job=('operator', x, 'sync', None)), None
    elif not base_ok(s, bugs):  # recheck base, candidate and cap delta on approval
        yield 'daemon:approve-stale:' + x, s._replace(ltail=('failed', x, STALE),
                                                      job=('operator', x, 'sync', None)), None
    else:  # approval and pending -> dispatching are one synced record
        phase = 'send' if 'dispatch-before-sync' in bugs else 'sync'
        yield 'daemon:approve:' + x, s._replace(ltail=('dispatching', x, None),
                                                job=('operator', x, phase, None)), None


def host_reply(s, x, status, detail, **changes):
    msg = (x, status, detail) if s.link else None   # the old daemon is gone: reply dropped
    return s._replace(to_daemon=msg, hjob=None, **changes)


def host_steps(s):
    if s.hjob is None and s.to_host is not None:
        x = s.to_host
        if head(s)[2] == BASE_IR:      # the v0.1 host gate checks only base_ir_hash
            yield 'host:recv:' + x, s._replace(to_host=None, hjob=(x, 'probation')), None
        else:
            yield 'host:recv-stale:' + x, host_reply(s, x, 'failed', STALE, to_host=None), None
    elif s.hjob:
        x, phase = s.hjob
        cand, added, delta = PROPOSALS[x]
        cid, _, _, grants, _, count = head(s)
        if phase == 'probation':
            yield 'host:tick:' + x, s._replace(hjob=(x, 'write')), None
            yield 'host:trap:' + x, host_reply(s, x, 'failed', TRAP), 'trap'
        elif phase == 'write':
            row = (cid + 1, cid, cand, tuple(sorted(set(grants) | set(added))),
                   x, count + delta)
            yield 'host:write:' + x, s._replace(jtail=row, hjob=(x, 'sync')), None
        else:
            t = host_reply(s, x, 'committed', s.jtail[0],
                           journal=s.journal + (s.jtail,), jtail=None)
            yield 'host:sync:' + x, t, None if s.link else 'old-host-finished'
    if not s.link and s.hjob is None:  # quiesce and exit on loss of the supervisor
        yield 'host:exit', s._replace(host='down', to_host=None), None


def daemon_steps(s, bugs):
    if s.ltail:
        t = s._replace(ledger=s.ledger + (s.ltail,), ltail=None)
        if s.job and s.job[2] == 'sync':
            who, x, _, _ = s.job
            r = s.ltail
            if r[0] == 'dispatching':
                t = t._replace(job=(who, x, 'send', None))
            elif who == 'none':
                t = t._replace(job=None)
            else:
                t = t._replace(job=(who, x, 'reply', receipt(r)))
            tag = r[0] if r[0] in ('pending', 'committed', 'denied') else None
            tag = 'stale-approve' if r[2] == STALE else tag
            yield 'daemon:ledger-sync', t, tag
        else:
            yield 'daemon:ledger-sync', t, None
    if s.daemon == 'ready':
        if s.job:
            who, x, phase, value = s.job
            connected = s.host == 'up' and s.link
            if phase == 'send' and connected:
                i = IDS.index(x)
                yield 'daemon:dispatch:' + x, s._replace(to_host=x, sent=put(s.sent, i, s.sent[i] + 1),
                                                         job=(who, x, 'await', None)), None
            elif phase == 'await' and s.to_daemon:
                _, status, detail = s.to_daemon
                yield 'daemon:host-reply:' + x, s._replace(to_daemon=None, ltail=(status, x, detail),
                                                           job=(who, x, 'sync', None)), None
            elif phase in ('send', 'await') and not connected:
                if 'loss-as-failure' in bugs and phase == 'await':
                    yield 'daemon:host-lost:' + x, s._replace(
                        ltail=('failed', x, 'E_TRANSPORT'), job=(who, x, 'sync', None)), None
                else:
                    yield 'daemon:host-lost:' + x, s._replace(daemon='recovering', link=False,
                                                              job=(who, x, 'lost', None)), None
            elif phase == 'reply':
                req = s.areq if who == 'agent' else s.oreq
                yield from answer(s, who, req[0], x, value, None, job=None)
        elif s.host != 'up' or not s.link:
            yield 'daemon:host-lost', s._replace(daemon='recovering', link=False), None
    elif s.daemon == 'recovering':
        if s.host == 'up' and not s.link:   # the old writer may still commit
            yield from resolve(s, 'jtail', 'daemon:reap', 'journal', host='down', hjob=None,
                               to_host=None, to_daemon=None)
        if s.host == 'down':
            yield 'daemon:host-start', s._replace(host='up', link=True, to_host=None,
                                                  to_daemon=None), None
        evidence = s.host == 'up' and s.link
        if 'classify-before-reap' in bugs:
            evidence = evidence or s.host == 'up'
        if evidence and s.ltail is None:
            todo = list(unreconciled(s.ledger))
            if todo:
                x = todo[0]
                cand, added, _ = PROPOSALS[x]
                found = [c for c in s.journal if c[4] == x]
                if found:
                    c = found[0]
                    parent = s.journal[c[1] - 1] if c[1] else c
                    if (c[1], c[2], c[3]) == (BASE_COMMIT, cand,
                                              tuple(sorted(set(parent[3]) | set(added)))):
                        yield 'daemon:reconcile-committed:' + x, s._replace(
                            ltail=('committed', x, c[0])), 'recovered-committed'
                elif 'redispatch' in bugs and s.link:
                    i = IDS.index(x)
                    yield 'daemon:redispatch:' + x, s._replace(to_host=x,
                                                               sent=put(s.sent, i, s.sent[i] + 1)), None
                else:
                    yield 'daemon:reconcile-absent:' + x, s._replace(
                        ltail=('not_committed', x, None)), 'recovered-not_committed'
            elif s.link:
                job = s.job
                if job and job[2] == 'lost':
                    job = (job[0], job[1], 'reply', receipt(latest(s.ledger, job[1])))
                yield 'daemon:ready', s._replace(daemon='ready', job=job), None
    else:
        yield 'daemon:reopen', s._replace(daemon='recovering'), None


def client_steps(s):
    if s.daemon == 'down':
        return
    if s.areq is None:
        if s.vobs is None and s.aobs[1] is None and 'G' in CFG.ids:
            yield 'agent:verify:G', s._replace(areq=('verify', 'G')), None
        for i, x in enumerate(IDS):
            seen = s.aobs[i]
            if x not in CFG.ids:
                continue
            if x == 'S' and s.aobs[0] != LOST and seen is None:
                continue  # a fresh nonce is only ever chosen by hand after a lost reply
            if seen in (None, LOST, BUSY, UNKNOWN):
                yield 'agent:submit:' + x, s._replace(areq=('submit', x)), None
            if seen in (LOST, 'pending', 'dispatching'):
                yield 'agent:proposal:' + x, s._replace(areq=('proposal', x)), None
    if s.oreq is None and len(s.oobs) < CFG.operator and latest(s.ledger, 'G'):
        yield 'operator:approve:G', s._replace(oreq=('approve', 'G')), None
        yield 'operator:deny:G', s._replace(oreq=('deny', 'G')), None


def successors(s, bugs=frozenset()):
    yield from client_steps(s)
    if s.daemon != 'down':
        owner = s.job[0] if s.job else None   # a request owned by the running job waits for it
        if s.areq and owner != 'agent':
            yield from serve_agent(s, bugs)
        if s.oreq and owner != 'operator':
            yield from serve_operator(s, bugs)
    yield from daemon_steps(s, bugs)
    if s.host == 'up':
        yield from host_steps(s)
    if s.faults < CFG.faults:
        f = s.faults + 1
        if s.daemon != 'down':
            aobs, vobs, oobs = s.aobs, s.vobs, s.oobs
            if s.areq:
                if s.areq[0] == 'verify':
                    vobs = LOST
                else:
                    aobs = put(aobs, IDS.index(s.areq[1]), LOST)
            if s.oreq:
                oobs = oobs + (LOST,)
            yield from resolve(s, 'ltail', 'fault:daemon-crash', 'ledger', daemon='down', job=None,
                               link=False, to_daemon=None, areq=None, oreq=None, aobs=aobs,
                               vobs=vobs, oobs=oobs, faults=f)
        if s.host == 'up':
            yield from resolve(s, 'jtail', 'fault:host-crash', 'journal', host='down', hjob=None,
                               link=False, to_host=None, to_daemon=None, faults=f)
            if s.link:
                yield 'fault:link-loss', s._replace(link=False, to_daemon=None, faults=f), None


def quiescent(s):
    return (s.daemon == 'ready' and s.host == 'up' and s.link and s.job is None
            and s.areq is None and s.oreq is None and s.hjob is None and s.to_host is None
            and s.to_daemon is None and s.jtail is None and s.ltail is None)


def check_state(s):
    """Safety properties that must hold in every reachable state."""
    durable = {(r[0], r[1]) for r in s.ledger}
    for i, x in enumerate(IDS):
        rows = commits(s, x)
        if len(rows) > 1:
            return f'proposal {x} committed twice'
        for c in rows:
            cand, added, _ = PROPOSALS[x]
            if c[1] != BASE_COMMIT:
                return f'stale proposal {x} committed on commit {c[1]}'
            if c[2] != cand:
                return f'proposal {x} committed the wrong candidate'
            if ('dispatching', x) not in durable or ('denied', x) in durable:
                return f'proposal {x} reached the host without a durable dispatch decision'
        records = [r for r in s.ledger + ((s.ltail,) if s.ltail else ()) if r[1] == x]
        statuses = [r[0] for r in records]
        if sum(st in TERMINAL for st in statuses) > 1 or statuses[:1] not in ([], ['pending'],
                                                                            ['dispatching']):
            return f'malformed ledger history for {x}: {statuses}'
        if statuses.count('dispatching') > 1:
            return f'proposal {x} dispatched twice in the ledger'
        for r in records:
            if r[0] in ('denied', 'failed', 'not_committed') and rows:
                return f'ledger records {r[0]} for committed proposal {x}'
        for r in s.ledger:
            if r[1] == x and r[0] == 'committed' and not any(
                    c[0] == r[2] and c[4] == x for c in s.journal):
                return f'ledger commits {x} without a durable host commit'
        seen = s.aobs[i]
        if failure(seen) and rows:
            return f'agent was told {seen} for committed proposal {x}'
        if seen not in (None, LOST, BUSY, STALE, UNKNOWN) and seen not in {
                receipt(r) for r in s.ledger if r[1] == x}:
            return f'agent observed {seen} for {x} without a durable ledger record'
        if seen == STALE and head(s)[0] == BASE_COMMIT:
            return f'agent was told {x} is stale on its unchanged base'
        if s.sent[i] > 1:
            return f'proposal {x} dispatched {s.sent[i]} times'
    for seen in s.oobs:
        if seen not in (LOST, BUSY, UNKNOWN) and seen not in {
                receipt(r) for r in s.ledger if r[1] == 'G'}:
            return f'operator observed {seen} without a durable ledger record'
    if s.vobs == STALE and head(s)[0] == BASE_COMMIT:
        return 'verify reported stale on an unchanged base'
    grants = set(head(s)[3])
    allowed = {cap for c in s.journal[1:] for cap in PROPOSALS[c[4]][1]}
    if not grants <= allowed:
        return 'cell grants exceed committed proposals'
    if quiescent(s):
        if list(unreconciled(s.ledger)):
            return 'ready service left a dispatch unreconciled'
        expected = ROOT[5] + sum(PROPOSALS[c[4]][2] for c in s.journal[1:])
        if head(s)[5] != expected:
            return f'visible counter {head(s)[5]} != {expected}'
    return None


def check_edge(s, label, t):
    if label.startswith('daemon:reply:agent:verify') and (
            s.journal, s.ledger, s.jtail, s.ltail, s.sent) != (t.journal, t.ledger, t.jtail,
                                                                t.ltail, t.sent):
        return 'verify changed durable or in-flight state'
    return None


def trace_of(parents, s, last=None):
    steps = [last] if last else []
    while parents[s] is not None:
        s, step = parents[s]
        steps.append(step)
    return list(reversed(steps))


def search(cfg, bugs=frozenset()):
    """Breadth-first: the first violation found has a shortest trace."""
    global CFG
    CFG = cfg
    start = State()
    parents = {start: None}
    todo = deque([start])
    tags = Counter()
    edges = 0
    finals = set()
    problem = check_state(start)
    if problem:
        return problem, [], None
    while todo:
        s = todo.popleft()
        moved = False
        for label, t, tag in successors(s, bugs):
            moved = True
            edges += 1
            if tag:
                tags[tag] += 1
            problem = check_edge(s, label, t) or check_state(t)
            if problem:
                return problem, trace_of(parents, s, label), None
            if t not in parents:
                parents[t] = s, label
                todo.append(t)
        if quiescent(s):
            finals.add((head(s), tuple(latest(s.ledger, x) for x in IDS)))
        elif not moved:
            return 'deadlock', trace_of(parents, s), None
    return None, None, dict(states=len(parents), edges=edges, tags=tags, finals=finals)


def replay(steps, cfg):
    global CFG
    CFG = cfg
    s = State()
    replies = []
    for n, step in enumerate(steps):
        matches = [(t, tag) for label, t, tag in successors(s) if label == step]
        if len(matches) != 1:
            enabled = sorted(label for label, _, _ in successors(s))
            raise AssertionError(f'step {n} {step!r} not uniquely enabled; enabled: {enabled}')
        t = matches[0][0]
        problem = check_edge(s, step, t) or check_state(t)
        if problem:
            raise AssertionError(f'step {n} {step!r}: {problem}')
        if s.areq and not t.areq:
            method, x = s.areq
            value = t.vobs if method == 'verify' else t.aobs[IDS.index(x)]
            replies.append(['agent', method, x, value])
        if s.oreq and not t.oreq:
            replies.append(['operator', s.oreq[0], s.oreq[1], t.oobs[-1]])
        s = t
    if not quiescent(s):
        raise AssertionError('trace does not end quiescent')
    return {
        'replies': replies,
        'journal': [[c[0], c[1], c[2], list(c[3]), c[4], c[5]] for c in s.journal],
        'ledger': [list(r) for r in s.ledger],
        'dispatched': dict(zip(IDS, s.sent)),
    }


def check_traces(path, refresh):
    data = json.loads(path.read_text())
    for trace in data['traces']:
        got = replay(trace['steps'], next(c for c in CONFIGS if c.name == trace['config']))
        if refresh:
            trace['expect'] = got
        elif got != trace['expect']:
            raise AssertionError(f'trace {trace["name"]}: expected {trace["expect"]}, got {got}')
    if refresh:
        path.write_text(json.dumps(data, indent=2) + '\n')
    return len(data['traces'])


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--refresh-traces', action='store_true',
                        help='rewrite expectations in managed/traces.json from replay (review the diff)')
    args = parser.parse_args()
    tags = Counter()
    for cfg in CONFIGS:
        problem, trace, stats = search(cfg)
        if problem:
            print(f'VIOLATION in config {cfg.name}: {problem}\nshortest trace ({len(trace)} steps):')
            for step in trace:
                print('  ' + step)
            return 1
        tags.update(stats['tags'])
        print(f'config {cfg.name}: proposals {",".join(cfg.ids)}, {cfg.faults} fault(s), '
              f'{cfg.operator} operator request(s): {stats["states"]} states, '
              f'{stats["edges"]} edges, {len(stats["finals"])} distinct quiescent outcomes')
    missing = [tag for tag in REQUIRED if not tags[tag]]
    if missing:
        print('coverage gap: no reachable edge for ' + ', '.join(missing))
        return 1
    print('edges per branch kind (summed over configs):')
    for tag in REQUIRED:
        print(f'  {tag}: {tags[tag]}')
    for bug in BUGS:
        caught, trace = None, None
        for cfg in CONFIGS:
            caught, trace, _ = search(cfg, frozenset([bug]))
            if caught:
                break
        if not caught:
            print(f'mutant {bug} survived: the checker missed a known protocol bug')
            return 1
        print(f'mutant {bug}: caught in {len(trace)} steps ({caught})')
    count = check_traces(Path(__file__).with_name('managed') / 'traces.json', args.refresh_traces)
    print(f'{count} replay traces match tests/model/managed/traces.json')
    print('bounded model only: no claim beyond these proposals, faults and requests')
    return 0


if __name__ == '__main__':
    sys.exit(main())
