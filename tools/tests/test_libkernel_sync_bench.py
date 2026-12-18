import contextlib
import io
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import libkernel_sync_bench as bench


MARKER = "guest_kernel_sync_contention: ok"


def completed(stdout="", returncode=0, stderr=""):
    return subprocess.CompletedProcess(["bench"], returncode, stdout, stderr)


class RunTests(unittest.TestCase):
    def test_command_carries_the_scale_and_drops_empty_arms(self):
        stdout = MARKER + "\nmutex_mixed wall_ns=1 cpu_0=2\n"
        with mock.patch.object(bench.subprocess, "run", return_value=completed(stdout)) as run:
            bench.run(Path("bench.exe"), "", 1, "")
        self.assertEqual(run.call_args.args[0], ["bench.exe", "--bench", "--scale=1"])
        self.assertEqual(run.call_args.kwargs["timeout"], 300)
        self.assertEqual(run.call_args.kwargs["encoding"], "utf-8")
        self.assertEqual(run.call_args.kwargs["errors"], "replace")

    def test_command_carries_the_affinity_and_the_filter(self):
        stdout = MARKER + "\nmutex_mixed wall_ns=1 cpu_0=2\n"
        with mock.patch.object(bench.subprocess, "run", return_value=completed(stdout)) as run:
            bench.run(Path("bench.exe"), "0-3", 4, "mutex")
        self.assertEqual(run.call_args.args[0],
                         ["bench.exe", "--bench", "--scale=4", "--affinity=0-3", "--filter=mutex"])

    def test_a_non_zero_exit_is_reported_with_both_streams(self):
        stdout = MARKER + "\nmutex_mixed wall_ns=1000 cpu_0=900\n"
        with mock.patch.object(bench.subprocess, "run", return_value=completed(stdout, 3, "boom")):
            with self.assertRaises(RuntimeError) as raised:
                bench.run(Path("bench.exe"), "", 1, "")
        self.assertIn("--scale=1", str(raised.exception))
        self.assertIn("3", str(raised.exception))
        self.assertIn("boom", str(raised.exception))

    def test_a_run_without_the_contention_marker_is_rejected(self):
        stdout = "mutex_mixed wall_ns=1000 cpu_0=900\n"
        with mock.patch.object(bench.subprocess, "run", return_value=completed(stdout)):
            with self.assertRaises(RuntimeError) as raised:
                bench.run(Path("bench.exe"), "", 1, "")
        self.assertIn("mutex_mixed", str(raised.exception))

    def test_a_run_that_reports_no_scenario_names_the_filter(self):
        with mock.patch.object(bench.subprocess, "run", return_value=completed(MARKER + "\n")):
            with self.assertRaises(ValueError) as raised:
                bench.run(Path("bench.exe"), "", 1, "no-such-filter")
        self.assertIn("no benchmark scenarios matched", str(raised.exception))
        self.assertIn("'no-such-filter'", str(raised.exception))

    def test_rows_parse_into_named_metrics(self):
        stdout = "\n".join([
            MARKER,
            "mutex_mixed wall_ns=1000.5 cpu_0=900.0 late_us_p50=3.5",
            "spin_contended wall_ns=2000 cpu_0=1800 late_us_p50=7",
        ])
        with mock.patch.object(bench.subprocess, "run", return_value=completed(stdout)):
            rows = bench.run(Path("bench.exe"), "", 1, "")
        self.assertEqual(rows, {
            "mutex_mixed": {"wall_ns": 1000.5, "cpu_0": 900.0, "late_us_p50": 3.5},
            "spin_contended": {"wall_ns": 2000.0, "cpu_0": 1800.0, "late_us_p50": 7.0},
        })

    def test_lines_that_are_not_metrics_are_skipped(self):
        stdout = "\n".join([
            MARKER,
            "scenario",
            "scenario not-a-metric",
            "mutex_mixed wall_ns=1000",
            "trailing",
        ])
        with mock.patch.object(bench.subprocess, "run", return_value=completed(stdout)):
            rows = bench.run(Path("bench.exe"), "", 1, "")
        self.assertEqual(list(rows), ["mutex_mixed"])


class SpreadTests(unittest.TestCase):
    def test_spread_is_a_percentage_of_the_median(self):
        self.assertEqual(bench.spread([90.0, 100.0, 110.0]), 20.0)

    def test_a_zero_median_spreads_to_zero(self):
        self.assertEqual(bench.spread([0.0, 0.0, 0.0]), 0.0)


class MainTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.base = self.root / "base.exe"
        self.change = self.root / "change.exe"

    def argv(self, samples, arguments):
        return ["libkernel_sync_bench.py", "--base", str(self.base), "--change", str(self.change),
                "--runs", str(len(samples) // 2), *arguments]

    def run_main(self, samples, *arguments):
        with mock.patch.object(bench, "run", side_effect=samples), \
                mock.patch.object(sys, "argv", self.argv(samples, arguments)), \
                contextlib.redirect_stdout(io.StringIO()) as output, \
                contextlib.redirect_stderr(io.StringIO()):
            bench.main()
        return output.getvalue().splitlines()

    def exit_main(self, samples, *arguments):
        error = io.StringIO()
        with mock.patch.object(bench, "run", side_effect=samples), \
                mock.patch.object(sys, "argv", self.argv(samples, arguments)), \
                contextlib.redirect_stdout(io.StringIO()), \
                contextlib.redirect_stderr(error):
            with self.assertRaises(SystemExit) as raised:
                bench.main()
        return raised.exception.code, error.getvalue()

    def rows(self, wall, cpu, late=None, name="mutex_mixed"):
        metrics = {"wall_ns": wall, "cpu_0": cpu}
        if late is not None:
            metrics["late_us_p50"] = late
        return {name: metrics}

    def test_the_two_builds_alternate_which_one_runs_first(self):
        order = []

        def fake(executable, affinity, scale, select):
            order.append(Path(executable).name)
            return self.rows(100.0, 90.0)

        with mock.patch.object(bench, "run", side_effect=fake), \
                mock.patch.object(sys, "argv", self.argv([None, None, None, None], ())), \
                contextlib.redirect_stdout(io.StringIO()), \
                contextlib.redirect_stderr(io.StringIO()):
            bench.main()
        self.assertEqual(order, ["base.exe", "change.exe", "change.exe", "base.exe"])

    def test_a_zero_run_count_is_refused(self):
        error = io.StringIO()
        with mock.patch.object(sys, "argv", ["libkernel_sync_bench.py", "--base", str(self.base),
                                             "--change", str(self.change), "--runs", "0"]), \
                contextlib.redirect_stderr(error):
            with self.assertRaises(SystemExit) as raised:
                bench.main()
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("use at least one run", error.getvalue())

    def test_the_table_aggregates_every_sample(self):
        lines = self.run_main([self.rows(100.0, 10.0), self.rows(300.0, 10.0),
                               self.rows(100.0, 10.0), self.rows(200.0, 10.0),
                               self.rows(1000.0, 10.0), self.rows(2000.0, 10.0)])
        row = [line for line in lines if line.startswith("mutex_mixed") and "wall_ns" in line][0]
        self.assertEqual([float(field) for field in row.split()[2:]], [200.0, 450.0, 300.0, 633.3, 2.0])

    def test_a_metric_the_build_does_not_report_is_omitted(self):
        lines = self.run_main([self.rows(100.0, 90.0), self.rows(100.0, 90.0)])
        self.assertEqual([line.split()[1] for line in lines if line.startswith("mutex_mixed")],
                         ["wall_ns", "cpu_0"])
        self.assertFalse(any("late_us_p50" in line for line in lines))

    def test_a_zero_base_value_reports_a_zero_ratio(self):
        lines = self.run_main([self.rows(0.0, 50.0), self.rows(10.0, 25.0)])
        table = [line for line in lines if line.startswith("mutex_mixed")][0]
        self.assertEqual(float(table.split()[-1]), 0.0)

    def test_zero_baselines_do_not_distort_the_median_ratio(self):
        lines = self.run_main([self.rows(100, 50, 0), self.rows(100, 50, 5),
                               self.rows(100, 50, 0), self.rows(100, 50, 2),
                               self.rows(100, 50, 4), self.rows(100, 50, 16)])
        row = next(line for line in lines if "late_us_p50" in line)
        self.assertEqual(float(row.split()[-1]), 2.0)

    def test_the_header_names_every_column(self):
        lines = self.run_main([self.rows(100.0, 90.0), self.rows(100.0, 90.0)])
        self.assertEqual(lines[0].split(),
                         ["scenario", "metric", "base", "spread%", "change", "spread%", "change/base"])

    def test_a_failing_arm_exits_with_code_two(self):
        code, error = self.exit_main([self.rows(100.0, 90.0), RuntimeError("no marker")])
        self.assertEqual(code, 2)
        self.assertIn("run 1/1 change: no marker", error)

    def test_a_different_scenario_set_exits_with_code_two(self):
        code, error = self.exit_main([self.rows(100.0, 90.0), self.rows(100.0, 90.0, name="spin_contended")])
        self.assertEqual(code, 2)
        self.assertIn("scenario or metric set differs", error)

    def test_a_different_metric_set_exits_with_code_two(self):
        code, error = self.exit_main([self.rows(100.0, 90.0), self.rows(100.0, 90.0, late=3.5)])
        self.assertEqual(code, 2)
        self.assertIn("scenario or metric set differs", error)


if __name__ == "__main__":
    unittest.main()
