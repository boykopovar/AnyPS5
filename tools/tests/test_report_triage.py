import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import report_triage as subject


class ReportTests(unittest.TestCase):
    def fixture(self, name):
        return json.loads((Path(__file__).resolve().parents[2] / "docs/run-report-fixtures" /
                           ("stop-" + name + ".json")).read_text(encoding="utf-8"))

    def test_caught(self):
        report = self.fixture("missing-function")
        report["stop"] = self.fixture("none")["stop"]
        self.assertEqual(subject.analyze([report], {})["priority"][0]["fatal_titles"], 0)

    def test_repeat(self):
        report = self.fixture("missing-function")
        other = self.fixture("missing-function")
        other["run"]["id"] = "0" * 32
        other["game"]["contentVersion"] = "2"
        result = subject.analyze([report, report, other], {})
        self.assertEqual(len(result["runs"]), 2)
        self.assertEqual(result["priority"][0]["fatal_titles"], 1)
        self.assertEqual(result["priority"][0]["versions"], 2)

    def test_conflict(self):
        report = self.fixture("crash")
        with self.assertRaises(ValueError):
            subject.analyze([report, dict(report, system={})], {})

    def test_cluster(self):
        reports = [self.fixture("crash") for _ in range(3)]
        stacks = {}
        for index, report in enumerate(reports):
            key = report["run"]["id"] = str(index) * 32
            stacks[key] = ["0x%x" % index, "module+0x%x" % (index // 2)]
        self.assertEqual([r["reports"] for r in subject.analyze(reports, stacks)["crashes"]], [2, 1])


if __name__ == "__main__":
    unittest.main()
