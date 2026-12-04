import json
from pathlib import Path
import unittest

from report import Invalid, validate


class ReportValidation(unittest.TestCase):
    def setUp(self):
        self.doc = json.loads(Path(__file__).with_name("reference-run.json").read_text())
        # Synthetic guard samples: the saved run predates separate wall and CPU timings.
        for row in self.doc["guard"]:
            row.update(ns_per_call=60, wall_ns_per_call=80, budget_basis="measured", within_budget=False)
        self.guard = self.doc["guard"][0]
        self.guard.update(budget_basis="max_clock", cpu_mhz=3000, cpu_max_mhz=3000,
                          cycles_per_call=180, ns_at_max_clock=60)

    def test_complete_even_when_over_budget(self):
        validate(self.doc, "full")
        self.doc["mode"] = "quick"
        for key in ("pause", "snapshot_clone", "patch_latency", "checkpoint"):
            self.doc[key] = [row for row in self.doc[key] if row["state"] != "100MiB"]
        validate(self.doc, "quick")

    def test_full_requires_each_large_pause(self):
        rows = self.doc["pause"]
        for row in [r for r in rows if r["state"] == "100MiB"]:
            with self.subTest(case=row["case"]):
                rows.remove(row)
                with self.assertRaisesRegex(Invalid, row["case"] + "/100MiB"):
                    validate(self.doc, "full")
                rows.append(row)

    def test_eval_requires_both_statistics_in_ms(self):
        ev = self.doc["eval"]
        for key in ("host_roundtrip_ms", "cli_roundtrip_ms"):
            stats = ev.pop(key)
            with self.assertRaisesRegex(Invalid, key):
                validate(self.doc, "full")
            ev[key] = stats
            for stat in ("median", "p95"):
                value = stats.pop(stat)
                with self.assertRaisesRegex(Invalid, key + ": missing " + stat):
                    validate(self.doc, "full")
                stats[stat] = value

    def test_guard_requires_current_measurements(self):
        for key in ("wall_ns_per_call", "budget_basis", "cpu_mhz", "cpu_max_mhz",
                    "cycles_per_call", "ns_at_max_clock"):
            value = self.guard.pop(key)
            with self.assertRaisesRegex(Invalid, "missing " + key):
                validate(self.doc, "full")
            self.guard[key] = value

    def test_scored_rows_require_a_boolean_verdict(self):
        for section in ("steady_state", "guard", "patch_latency", "pause"):
            row = next(r for r in self.doc[section] if r["within_budget"] is not None)
            original = row["within_budget"]
            for value in ("false", 0, None):
                with self.subTest(section=section, value=value):
                    row["within_budget"] = value
                    with self.assertRaisesRegex(Invalid, "within_budget"):
                        validate(self.doc, "full")
            row["within_budget"] = original

    def test_unscored_rows_cannot_claim_a_verdict(self):
        for section in ("patch_latency", "pause"):
            row = next(r for r in self.doc[section] if r["within_budget"] is None)
            with self.subTest(section=section):
                row["within_budget"] = True
                with self.assertRaisesRegex(Invalid, "within_budget"):
                    validate(self.doc, "full")
            row["within_budget"] = None

    def test_latency_requires_measured_cli_time_and_scored_budget(self):
        row = next(r for r in self.doc["patch_latency"] if r["kind"] == "code_only")
        for key in ("cli_patch_ms_median", "budget_submit_to_commit_ms"):
            with self.subTest(key=key):
                value = row.pop(key)
                with self.assertRaisesRegex(Invalid, key):
                    validate(self.doc, "full")
                row[key] = value


if __name__ == "__main__":
    unittest.main()
