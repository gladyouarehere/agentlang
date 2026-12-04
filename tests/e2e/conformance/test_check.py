from decimal import Decimal
import unittest

from check import expect_value


class StateComparison(unittest.TestCase):
    def test_partial_objects_in_arrays_and_exact_snapshots(self):
        actual = {"rows": [{"value": 1, "other": 2}]}
        expected = {"rows": [{"value": 1}]}
        expect_value(actual, expected, "state", allow_extra_fields=True)
        with self.assertRaisesRegex(SystemExit, r"state after rejection\.rows\[0\]"):
            expect_value(actual, expected, "state after rejection")

    def test_fixture_must_match_value_type_and_array_length(self):
        for actual, expected in [
            ("Ready", "Active"),
            ("Active", {}),
            ([1, 2], [1]),
            ({"other": 1}, {"value": 1}),
            (True, 1),
            (9007199254740993, Decimal("9007199254740992.0")),
        ]:
            with self.subTest(actual=actual, expected=expected), self.assertRaises(SystemExit):
                expect_value(actual, expected, "state", allow_extra_fields=True)
