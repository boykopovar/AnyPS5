import contextlib
import io
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import relinker_benchmark as benchmark


class ReportTests(unittest.TestCase):
    def measurement(self, outputs):
        return benchmark.Measurement(1, 1, 1, 0, outputs)

    def test_report_identifies_changed_missing_and_added_outputs_by_run(self):
        reference = {"output.elf": "a" * 64, "registry.bin": "b" * 64}
        results = {
            0: [self.measurement(reference), self.measurement({**reference, "extra.bin": "c" * 64})],
            1: [self.measurement({"output.elf": "a" * 64}),
                self.measurement({"output.elf": "d" * 64, "registry.bin": "b" * 64})],
        }
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            benchmark.report(["base", "candidate"], results, False)

        lines = output.getvalue().splitlines()
        self.assertIn("output mismatch round 1 arm 1 missing registry.bin sha256 " + "b" * 64, lines)
        self.assertIn("output mismatch round 2 arm 0 added extra.bin sha256 " + "c" * 64, lines)
        self.assertIn("output mismatch round 2 arm 1 changed output.elf sha256 " + "a" * 64 + " -> " + "d" * 64, lines)
        self.assertEqual(lines[-1], "outputs identical across runs and arms: NO")
        self.assertLess(lines.index(next(line for line in lines if "round 1" in line)),
                        lines.index(next(line for line in lines if "round 2" in line)))

    def test_equivalent_outputs_keep_the_existing_success_summary(self):
        outputs = {"output.elf": "a" * 64}
        results = {0: [self.measurement(outputs)], 1: [self.measurement(dict(outputs))]}
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            benchmark.report(["base", "candidate"], results, True)
        self.assertNotIn("output mismatch", output.getvalue())
        self.assertTrue(output.getvalue().endswith("outputs identical across runs and arms: yes\n"))


if __name__ == "__main__":
    unittest.main()
