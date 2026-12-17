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

    def test_midpoint(self):
        a = dict(stage="loads", exit="abort", stop="other", commit="a" * 40)
        b = dict(a, stage="starts", commit="b" * 40)
        with patch.object(tool.subprocess, "run") as run, patch.object(tool.subprocess, "check_output", return_value="c" * 40):
            result = tool.regression_plan(dict(runs=[a, b], comparison_limits=[]))
            self.assertEqual(result["untested"], ["c" * 40])
            self.assertEqual(run.call_args.args[0][:3], ["git", "merge-base", "--is-ancestor"])


if __name__ == "__main__":
    unittest.main()
