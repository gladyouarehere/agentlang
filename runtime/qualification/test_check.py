import unittest

import check
from check import LIMIT, RED_ZONE, Checker, Image, Unbounded, record


def image(functions, build_id='test'):
    """objdump-style text for {name: [instructions]}. '<callee>' names a
    function of the same image; 'jmp .N' jumps to instruction N."""
    addr, layout = 0x1000, {}
    for name, body in functions.items():
        layout[name] = addr
        addr += 4 * len(body) + 0x100
    lines = []
    for name, body in functions.items():
        lines.append(f'{layout[name]:016x} <{name}>:')
        for i, inst in enumerate(body):
            for callee, at in layout.items():
                inst = inst.replace(f'<{callee}>', f'{at:x} <{callee}>')
            if inst.startswith('jmp .'):
                at = layout[name] + 4 * int(inst[5:])
                inst = f'jmp    {at:x} <{name}+{at - layout[name]:#x}>'
            lines.append(f'    {layout[name] + 4 * i:x}:\t{inst}')
    img = Image('test', text='\n'.join(lines))
    img.build_id = build_id
    return img


def bound(functions, root='entry', build_id='test'):
    img = image(functions, build_id)
    return Checker([img]).bound(img, img.addr(root))[0]


class InterpretationTest(unittest.TestCase):
    def test_frame_depth_from_machine_code(self):
        self.assertEqual(bound({'entry': ['ret']}), RED_ZONE)
        body = ['push   %rbp', 'mov    %rsp,%rbp', 'sub    $0x40,%rsp', 'mov    %rax,-0x8(%rbp)',
                'leave', 'ret']
        self.assertEqual(bound({'entry': body}), 8 + 0x40 + RED_ZONE)
        body = ['push   %rbx', 'sub    $0x20,%rsp', 'add    $0x20,%rsp', 'pop    %rbx', 'ret']
        self.assertEqual(bound({'entry': body}), 8 + 0x20 + RED_ZONE)

    def test_calls_add_return_address_and_callee(self):
        fns = {'entry': ['sub    $0x18,%rsp', 'call   <leaf>', 'add    $0x18,%rsp', 'ret'],
               'leaf': ['push   %rbx', 'pop    %rbx', 'ret']}
        self.assertEqual(bound(fns), 0x18 + 8 + 8 + RED_ZONE)
        # A tail jump continues at the same depth.
        fns = {'entry': ['jmp    <leaf>'], 'leaf': ['sub    $0x100,%rsp', 'add    $0x100,%rsp', 'ret']}
        self.assertEqual(bound(fns), 0x100 + RED_ZONE)

    def test_limit_is_inclusive(self):
        size = LIMIT - 8 - 8 - RED_ZONE
        fns = {'entry': ['call   <leaf>', 'ret'],
               'leaf': [f'sub    ${size:#x},%rsp', f'add    ${size:#x},%rsp', 'ret']}
        # The service's own return address is charged by qualify().
        self.assertEqual(8 + bound(fns), LIMIT)

    def test_loops_converge_when_balanced(self):
        body = ['push   %rbx', 'test   %eax,%eax', 'jne    1004 <entry+0x4>', 'pop    %rbx', 'ret']
        self.assertEqual(bound({'entry': body}), 8 + RED_ZONE)

    def test_no_bound_without_proof(self):
        cases = {
            'indirect call': {'entry': ['call   *%rax', 'ret']},
            'indirect jump': {'entry': ['jmp    *0x18(%rip)        # 4010 <log_sink>']},
            'recursion': {'entry': ['call   <entry>', 'ret']},
            'unbalanced': {'entry': ['push   %rax', 'ret']},
            'dynamic frame': {'entry': ['sub    %rax,%rsp', 'ret']},
            'loaded stack pointer': {'entry': ['mov    %rax,%rsp', 'ret']},
            'below red zone': {'entry': ['mov    %rax,-0x88(%rsp)', 'ret']},
            'growing loop': {'entry': ['push   %rax', 'jmp .0']},
            'falls off': {'entry': ['nop']},
            'unknown import': {'entry': ['call   2000 <memcpy@plt>', 'ret']},
            'ifunc': {'entry': ['call   2000 <*ABS*+0xae0d0@plt>', 'ret']},
            'unmodelled': {'entry': ['enter  $0x10,$0x0', 'ret']},
            'leave without frame': {'entry': ['leave', 'ret']},
        }
        for name, fns in cases.items():
            with self.subTest(name):
                with self.assertRaises(Unbounded):
                    bound(fns)

    def test_reviews_bind_to_one_build(self):
        build = check.LIBC_2_44_ARCH
        fns = {'entry': ['call   *%rax', 'ret']}
        check.REVIEWED[(build, 0x1000)] = ('dead-call', 'test')
        try:
            self.assertEqual(bound(fns, build_id=build), RED_ZONE)
            with self.assertRaises(Unbounded):
                bound(fns, build_id='another-build')
        finally:
            del check.REVIEWED[(build, 0x1000)]

    def test_landing_jump_only_in_the_guards_jumpers(self):
        # __builtin_longjmp in a sanitizer host: the load of %rsp ends the path.
        jump = ['push   %rbp', 'mov    %rsp,%rbp', 'mov    0xa8(%rax),%rcx', 'mov    0x10(%rdx),%rsp',
                'mov    %rax,%rbp', 'jmp    *%rcx']
        for name in check.LANDING_JUMPS:
            with self.subTest(name):
                self.assertEqual(bound({name: jump}, root=name), 8 + RED_ZONE)
        with self.assertRaises(Unbounded):
            bound({'entry': jump})
        # Only in the executable itself, not in a shared object it loads.
        exe, lib = image({'entry': ['ret']}), image({'al_guard_trap': jump})
        with self.assertRaises(Unbounded):
            Checker([exe, lib]).bound(lib, lib.addr('al_guard_trap'))

    def test_unversioned_definition_interposes(self):
        # A sanitizer runtime defines mmap without a version; ld.so binds the
        # executable's mmap@GLIBC_2.2.5 to it, ahead of libc.
        def dynsym(*rows):
            return '\n'.join(f'{i}: {addr:016x} 0 FUNC {bind} DEFAULT {ndx} {name}'
                             for i, (addr, bind, ndx, name) in enumerate(rows, 1))
        exe = image({'entry': ['call   2000 <mmap@plt>', 'ret']})
        exe.symbols_from(dynsym((0, 'GLOBAL', 'UND', 'mmap@GLIBC_2.2.5')))
        asan = image({'mmap': ['jmp    *0x10(%rip)']})
        asan.name = 'libasan.so.8'
        asan.symbols_from(dynsym((asan.addr('mmap'), 'WEAK', '13', 'mmap')))
        libc = image({'mmap': ['ret']})
        libc.name = 'libc.so.6'
        libc.symbols_from(dynsym((libc.addr('mmap'), 'GLOBAL', '13', 'mmap@@GLIBC_2.2.5')))
        self.assertEqual(Checker([exe, libc]).bound(exe, exe.addr('entry'))[0], 8 + RED_ZONE)
        with self.assertRaises(Unbounded):
            Checker([exe, asan, libc]).bound(exe, exe.addr('entry'))
        # A definition of another version does not bind.
        other = image({'mmap': ['jmp    *0x10(%rip)']})
        other.name = 'libother.so'
        other.symbols_from(dynsym((other.addr('mmap'), 'GLOBAL', '13', 'mmap@@OTHER_1.0')))
        self.assertEqual(Checker([exe, other, libc]).bound(exe, exe.addr('entry'))[0], 8 + RED_ZONE)

    def test_dispatcher_may_not_enter_a_sanitizer_runtime(self):
        fns = {'al_guard_run': ['push   %rbp', 'mov    %rsp,%rbp', 'call   *%rax',
                                'call   <__asan_handle_no_return>', 'call   <al_guard_trap>'],
               '__asan_handle_no_return': ['ret'], 'al_guard_trap': ['ud2']}
        for entry in check.DISPATCH:
            fns[entry] = ['jmp    *0x8(%rsi)']
        img = image(fns)
        sites = check.dispatch_sites
        check.dispatch_sites = lambda: set(check.DISPATCH)
        try:
            with self.assertRaisesRegex(Unbounded, 'sanitizer runtime'):
                check.dispatch(Checker([img]), img)
            fns['al_guard_run'].remove('call   <__asan_handle_no_return>')
            img = image(fns)
            self.assertEqual(check.dispatch(Checker([img]), img), (8 + RED_ZONE, 8 + RED_ZONE))
            # An entry the sources pass that DISPATCH does not know is an unknown edge.
            check.dispatch_sites = lambda: set(check.DISPATCH) | {'call_unknown'}
            with self.assertRaisesRegex(Unbounded, 'unqualified guard entries'):
                check.dispatch(Checker([img]), img)
        finally:
            check.dispatch_sites = sites

    def test_record_lists_identity_and_every_service(self):
        text = record({'host_build_id': 'aa', 'loaded_build_ids': {'libc.so.6': 'bb'},
                       'limit_bytes': LIMIT, 'services_bytes': {'trap': 240, 'dispatch': 560}})
        self.assertEqual(text, 'agentlang-host-profile 1\nhost aa\nobject libc.so.6 bb\nlimit 262144\n'
                               'service dispatch 560\nservice trap 240\n')


if __name__ == '__main__':
    unittest.main()
