import gzip
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import investigate as tool


class InvestigationTests(unittest.TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.folder = Path(d.name)
        self.report = json.loads((Path(tool.__file__).resolve().parents[1] / "docs/run-report-fixtures/stop-none.json").read_bytes())
        self.recipe = dict(format="anyps5-recipe", version=1, run=dict(id=self.report["run"]["id"]),
                           anyps5=dict(commit=self.report["anyps5"]["commit"]), argv=["private"],
                           configFiles=["private"], environment={"example": "private"},
                           input=dict(live=False, recording="anyps5-pad.txt", keyboardIgnored=True, recordingTruncated=False,
                                      script=None, record=None, replay=None, scriptLoopMs=None))

    def inputs(self, n):
        report, recipe, pad = [self.folder / (key + str(n)) for key in ("report", "recipe", "pad")]
        report.write_bytes(gzip.compress(json.dumps(self.report).encode()))
        recipe.write_text(json.dumps(self.recipe))
        pad.write_bytes(b"private")
        return [report, recipe, pad]

    def test_no_raw_values(self):
        paths = self.inputs(1)
        out = tool.report_matrix([paths, paths])
        self.assertEqual(out["duplicates"], 1)
        self.assertNotIn("private", json.dumps(out))
        self.assertNotIn(self.recipe["run"]["id"], json.dumps(out))
        self.assertEqual(out["runs"][0]["recording"], "supplied")

    def test_mismatch(self):
        for change in (dict(version=True), dict(version=2), dict(run=dict(id="b" * 32)), dict(anyps5=dict(commit=None))):
            with self.assertRaises(ValueError):
                tool.investigation_recipe(dict(self.recipe, **change), self.report["run"]["id"], self.report["anyps5"]["commit"])

    def content_pair(self, content_ids, change_stage=False):
        reports = []
        for index, content_id in enumerate(content_ids, 1):
            run_id = format(index, "x") * 32
            commit = format(index, "x") * 40
            self.report["run"]["id"] = run_id
            self.report["anyps5"]["commit"] = commit
            self.report["game"]["contentId"] = content_id
            if change_stage and index == 2:
                self.report["run"]["stage"] = "starts"
            self.recipe["run"]["id"] = run_id
            self.recipe["anyps5"]["commit"] = commit
            reports.append(self.inputs(index))
        return reports

    def test_content_id_mismatch_is_private_and_blocks_planning(self):
        content_ids = ("UP9000-PPSA12345_00-EXAMPLE00000000A", "UP9000-PPSA12345_00-EXAMPLE00000000B")
        output = tool.report_matrix(self.content_pair(content_ids, change_stage=True))
        self.assertIn("contentId", output["changed_fields"])
        self.assertIn("contentId", output["comparison_limits"])
        self.assertNotIn(content_ids[0], json.dumps(output))
        self.assertNotIn(content_ids[1], json.dumps(output))
        with patch.object(tool.subprocess, "run") as run, patch.object(tool.subprocess, "check_output") as check_output:
            with self.assertRaisesRegex(ValueError, "comparison gaps"):
                tool.regression_plan(output)
            run.assert_not_called()
            check_output.assert_not_called()

    def test_equal_content_ids_add_no_limit_and_missing_ids_are_unverified(self):
        content_id = "UP9000-PPSA12345_00-EXAMPLE00000000A"
        equal = tool.report_matrix(self.content_pair((content_id, content_id)))
        self.assertNotIn("contentId", equal["changed_fields"])
        self.assertNotIn("contentId unverified", equal["comparison_limits"])
        self.assertNotIn(content_id, json.dumps(equal))
        missing = tool.report_matrix(self.content_pair((content_id, None)))
        self.assertNotIn("contentId", missing["changed_fields"])
        self.assertIn("contentId unverified", missing["comparison_limits"])
        self.assertNotIn(content_id, json.dumps(missing))

    def test_cli_identifies_mismatched_recipe_without_private_values(self):
        import subprocess

        runs = []
        for index, run_id in enumerate(("a" * 32, "b" * 32), 1):
            self.report["run"]["id"] = run_id
            self.recipe["run"]["id"] = run_id
            runs.append(self.inputs(index))
        recipe_path = runs[1][1]
        recipe = json.loads(recipe_path.read_text())
        recipe["run"]["id"] = "c" * 32
        recipe_path.write_text(json.dumps(recipe))
        command = [sys.executable, tool.__file__]
        for paths in runs:
            command.extend(("--run", *(str(path) for path in paths)))
        result = subprocess.run(command, capture_output=True, text=True, encoding="utf-8")
        self.assertEqual(result.returncode, 2)
        self.assertIn("error: run 2 recipe: recipe mismatch", result.stderr)
        self.assertNotIn(str(self.folder), result.stderr)
        self.assertNotIn("private", result.stderr)
        self.assertEqual(result.stdout, "")

    def test_git_range_failure_is_bounded_and_keeps_plan_output(self):
        from contextlib import redirect_stderr, redirect_stdout
        from io import StringIO

        self.recipe["configFiles"] = []
        runs = []
        for index, run_id in enumerate(("a" * 32, "b" * 32), 1):
            self.report["run"]["id"] = run_id
            self.recipe["run"]["id"] = run_id
            runs.append(self.inputs(index))
        command = ["investigate.py"]
        for paths in runs:
            command.extend(("--run", *(str(path) for path in paths)))
        command.append("--plan")
        stdout = StringIO()
        stderr = StringIO()
        failure = tool.subprocess.CalledProcessError(1, ["git"])
        with patch.object(tool.sys, "argv", command), patch.object(tool, "regression_plan", side_effect=failure), \
                redirect_stdout(stdout), redirect_stderr(stderr):
            status = tool.main()
        self.assertEqual(status, 2)
        self.assertIn("runs 1 and 2 Git range: unavailable or invalid", stderr.getvalue())
        self.assertNotIn("private", stderr.getvalue())
        output = json.loads(stdout.getvalue())
        self.assertEqual(len(output["runs"]), 2)
        self.assertEqual(output["plan"], dict(available=False, reason="local revision range unavailable"))

    def test_partial(self):
        a = self.inputs(1)
        self.recipe["run"]["id"] = self.report["run"]["id"] = "a" * 32
        self.recipe["input"]["recordingTruncated"] = True
        self.recipe["environment"]["example"] = "different"
        out = tool.report_matrix([a, self.inputs(2)])
        self.assertIn("environment", out["changed_fields"])
        self.assertIn("missing or truncated input", out["comparison_limits"])
        with self.assertRaises(ValueError):
            tool.regression_plan(out)

    def test_duplicate_keys_and_truncation(self):
        with self.assertRaises(ValueError):
            tool.document(b'{"version":1,"version":2}')
        p = self.inputs(1)[0]
        p.write_bytes(p.read_bytes()[:-1])
        with self.assertRaises(EOFError):
            tool.read_capture(p)

    def test_no_implicit_input(self):
        paths = self.inputs(1)
        self.assertEqual(tool.observation(paths[:2])[1]["recording"], "missing")
        self.recipe["input"]["recording"] = "../private"
        with self.assertRaises(ValueError):
            tool.observation(self.inputs(2))

    def test_distinct_titles(self):
        self.report["missing"]["functions"] = [dict(name="sceExample", library="libExample", calls=3)]
        a = self.inputs(1)
        self.report["run"]["id"] = "b" * 32
        b = self.inputs(2)
        self.report["run"]["id"] = "c" * 32
        self.report["game"]["titleId"] = "PPSA54321"
        c = self.inputs(3)
        output = tool.report_matrix([[a[0]], [a[0]], [b[0]], [c[0]]])
        group = output["missing_calls"][0]
        self.assertEqual(group["inputs"], [1, 3, 4])
        self.assertEqual(group["titles"], 2)
        self.assertEqual(group["observations"], 3)

    def test_baseline_compares_every_other_run_independently(self):
        reports = []
        for index, host in enumerate(("linux", "linux", "windows"), 1):
            run_id = format(index, "x") * 32
            self.report["run"]["id"] = run_id
            self.report["system"]["os"] = host
            self.report["run"]["incomplete"] = index == 3
            self.recipe["run"]["id"] = run_id
            reports.append(self.inputs(index))
        output = tool.report_matrix([[paths[0], paths[1], paths[2]] for paths in reports], baseline=1)
        comparisons = output["comparisons"]
        self.assertEqual([item["input"] for item in comparisons], [2, 3])
        self.assertEqual(comparisons[0]["changed_fields"], [])
        self.assertEqual(comparisons[0]["comparison_limits"], ["config file contents unverified"])
        self.assertEqual(comparisons[1]["changed_fields"], ["host"])
        self.assertEqual(comparisons[1]["comparison_limits"],
                         ["config file contents unverified", "host", "unknown or incomplete run conditions"])

    def test_guest_exit_code_change(self):
        self.recipe["configFiles"] = []
        a = self.inputs(1)
        self.recipe["run"]["id"] = self.report["run"]["id"] = "b" * 32
        self.recipe["anyps5"]["commit"] = self.report["anyps5"]["commit"] = "c" * 40
        for code in (0, None, 1, -2147483648, 4294967295):
            with self.subTest(code=code):
                self.report["run"]["exitCode"] = code
                output = tool.report_matrix([a, self.inputs(2)])
                self.assertEqual([row["exit_code"] for row in output["runs"]], [0, code])
                self.assertEqual(output["comparison_limits"], [])
                with patch.object(tool.subprocess, "run") as run, patch.object(
                        tool.subprocess, "check_output", return_value="d" * 40):
                    if code in (None, 0):
                        with self.assertRaisesRegex(ValueError, "no observed"):
                            tool.regression_plan(output)
                        run.assert_not_called()
                    else:
                        self.assertEqual(tool.regression_plan(output)["untested"], ["d" * 40])
        for code in (True, "1", 1.5, -2147483649, 4294967296):
            self.report["run"]["exitCode"] = code
            with self.subTest(code=code), self.assertRaisesRegex(ValueError, "exitCode"):
                tool.observation(self.inputs(2))

    def test_changed_quit_provenance(self):
        self.recipe["configFiles"] = []
        a = self.inputs(1)
        self.recipe["run"]["id"] = self.report["run"]["id"] = "b" * 32
        self.recipe["anyps5"]["commit"] = self.report["anyps5"]["commit"] = "c" * 40
        self.report["stop"]["reason"] = "quit-requested"
        self.report["run"]["exitCode"] = 3
        b = self.inputs(2)
        output = tool.report_matrix([a, b])
        self.assertEqual([row["stop_reason"] for row in output["runs"]], ["guest-exit", "quit-requested"])
        self.assertEqual(output["comparison_limits"], ["host requested quit in only one run"])
        with self.assertRaisesRegex(ValueError, "comparison gaps"):
            tool.regression_plan(output)

        self.report["run"]["exitCode"] = 0
        self.recipe["run"]["id"] = self.report["run"]["id"] = "e" * 32
        self.recipe["anyps5"]["commit"] = self.report["anyps5"]["commit"] = "f" * 40
        output = tool.report_matrix([b, self.inputs(3)])
        with self.assertRaisesRegex(ValueError, "no observed"):
            tool.regression_plan(output)

    def test_midpoint(self):
        a = dict(stage="loads", exit="abort", stop="other", commit="a" * 40)
        b = dict(a, stage="starts", commit="b" * 40)
        with patch.object(tool.subprocess, "run") as run, patch.object(tool.subprocess, "check_output", return_value="c" * 40):
            result = tool.regression_plan(dict(runs=[a, b], comparison_limits=[]))
            self.assertEqual(result["untested"], ["c" * 40])
            self.assertEqual(run.call_args.args[0][:3], ["git", "merge-base", "--is-ancestor"])

    def test_unavailable_plan_keeps_matrix_and_exits_nonzero(self):
        import subprocess

        self.recipe["configFiles"] = []
        paths = []
        for index in (1, 2):
            run_id = format(index, "x") * 32
            self.report["run"]["id"] = run_id
            self.recipe["run"]["id"] = run_id
            paths.append(self.inputs(index))
        command = [sys.executable, tool.__file__]
        for run in paths:
            command.extend(("--run", *(str(path) for path in run)))
        result = subprocess.run(command + ["--plan"], capture_output=True, text=True, encoding="utf-8")
        self.assertEqual(result.returncode, 2, result.stderr)
        output = json.loads(result.stdout)
        self.assertEqual(len(output["runs"]), 2)
        self.assertEqual(output["plan"], dict(available=False, reason="no observed stage, exit or stop change"))


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        import os
        import subprocess
        import tempfile

        report = json.loads((Path(tool.__file__).resolve().parents[1] / "docs/run-report-fixtures/stop-none.json").read_bytes())
        recipe = dict(format="anyps5-recipe", version=1, run=dict(id=report["run"]["id"]),
                      anyps5=dict(commit=report["anyps5"]["commit"]), argv=["private"], configFiles=["private"],
                      environment={"example": "private"},
                      input=dict(live=False, recording="anyps5-pad.txt", keyboardIgnored=True, recordingTruncated=False,
                                 script=None, record=None, replay=None, scriptLoopMs=None))
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            report_path = folder / "report.json.gz"
            recipe_path = folder / "recipe.json"
            pad_path = folder / "pad.txt"
            report_path.write_bytes(gzip.compress(json.dumps(report).encode()))
            recipe_path.write_text(json.dumps(recipe), encoding="utf-8")
            pad_path.write_bytes(b"private")
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                result = subprocess.run([sys.executable, tool.__file__, "--run", str(report_path), str(recipe_path), str(pad_path)],
                                        stdout=write_fd, stderr=subprocess.PIPE)
            finally:
                os.close(write_fd)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stderr, b"")

    def test_write_stdout_ignores_absent_stdout(self):
        original = tool.sys.stdout
        try:
            tool.sys.stdout = None
            tool.write_stdout("output")
        finally:
            tool.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = tool.sys.stdout
        try:
            broken = BrokenPipe()
            tool.sys.stdout = broken
            with patch.object(tool.os, "open", side_effect=OSError(24, "too many open files")):
                tool.write_stdout("output")
            self.assertIsNot(tool.sys.stdout, broken)
            tool.sys.stdout.flush()
        finally:
            tool.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        import os

        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = tool.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            tool.sys.stdout = broken
            with patch.object(tool.os, "open", return_value=devnull), \
                    patch.object(tool.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                tool.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(tool.sys.stdout, broken)
            tool.sys.stdout.flush()
        finally:
            tool.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
