from contextlib import ExitStack
import json
import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import report_triage as subject


class ReportTests(unittest.TestCase):
    def fixture(self, name):
        return json.loads((Path(__file__).resolve().parents[2] / "docs/run-report-fixtures" /
                           ("stop-" + name + ".json")).read_text(encoding="utf-8"))

    def annotation_tree(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        root = Path(stack.enter_context(TemporaryDirectory())).resolve()
        prx = root / "core/libs/prx"
        prx.mkdir(parents=True)
        debt = root / "docs/dev/debt"
        debt.mkdir(parents=True)
        stack.enter_context(patch.object(subject.nid_names, "ROOT", root))
        stack.enter_context(patch.object(subject.nid_names, "PRX", prx))
        return prx, debt

    def test_identifiers(self):
        prx, debt = self.annotation_tree()
        nid = "0ihbCSHhEcA"
        (prx / "exports.cpp").write_text(f'APS5_EXPORT("{nid}", unknown_nid_no_patch);', encoding="utf-8")
        (debt / "libTest.md").write_text("sceTestArray\n`sceTest`", encoding="utf-8")
        rows = [dict(library="libTest", function=f) for f in (nid, "sceTest")]
        subject.annotate(rows, {})
        self.assertEqual(rows[0]["nid"], nid)
        self.assertEqual(rows[1]["debt_lines"], [2])

    def test_debt_labels(self):
        _, debt = self.annotation_tree()
        (debt.parent / "README.md").write_text("sceMissing", encoding="utf-8")
        (debt / "foo").mkdir()
        (debt / "foo/bar.md").write_text("sceMissing", encoding="utf-8")
        (debt / "a..b.md").write_text("sceMissing", encoding="utf-8")
        (debt / "libSafe.md").write_text("header\nsceMissing", encoding="utf-8")
        for label in ("../README", "foo/bar", r"foo\bar", "a..b", "bad:name", "absent", "libSafe"):
            with self.subTest(label=label):
                report = self.fixture("missing-function")
                report["stop"]["message"] = f"Called {label} sceMissing, which is not implemented."
                rows = subject.analyze([report], {})["priority"]
                with patch.object(Path, "read_text", autospec=True, side_effect=Path.read_text) as read:
                    subject.annotate(rows, {})
                self.assertEqual([r["debt_lines"] for r in rows if r["library"] == label],
                                 [[2] if label == "libSafe" else []])
                if label != "libSafe":
                    read.assert_not_called()

    def test_debt_escape(self):
        _, debt = self.annotation_tree()
        outside = debt.parent / "README.md"
        outside.write_text("sceMissing", encoding="utf-8")
        rows = [dict(library="libEscape", function="sceMissing")]
        with patch.object(Path, "resolve", autospec=True, side_effect=[debt, outside]):
            subject.annotate(rows, {})
        self.assertEqual(rows[0]["debt_lines"], [])

    def test_symbols(self):
        prx, debt = self.annotation_tree()
        name = "libSceAudioOutUnknown_0Oz9yG27ovw"
        nid = "0Oz9yG27ovw"
        (prx / "exports.cpp").write_text(
            f'APS5_EXPORT("{nid}", {name}_nid_no_patch);\n'
            'int APS5_VABI sceOrdinary() {}\n', encoding="utf-8")
        (debt / "libSceAudioOut.md").write_text("sceOrdinary\nsceResolved\n", encoding="utf-8")
        rows = [dict(library="libSceAudioOut", function=f) for f in (name, nid, "sceOrdinary")]
        subject.annotate(rows, {nid: "sceResolved"})
        for row in rows[:2]:
            self.assertEqual((row["nid"], row["symbol"], row["debt_lines"]), (nid, "sceResolved", [2]))
            self.assertEqual(row["sources"], [dict(nid=nid, name=name + "_nid_no_patch",
                                                   path="core/libs/prx/exports.cpp")])
        self.assertEqual(rows[2]["nid"], subject.nid_names.compute_nid("sceOrdinary"))
        self.assertEqual(rows[2]["debt_lines"], [1])
        self.assertEqual(rows[2]["sources"][0]["name"], "sceOrdinary")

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
