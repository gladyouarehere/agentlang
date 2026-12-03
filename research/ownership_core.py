"""Finite ownership core for DESIGN §§4.4, 4.7, 5.2–3, 7.5–7.7. Run with python3."""
from dataclasses import dataclass, field
from itertools import product


@dataclass(frozen=True)
class Call:
    # A nested Call is a by-value argument; (mode, path) is a place argument.
    args: tuple
    trap_after_write: bool = False


class Reject(Exception):
    """Static diagnostic, never a step in the evaluator."""


class Trap(Exception):
    """Synchronous language fault."""


def effects(call):
    for arg in call.args:
        if isinstance(arg, Call):
            yield from effects(arg)
        else:
            yield arg


def overlaps(p, q):
    # Only terminal handle projections in this core. Different handles may alias.
    return all(a == b or a.startswith('#') and b.startswith('#')
               for a, b in zip(p.split('.'), q.split('.')))


def check(call, live=True):
    """Return whether the sole movable local a is still initialized."""
    pending = [arg for arg in call.args if not isinstance(arg, Call) and arg[0] != 'move']
    for i, (mode, p) in enumerate(pending):
        for other, q in pending[:i]:
            if 'inout' in (mode, other) and overlaps(p, q):
                raise Reject('E_ALIAS_CONFLICT')
        for arg in call.args:
            nested = isinstance(arg, Call)
            for effect, q in effects(arg) if nested else (arg,):
                if (effect == 'move' or nested and effect == 'inout') and overlaps(p, q):
                    raise Reject('E_ALIAS_CONFLICT')
    for arg in call.args:
        if isinstance(arg, Call):
            live = check(arg, live)
        else:
            mode, path = arg
            if mode == 'move' and path != 'a':
                raise Reject('E_PARTIAL_MOVE')
            if path.split('.')[0] == 'a' and not live:
                raise Reject('E_USE_AFTER_MOVE')
            if mode == 'move':
                live = False
    return live


@dataclass
class Frame:
    owners: dict = field(default_factory=dict)
    loans: list = field(default_factory=list)


class Machine:
    def __init__(self):
        self.state = {'s.left': 0, 's.right': 1}
        self.heap = {0: [0], 1: [0]}  # arena identity -> current backing buffer
        self.stack = []

    def invariant(self):
        owners = list(self.state.values())
        loans = []
        for f in self.stack:
            owners.extend(f.owners.values())
            loans.extend(f.loans)
        assert len(owners) == len(set(owners)) and set(owners) == self.heap.keys()
        for i, (oid, buffer, slot, mode) in enumerate(loans):
            assert oid in self.heap and (slot is None or buffer is self.heap[oid])
            for oid2, _, slot2, mode2 in loans[:i]:
                assert not (oid == oid2 and 'inout' in (mode, mode2)
                            and (slot is None or slot2 is None or slot == slot2))

    def update_enabled(self):
        return not self.stack

    def invoke(self, call):
        check(call)  # No dynamic steps for rejected programs.
        assert self.update_enabled()
        self.heap[2] = [0]
        self.stack.append(Frame({'a': 2}))
        try:
            result = self.eval_call(call)
        except Trap as error:
            result = str(error)
            # Abandon frames, then keep only state-reachable domain blocks (§7.7).
            self.stack.clear()
            self.heap = {oid: self.heap[oid] for oid in self.state.values()}
        else:
            for oid in self.stack.pop().owners.values():
                del self.heap[oid]
        self.invariant()
        assert self.update_enabled()
        return result

    def eval_call(self, call):
        frame = Frame()
        self.stack.append(frame)  # includes the caller's argument staging area
        total = 0
        for i, arg in enumerate(call.args):
            if isinstance(arg, Call):
                total += self.eval_call(arg)
            elif arg[0] == 'move':
                frame.owners[i] = self.stack[0].owners.pop('a')
            self.invariant()
            assert not self.update_enabled()

        for arg in call.args:  # no callback or allocation between resolutions
            if isinstance(arg, Call) or arg[0] == 'move':
                continue
            mode, path = arg
            root, sep, handle = path.partition('.#')
            oid = (self.state if root != 'a' else self.stack[0].owners)[root]
            if sep and handle != 'live':
                raise Trap('TRAP_STALE_HANDLE')
            frame.loans.append((oid, self.heap[oid] if sep else None, 0 if sep else None, mode))
        self.invariant()
        for oid, buffer, slot, mode in frame.loans:
            if mode == 'in':
                total += len(self.heap[oid]) if slot is None else buffer[slot]
            else:
                if slot is None:  # grow, deliberately relocate even for a small arena
                    self.heap[oid] = self.heap[oid] + [0]
                else:
                    buffer[slot] += 1
                self.invariant()
                if call.trap_after_write:
                    raise Trap('TRAP_ASSERT')
        self.stack.pop()
        for oid in frame.owners.values():
            del self.heap[oid]
        self.invariant()
        return total


def examples():
    read = ('in', 'a.#live')
    take = ('move', 'a')
    inner = Call((take,))
    grow = Call((('inout', 'a'),))
    for args, code in [((read, inner), 'E_ALIAS_CONFLICT'), ((inner, read), 'E_ALIAS_CONFLICT'),
                       ((read, grow), 'E_ALIAS_CONFLICT'), ((take, take), 'E_USE_AFTER_MOVE'),
                       ((('move', 's.left'),), 'E_PARTIAL_MOVE')]:
        try:
            check(Call(args))
        except Reject as error:
            assert str(error) == code
        else:
            raise AssertionError((args, code))
    m = Machine()
    assert m.invoke(Call((Call((('in', 'a'),)), take))) == 1
    assert m.invoke(Call((('in', 's.left.#live'), Call((('inout', 's.right'),))))) == 0
    assert m.heap == {0: [0], 1: [0, 0]}
    writes = (('inout', 's.left.#live'), ('inout', 's.right.#live'))
    assert m.invoke(Call(writes, trap_after_write=True)) == 'TRAP_ASSERT'
    assert m.heap == {0: [1], 1: [0, 0]}  # first write survives; second did not run
    assert m.invoke(Call((take, ('in', 's.left.#dead')))) == 'TRAP_STALE_HANDLE'
    assert m.invoke(Call((('in', 's.left.#live'),))) == 1


def bounded():
    # All ordered binary calls, each argument a leaf or an ordered unary/binary call.
    leaves = [(mode, path) for mode in ('in', 'inout')
              for path in ('a', 'a.#live', 's.left', 's.left.#live', 's.right.#dead')]
    leaves.append(('move', 'a'))
    args = leaves + [Call(xs) for n in (1, 2) for xs in product(leaves, repeat=n)]
    counts = dict(value=0, trap=0, reject=0)
    for pair in product(args, repeat=2):
        try:
            result = Machine().invoke(Call(pair))
        except Reject:
            counts['reject'] += 1
        else:
            counts['value' if isinstance(result, int) else 'trap'] += 1
    assert all(counts.values())
    return counts


if __name__ == '__main__':
    examples()
    print('Examples passed; bounded call trees:', bounded())
