import unittest

from check import LIMIT, admitted, bound, inspect


class ServiceBoundTest(unittest.TestCase):
    def test_limit_is_transitive_and_inclusive(self):
        usage = {'entry': (0, 'static'), 'service': (LIMIT - 2 * 144, 'static')}
        graph = {'entry': inspect('entry', ['jmp 20 <service>'], usage),
                 'service': inspect('service', ['ret'], usage)}
        value = bound('entry', graph, set())
        self.assertEqual(value, LIMIT)
        self.assertTrue(admitted({'entry': value}, True))
        self.assertFalse(admitted({'entry': value}, False))
        graph['service']['frame'] += 1
        self.assertFalse(admitted({'entry': bound('entry', graph, set())}, True))

    def test_no_finite_bound_through_unreviewed_callee(self):
        usage = {'entry': (0, 'static'), 'service': (8, 'static')}
        graph = {'entry': inspect('entry', ['call 20 <service>', 'ret'], usage)}
        for instructions in (['call *%rax', 'ret'], ['jmp *0x18(%rip) # log_sink'],
                             ['jmp 10 <entry>'], ['jmp 30 <memcpy@plt>'],
                             ['mov %rax,%rsp', 'ret'], ['mov -0x80000(%rsp),%rax', 'ret'],
                             ['push %rax'], []):
            with self.subTest(instructions=instructions):
                graph['service'] = inspect('service', instructions, usage)
                self.assertIsNone(bound('entry', graph, set()))
                self.assertFalse(admitted({'entry': None}, True))
        usage['service'] = (8, 'dynamic')
        graph['service'] = inspect('service', ['ret'], usage)
        self.assertIsNone(bound('entry', graph, set()))


if __name__ == '__main__':
    unittest.main()
