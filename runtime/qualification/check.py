"""Rebuild each Linux x86-64 host; write the qualification evidence as JSON."""

import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

RUNTIME = Path(__file__).resolve().parents[1]
LIMIT = 256 * 1024
# The generated object may call these directly, not just through ctx->api.
NATIVE = ('memcpy', 'memmove', 'memset', 'memcmp', '__stack_chk_fail')
SAN = '-fsanitize=address,undefined -fno-omit-frame-pointer -g -O1'


def run(*args):
    return subprocess.check_output(args, cwd=RUNTIME, text=True)


def frames(build):
    result = {}
    for path in (build / 'src').glob('*.su'):
        for line in path.read_text().splitlines():
            loc, size, kind = line.split('\t')
            name = loc.rsplit(':', 1)[-1]
            # Local symbols from different translation units may share a name.
            if name in result:
                result[name] = (0, 'ambiguous')
            else:
                result[name] = (int(size), kind)
    return result


def functions(elf, usage):
    bodies = {}
    body = None
    for line in run('objdump', '-dw', '--no-show-raw-insn', elf).splitlines():
        head = re.fullmatch(r'[0-9a-f]+ <(.+)>:', line)
        if head:
            name = head[1]
            body = bodies.setdefault(name, []) if name in usage else None
        elif body is not None and (inst := re.match(r'\s*[0-9a-f]+:\s+(.+)', line)):
            body.append(inst[1].strip())
    return bodies


def inspect(name, body, usage):
    size, kind = usage[name]
    edges, reasons = set(), set()
    if kind != 'static':
        reasons.add('frame: ' + kind)
    # Only give automatic bounds for instructions with no implicit stack use
    # and no explicit stack operands. Other frames need a machine-code review.
    plain = (r'mov\w*|cmov\w+|cmp[bwlq]?|test[bwlq]?|set\w+|lea[lq]?|bt[lq]?|'
             r'(?:add|sub|and|or|xor|neg|not|sh[lr]|sar|inc|dec|imul)[bwlq]?|'
             r'endbr64|pxor|xorps|rounds[sd]|sqrts[sd]|ucomis[sd]')
    terminal = False
    for inst in body:
        op, _, arg = inst.partition('#')[0].strip().partition(' ')
        arg = arg.strip()
        if re.fullmatch(r'(?:(?:data16|cs)\s+)*nop\w*(?:\s+.*)?', inst) or (op, arg) == ('xchg', '%ax,%ax'):
            continue
        terminal = op in ('ret', 'jmp')
        if op == 'ret' and not arg:
            continue
        if op == 'call' or op.startswith('j'):
            target = re.fullmatch(r'[0-9a-f]+ <([^>]+)>', arg)
            if not target:
                reasons.add('unresolved: ' + inst)
            elif op != 'call' and (target[1] == name or target[1].startswith(name + '+0x')):
                continue
            else:
                edges.add(target[1])
        elif not re.fullmatch(plain, op) or re.search(r'%(?:[er]?[sb]p[l]?)\b', arg):
            reasons.add('manual instruction review: ' + inst)
    if not terminal:
        reasons.add('unresolved fallthrough')
    return {'frame': size, 'usage': kind, 'edges': sorted(edges), 'review': sorted(reasons)}


def bound(name, graph, visiting):
    if name not in graph or name in visiting or graph[name]['review']:
        return None
    children = [bound(child, graph, visiting | {name}) for child in graph[name]['edges']]
    if None in children:
        return None
    # SysV AMD64: charge the entire red zone, call/return and alignment at
    # every edge, including tail calls. These are bounds, not measurements.
    return graph[name]['frame'] + 128 + 16 + max(children, default=0)


def admitted(bounds, bind_now):
    return bind_now and all(b is not None and b <= LIMIT for b in bounds.values())


def identity(path):
    note = re.search(r'Build ID: (\w+)', run('readelf', '-n', path))
    if not note:
        raise ValueError(f'no ELF build ID: {path}')
    return note[1]


def profile(build, cc, sanitize):
    host = build / 'agentlang-host'
    commands = run('make', '--no-print-directory', '-j4', 'CC=' + cc, 'CFLAGS=-O2',
                   'CPPFLAGS=-fstack-usage', 'SANITIZE=' + sanitize, f'BUILD={build}', host)
    if 'Advanced Micro Devices X86-64' not in run('readelf', '-h', host):
        raise ValueError('unsupported host ISA')
    usage = frames(build)
    bodies = functions(host, usage)
    imports = json.loads(run(host, '--print-platform'))['imports']
    table = (RUNTIME / 'src/host.c').read_text().split('h->api = (al_host_api_t){', 1)[1].split('};', 1)[0]
    api = {}
    for item in table.strip().rstrip(',').split(','):
        field, target = item.strip().split('=')
        api[field.strip().removeprefix('.')] = target.strip()
    for field in ('api_size', 'abi_version'):
        del api[field]
    roots = set(api.values()) | {i['name'] for i in imports} | set(NATIVE) | {
        'al_guard_run', 'call_entry', 'stderr_sink'}
    pending = list(roots)
    graph = {}
    while pending:
        name = pending.pop()
        if name in graph:
            continue
        if name in bodies:
            graph[name] = inspect(name, bodies[name], usage)
        else:
            graph[name] = {'review': ['no reviewed machine-code bound for this target'], 'edges': []}
        pending.extend(graph[name]['edges'])
    bounds = {n: bound(n, graph, set()) for n in sorted(roots)}
    deps = run('ldd', host)
    if 'not found' in deps:
        raise ValueError('unresolved dynamic library')
    libraries = {Path(p).name: identity(p) for p in re.findall(r'(/\S+) \(0x[0-9a-f]+\)', deps)}
    now = bool(re.search(r'\b(?:BIND_NOW|NOW)\b', run('readelf', '-d', host)))
    return {'compiler': run(cc, '--version').splitlines()[0], 'target': run(cc, '-dumpmachine').strip(),
            'compile_and_link': [s.replace(str(build), '$BUILD') for s in commands.splitlines() if s.startswith(cc + ' ')],
            'host_build_id': identity(host), 'loaded_build_ids': libraries, 'bind_now': now,
            'host_api': api, 'paths_bytes': bounds, 'reachable': graph,
            'limit_bytes': LIMIT, 'code': None if admitted(bounds, now) else 'E_TARGET_UNSUPPORTED'}


def main():
    result = {}
    with tempfile.TemporaryDirectory() as tmp:
        for cc in ('gcc', 'clang'):
            for name, flags in [('release', ''), ('asan-ubsan', SAN)]:
                key = f'{cc}-{name}'
                try:
                    result[key] = profile(Path(tmp) / key, cc, flags)
                except (OSError, ValueError, IndexError, KeyError, subprocess.CalledProcessError) as err:
                    result[key] = {'code': 'E_TARGET_UNSUPPORTED', 'error': str(err)}
    print(json.dumps(result, indent=2, sort_keys=True))
    return int(any(p['code'] for p in result.values()))


if __name__ == '__main__':
    sys.exit(main())
