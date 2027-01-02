import io
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import progress


def excessive_nesting():
    depth = sys.getrecursionlimit() + 64
    for _ in range(8):
        try:
            json.loads("[" * depth + "]" * depth)
        except RecursionError:
            return "[" * (depth + 128) + "]" * (depth + 128)
        depth *= 2
    raise AssertionError("JSON decoder accepted every bounded nesting probe")


SHADER_SOURCE = {"isa": "AMD RDNA 2", "instructions": {"total": 5, "decoded": 3, "translated": 1},
                 "dpp": {"total": 2, "decoded": 1}, "unsupported_throws": 3, "forms": [], "untranslated": [],
                 "throw_areas": [], "throw_sites": [], "formats": {"total": 0, "sampled": 0, "buffer": 0, "host": 0}}


class ProgressSnapshotTests(unittest.TestCase):
    def test_library_counters_reject_invalid_types_and_negative_values(self):
        for field in ("done", "todo"):
            for value in (None, True, False, "1", 1.5, [], {}, -1, float("nan"), float("inf")):
                with self.subTest(field=field, value=value):
                    snapshot = self.snapshot()
                    snapshot["libraries"]["groups"] = [{"name": "libExample", "done": 0, "todo": 0, field: value}]
                    self.assert_rejected(snapshot, f"libraries.groups[0].{field} must be a non-negative integer")

    def test_library_counter_validation_preserves_optional_and_large_counts(self):
        groups = [{"name": "libLegacy"}, {"name": "libHalf", "done": 1},
                  {"name": "libShared", "shared_sources": "libExample"},
                  {"name": "libEmpty", "done": 0, "todo": 0},
                  {"name": "libLarge", "done": 10**200, "todo": 10**200}]
        snapshot = self.snapshot()
        snapshot["libraries"]["groups"] = groups
        with tempfile.TemporaryDirectory() as directory:
            before, after = Path(directory) / "before.json", Path(directory) / "after.json"
            before.write_text(json.dumps(self.snapshot()), encoding="utf-8")
            after.write_text(json.dumps(snapshot), encoding="utf-8")
            output = io.StringIO()
            with patch("sys.stdout", output):
                self.assertEqual(progress.main(["--compare", str(before), str(after)]), 0)
            self.assertIn("Counts unavailable", output.getvalue())
            self.assertIn("Shared sources", output.getvalue())
            self.assertIn("No exports", output.getvalue())
            self.assertIn("50.00%", output.getvalue())

    def snapshot(self):
        return {"libraries": {"percent": 0, "groups": []}, "shaders": {"percent": 0, "groups": []}}

    def assert_rejected(self, snapshot, message):
        for position in (0, 1):
            with self.subTest(position=position), tempfile.TemporaryDirectory() as directory:
                paths = [Path(directory) / "base snapshot.json", Path(directory) / "head snapshot.json"]
                snapshots = [self.snapshot(), self.snapshot()]
                snapshots[position] = snapshot
                for path, data in zip(paths, snapshots):
                    path.write_text(json.dumps(data), encoding="utf-8")
                stdout, stderr = io.StringIO(), io.StringIO()
                with patch("sys.stdout", stdout), patch("sys.stderr", stderr):
                    with self.assertRaises(SystemExit) as raised:
                        progress.main(["--compare", *map(str, paths)])
                self.assertEqual(raised.exception.code, 2)
                self.assertEqual(stdout.getvalue(), "")
                self.assertIn(str(paths[position]), stderr.getvalue())
                self.assertIn(message, stderr.getvalue())
                self.assertNotIn("Traceback", stderr.getvalue())

    def test_deeply_nested_snapshots_are_usage_errors(self):
        for position in (0, 1):
            with self.subTest(position=position), tempfile.TemporaryDirectory() as directory:
                paths = [Path(directory) / "base snapshot.json", Path(directory) / "head snapshot.json"]
                for path in paths:
                    path.write_text(json.dumps(self.snapshot()), encoding="utf-8")
                paths[position].write_text(excessive_nesting(), encoding="utf-8")
                stdout, stderr = io.StringIO(), io.StringIO()
                with patch("sys.stdout", stdout), patch("sys.stderr", stderr):
                    with self.assertRaises(SystemExit) as raised:
                        progress.main(["--compare", *map(str, paths)])
                self.assertEqual(raised.exception.code, 2)
                self.assertEqual(stdout.getvalue(), "")
                self.assertIn(str(paths[position]), stderr.getvalue())
                self.assertNotIn("must be an object", stderr.getvalue())
                self.assertNotIn("Traceback", stderr.getvalue())

    def test_non_object_snapshots_are_usage_errors(self):
        for snapshot in (None, [], "progress", 7, True):
            with self.subTest(snapshot=snapshot):
                self.assert_rejected(snapshot, "snapshot must be an object")

    def test_sections_must_be_present_objects(self):
        for section in ("libraries", "shaders"):
            for value in (None, [], "progress", 7):
                with self.subTest(section=section, value=value):
                    snapshot = self.snapshot()
                    snapshot[section] = value
                    self.assert_rejected(snapshot, section + " must be an object")
            snapshot = self.snapshot()
            del snapshot[section]
            self.assert_rejected(snapshot, section + " must be an object")

    def test_groups_must_be_lists_of_named_objects(self):
        for section in ("libraries", "shaders"):
            for groups in (None, {}, "groups", [None], ["group"], [{}], [{"name": []}]):
                with self.subTest(section=section, groups=groups):
                    snapshot = self.snapshot()
                    snapshot[section]["groups"] = groups
                    self.assert_rejected(snapshot, section + ".groups")
            snapshot = self.snapshot()
            del snapshot[section]["groups"]
            self.assert_rejected(snapshot, section + ".groups")

    def test_symbol_lists_cannot_be_strings_or_unhashable_values(self):
        for field in ("done_names", "todo_names", "inert_names"):
            for value in ("Ready", None, {}, [7], [["Ready"]]):
                with self.subTest(field=field, value=value):
                    snapshot = self.snapshot()
                    snapshot["libraries"]["groups"] = [{"name": "libSceExample", field: value}]
                    self.assert_rejected(snapshot, "." + field + " must be a list of strings")

    def test_shared_source_owners_must_be_strings(self):
        for value in (None, [], {}, 7, True):
            with self.subTest(value=value):
                snapshot = self.snapshot()
                snapshot["libraries"]["groups"] = [{"name": "libSceExample.native", "shared_sources": value}]
                self.assert_rejected(snapshot, ".shared_sources must be a string")

    def test_percentages_must_be_finite_numbers_in_range(self):
        for section in ("libraries", "shaders"):
            for value in (None, "0", True, [], {}, -1, 101, float("nan"), float("inf"), -float("inf")):
                with self.subTest(section=section, value=value):
                    snapshot = self.snapshot()
                    snapshot[section]["percent"] = value
                    self.assert_rejected(snapshot, section + ".percent")
            snapshot = self.snapshot()
            del snapshot[section]["percent"]
            self.assert_rejected(snapshot, section + ".percent")

    def test_snapshot_rejects_inconsistent_counts_and_symbol_sets(self):
        counts = (
            ({"done": True}, ".done must be a non-negative integer"),
            ({"done": "1"}, ".done must be a non-negative integer"),
            ({"total": -1}, ".total must be a non-negative integer"),
            ({"total": 1.5}, ".total must be a non-negative integer"),
            ({"done": 2, "total": 1}, ".done must not exceed total"),
        )
        symbols = (
            ({"done_names": ["Ready", "Ready"]}, ".done_names contains duplicate symbols"),
            ({"todo_names": ["Pending", "Pending"]}, ".todo_names contains duplicate symbols"),
            ({"inert_names": ["Stub", "Stub"]}, ".inert_names contains duplicate symbols"),
            ({"done_names": ["Flip"], "todo_names": ["Flip"]}, "lists symbols as both done and todo"),
            ({"done_names": ["Ready"], "inert_names": ["Stub"]}, ".inert_names must be a subset of done_names"),
        )
        for section in ("libraries", "shaders"):
            for fields, diagnostic in counts:
                with self.subTest(section=section, counts=fields):
                    snapshot = self.snapshot()
                    snapshot[section].update(fields)
                    with self.assertRaisesRegex(ValueError, re.escape(section + diagnostic)):
                        progress.validate_snapshot(snapshot)
            for fields, diagnostic in symbols:
                with self.subTest(section=section, symbols=fields):
                    snapshot = self.snapshot()
                    snapshot[section]["groups"] = [{"name": "Group", **fields}]
                    with self.assertRaisesRegex(ValueError, re.escape(diagnostic)):
                        progress.validate_snapshot(snapshot)

    def test_valid_snapshots_keep_reports_and_optional_fields_compatible(self):
        base, head = self.snapshot(), self.snapshot()
        base["libraries"]["groups"] = [{"name": "libSceExample", "todo_names": ["Ready"]}, {"name": "libEmpty"}]
        head["libraries"]["groups"] = [{"name": "libSceExample", "done_names": ["Ready"], "future_field": True},
                                       {"name": "libEmpty"}, {"name": "libSceExample.native", "shared_sources": "libSceExample"}]
        head["libraries"]["percent"] = 100
        expected = progress.report(base, head)
        self.assertIn("Ready", expected)
        with tempfile.TemporaryDirectory() as directory:
            paths = [Path(directory) / "base.json", Path(directory) / "head.json"]
            for path, snapshot in zip(paths, (base, head)):
                path.write_text(json.dumps(snapshot), encoding="utf-8")
            stdout = io.StringIO()
            with patch("sys.stdout", stdout):
                self.assertEqual(progress.main(["--compare", *map(str, paths)]), 0)
            self.assertEqual(stdout.getvalue(), expected)
            with patch("sys.stdout", stdout):
                self.assertEqual(progress.main(["--compare", str(paths[0]), str(paths[0])]), 0)
            self.assertEqual(stdout.getvalue(), expected)


    def test_duplicate_names_are_rejected_within_each_section(self):
        for section in ("libraries", "shaders"):
            with self.subTest(section=section):
                snapshot = self.snapshot()
                snapshot[section]["groups"] = [{"name": "Repeated"}, {"name": "other"}, {"name": "Repeated"}]
                self.assert_rejected(snapshot, section + ".groups[2].name duplicates 'Repeated'")

    def test_group_names_are_case_sensitive_and_local_to_each_section(self):
        snapshot = self.snapshot()
        for section in ("libraries", "shaders"):
            snapshot[section]["groups"] = [{"name": "same"}, {"name": "Same"}]
        progress.validate_snapshot(snapshot)


class ProgressTests(unittest.TestCase):
    def report_library(self, name, done=(), todo=(), **extra):
        return {"name": name, "label": name, "done": len(done), "todo": len(todo),
                "done_names": list(done), "todo_names": list(todo), **extra}

    def report_snapshot(self, *groups):
        return {"libraries": progress.summarize(list(groups)), "shaders": progress.summarize([])}

    def test_report_shows_each_changed_library_and_keeps_global_details(self):
        pad = self.report_library("libScePad", ["Ready"], ["Pending"])
        video = self.report_library("libSceVideoOut", ["A", "B", "C"], ["D"])
        unchanged = self.report_library("libSceUnused", ["Keep"])
        base = self.report_snapshot(video, unchanged, pad)
        head = self.report_snapshot(self.report_library("libScePad", ["Ready", "Pending"]), unchanged,
                                    self.report_library("libSceVideoOut", ["A", "B"], ["C", "D"]))
        report = progress.report(base, head)
        self.assertIn("**System libraries**", report)
        self.assertIn("| Library | Name |", report)
        self.assertIn("| libScePad | 1/2 (50.00%) | 2/2 (100.00%) | +50.00% |", report)
        self.assertIn("| libSceVideoOut | 3/4 (75.00%) | 2/4 (50.00%) | -25.00% |", report)
        table = report.split("#### Changed libraries (implemented exports)")[1]
        self.assertNotIn("libSceUnused", table)
        self.assertLess(table.index("libScePad"), table.index("libSceVideoOut"))

    def test_report_includes_changed_function_names_when_counts_stay_equal(self):
        base = self.report_snapshot(self.report_library("libScePad", ["Old"], ["Pending"]))
        head = self.report_snapshot(self.report_library("libScePad", ["New"], ["Pending"]))
        self.assertIn("| libScePad | 1/2 (50.00%) | 1/2 (50.00%) | +0.00% |", progress.report(base, head))

    def test_report_marks_new_removed_and_empty_libraries_without_percentages(self):
        base = self.report_snapshot(self.report_library("libSceRemoved", ["Ready"]),
                                    self.report_library("libSceEmptied", ["Old"]))
        head = self.report_snapshot(self.report_library("libSceAdded", ["New"], ["Pending"]),
                                    self.report_library("libSceEmpty"), self.report_library("libSceEmptied"))
        report = progress.report(base, head)
        self.assertIn("| libSceAdded | Not present | 1/2 (50.00%) | n/a |", report)
        self.assertIn("| libSceRemoved | 1/1 (100.00%) | Not present | n/a |", report)
        self.assertIn("| libSceEmpty | Not present | No exports | n/a |", report)
        self.assertIn("| libSceEmptied | 1/1 (100.00%) | No exports | n/a |", report)

    def test_report_marks_missing_counts_unavailable_with_no_delta(self):
        complete = {"name": "libSceLegacy", "done": 1, "todo": 0, "done_names": ["Current"]}
        for missing in ({"done_names": ["Legacy"]}, {"done": 0}, {"todo": 0}, {}):
            minimal = {"name": "libSceLegacy", **missing}
            for before, after in ((minimal, complete), (complete, minimal)):
                with self.subTest(before=before, after=after):
                    base = {"libraries": {"groups": [before], "percent": 0},
                            "shaders": {"groups": [], "percent": 0}}
                    head = {"libraries": {"groups": [after], "percent": 0},
                            "shaders": {"groups": [], "percent": 0}}
                    report = progress.report(base, head)
                    self.assertIn("Counts unavailable", report)
                    self.assertIn("| n/a |", report)
                    self.assertNotIn("No exports", report)

    def test_report_omits_unchanged_minimal_snapshots(self):
        minimal = {"name": "libSceLegacy"}
        snapshot = {"libraries": {"groups": [minimal], "percent": 0},
                    "shaders": {"groups": [], "percent": 0}}
        self.assertEqual(progress.report(snapshot, snapshot), "")

    def test_report_maps_both_snapshots_to_the_candidate_terminal_shared_owner(self):
        baseline = self.report_snapshot(self.report_library("A", ["Fn"]))
        candidate = self.report_snapshot(
            self.report_library("A", shared_sources="B"),
            self.report_library("B", shared_sources="C"),
            self.report_library("C", ["Fn"]))

        report = progress.report(baseline, candidate)
        self.assertIn("now sharing sources", report)
        self.assertIn("| A | `B` |", report)
        self.assertIn("| B | `C` |", report)
        self.assertNotIn("✅", report)
        self.assertNotIn("🗑️", report)

    def test_report_rejects_shared_source_cycles(self):
        baseline = self.report_snapshot()
        candidate = self.report_snapshot(
            self.report_library("A", shared_sources="B"),
            self.report_library("B", shared_sources="A"))
        with self.assertRaisesRegex(ValueError, "shared-source cycle"):
            progress.report(baseline, candidate)

    def test_report_labels_shared_sources_without_duplicate_counts(self):
        owner = self.report_library("libScePad", ["Ready"], ["Pending"])
        alias = self.report_library("libScePad.native", ["Ready"], ["Pending"])
        shared = self.report_library("libScePad.native", shared_sources="libScePad")
        base, head = self.report_snapshot(owner, alias), self.report_snapshot(owner, shared)
        report = progress.report(base, head)
        self.assertIn("| libScePad.native | 1/2 (50.00%) | Shared sources: `libScePad` | n/a |", report)
        self.assertNotIn("removed", report)
        reverse = progress.report(head, base)
        self.assertIn("| libScePad.native | Shared sources: `libScePad` | 1/2 (50.00%) | n/a |", reverse)
        changed = self.report_snapshot(owner, self.report_library("libScePad.native", shared_sources="libSceOther"))
        self.assertIn("| libScePad.native | Shared sources: `libScePad` | Shared sources: `libSceOther` | n/a |",
                      progress.report(head, changed))

    def test_report_omits_unchanged_libraries_and_preserves_shader_report(self):
        library = self.report_library("libScePad", ["Ready"])
        base, head = self.report_snapshot(library), self.report_snapshot(dict(library, inert_names=["Ready"]))
        self.assertEqual(progress.report(base, head), "")
        head["shaders"] = progress.summarize([self.report_library("VOP1", ["V_MOV_B32"])])
        report = progress.report(base, head)
        self.assertEqual(report, "\n".join(progress.compare("GPU shader instructions", "Encoding", "instructions",
                                                          base["shaders"], head["shaders"])))
        self.assertNotIn("Changed libraries", report)

    def test_report_shows_gfx1013_translation_and_dpp_changes(self):
        measured = self.report_snapshot()
        profile = {"instructions": {"total": 100, "decoded": 75, "translated": 50},
                   "dpp": {"total": 20, "decoded": 10}}
        measured["shader_source"] = {"profiles": {"gfx1013": profile}}
        cases = (
            ({"instructions": {**profile["instructions"], "translated": 51}},
             "| Instruction forms with a translator case | 50/100 | 51/100 |"),
            ({"dpp": {**profile["dpp"], "decoded": 11}},
             "| DPP forms decoded | 10/20 | 11/20 |"),
        )
        for change, expected in cases:
            with self.subTest(change=change):
                candidate = self.report_snapshot()
                candidate["shader_source"] = {"profiles": {"gfx1013": {**profile, **change}}}
                report = progress.report(measured, candidate)
                self.assertIn(expected, report)
                self.assertIn("| Instruction forms decoded | 75/100 (75.0%) | 75/100 (75.0%) |", report)
        self.assertEqual(progress.report(measured, measured), "")

    def test_report_shows_gfx1013_availability_in_both_directions(self):
        measured, unavailable = self.report_snapshot(), self.report_snapshot()
        measured["shader_source"] = {"profiles": {"gfx1013": {
            "instructions": {"total": 100, "decoded": 75, "translated": 50},
            "dpp": {"total": 20, "decoded": 10},
        }}}
        self.assertIn("| DPP forms decoded | 10/20 | Not measured |", progress.report(measured, unavailable))
        self.assertIn("| DPP forms decoded | Not measured | 10/20 |", progress.report(unavailable, measured))

    def test_report_shows_a_headline_change_that_two_decimals_would_hide(self):
        before = dict(self.report_library("libScePad", ["A"], ["T"]), done=50000, todo=50001)
        after = dict(self.report_library("libScePad", ["A", "B"], ["T"]), done=50001, todo=50000)
        self.assertEqual(progress.compare("System libraries", "Library", "functions", self.report_snapshot(before)["libraries"],
                                          self.report_snapshot(after)["libraries"])[0],
                         "\U0001f4c8 **System libraries**: 50.0% (+0.001%, +1 implemented function)")
        reverted = progress.compare("System libraries", "Library", "functions", self.report_snapshot(after)["libraries"],
                                    self.report_snapshot(before)["libraries"])[0]
        self.assertTrue(reverted.startswith("\U0001f4c9 **System libraries**: 50.0% (-0.001%, "))

    def test_report_keeps_a_zero_headline_change_when_the_ratio_is_unchanged(self):
        before = dict(self.report_library("libScePad", ["A"], ["T"]), done=1, todo=1)
        after = dict(self.report_library("libScePad", ["A", "B"], ["T", "U"]), done=2, todo=2)
        headline = progress.compare("System libraries", "Library", "functions", self.report_snapshot(before)["libraries"],
                                    self.report_snapshot(after)["libraries"])[0]
        self.assertEqual(headline, "\u2796 **System libraries**: 50.0% (+0.0%, +1 implemented, +1 declared functions)")

    def test_report_marks_a_headline_change_below_four_decimals(self):
        before = dict(self.report_library("libScePad", ["A"], ["T"]), done=1, todo=10000000)
        after = dict(self.report_library("libScePad", ["A", "B"], ["T"]), done=2, todo=10000000)
        headline = progress.compare("System libraries", "Library", "functions", self.report_snapshot(before)["libraries"],
                                    self.report_snapshot(after)["libraries"])[0]
        self.assertIn("(+<0.0001%, +1 implemented function)", headline)

    def test_report_keeps_plural_unit_for_two_changed_functions(self):
        before = dict(self.report_library("libScePad", ["A"], ["T"]), done=1, todo=10000000)
        after = dict(self.report_library("libScePad", ["A", "B", "C"], ["T"]), done=3, todo=10000000)
        headline = progress.compare("System libraries", "Library", "functions", self.report_snapshot(before)["libraries"],
                                    self.report_snapshot(after)["libraries"])[0]
        self.assertIn("+2 implemented functions)", headline)

    def test_percent_change_is_n_a_when_a_percentage_is_missing(self):
        self.assertEqual(progress.percent_change(None, 50), "n/a")
        self.assertEqual(progress.percent_change(50, None), "n/a")
        self.assertEqual(progress.percent_change(None, None), "n/a")

    def test_percent_change_keeps_the_sign_and_two_decimals(self):
        self.assertEqual(progress.percent_change(50, 100), "+50.00%")
        self.assertEqual(progress.percent_change(75, 50), "-25.00%")
        self.assertEqual(progress.percent_change(0, 100), "+100.00%")
        self.assertEqual(progress.percent_change(100, 0), "-100.00%")
        self.assertEqual(progress.percent_change(33.33, 66.67), "+33.34%")

    def test_percent_change_never_prints_a_negative_zero(self):
        self.assertEqual(progress.percent_change(50, 50), "+0.00%")
        self.assertEqual(progress.percent_change(50, 49.996), "+0.00%")
        self.assertEqual(progress.percent_change(49.996, 50), "+0.00%")

    def test_report_headline_writes_its_change_in_percent_for_gains_and_losses(self):
        gain = progress.report(self.report_snapshot(self.report_library("libScePad", ["R"], ["A", "B"])),
                               self.report_snapshot(self.report_library("libScePad", ["R", "A"], ["B"])))
        loss = progress.report(self.report_snapshot(self.report_library("libScePad", ["R", "A"], ["B"])),
                               self.report_snapshot(self.report_library("libScePad", ["R"], ["A", "B"])))
        self.assertRegex(gain.splitlines()[0], r"\*\*: [0-9.]+% \(\+[0-9.]+%[,)]")
        self.assertRegex(loss.splitlines()[0], r"\*\*: [0-9.]+% \(-[0-9.]+%[,)]")

    def test_report_table_writes_its_change_in_percent_and_never_in_pp(self):
        base = self.report_snapshot(self.report_library("libScePad", ["Ready"], ["A", "B"]))
        head = self.report_snapshot(self.report_library("libScePad", ["Ready", "A"], ["B"]))
        report = progress.report(base, head)
        row = next(line for line in report.splitlines() if line.startswith("| libScePad | 1/3"))
        self.assertTrue(row.endswith("| +33.33% |"), row)
        self.assertNotIn(" pp", report)

    def test_report_rounds_percentage_change_without_negative_zero(self):
        base = self.report_snapshot(self.report_library("libScePad", ["Ready"], ["A", "B"]))
        head = self.report_snapshot(self.report_library("libScePad", ["Ready", "A"], ["B"]))
        self.assertIn("| libScePad | 1/3 (33.33%) | 2/3 (66.67%) | +33.33% |", progress.report(base, head))
        before = dict(self.report_library("libSceLarge", ["Ready"]), todo=100000)
        after = dict(before, todo=100001)
        self.assertIn("| -<0.0001% |", progress.report(self.report_snapshot(before), self.report_snapshot(after)))
        self.assertNotIn("-0.00%", progress.report(self.report_snapshot(before), self.report_snapshot(after)))

    def test_report_shows_a_library_change_that_two_decimals_would_hide(self):
        before = dict(self.report_library("libc", ["A"], ["T"]), done=1340, todo=11)
        after = dict(self.report_library("libc", ["A", "B"], ["T"]), done=1341, todo=11)
        self.assertIn("| libc | 1340/1351 (99.19%) | 1341/1352 (99.19%) | +0.0006% |",
                      progress.report(self.report_snapshot(before), self.report_snapshot(after)))
        same = dict(self.report_library("libc", ["B"], ["T"]), done=1340, todo=11)
        self.assertIn("| +0.00% |", progress.report(self.report_snapshot(before), self.report_snapshot(same)))

    def test_report_compares_libraries_whose_counts_are_floats(self):
        before = dict(self.report_library("libc", ["A"], ["T"]), done=1.0, todo=2.0)
        after = dict(self.report_library("libc", ["A", "B"], ["T"]), done=2.0, todo=3.0)
        report = progress.report(self.report_snapshot(before), self.report_snapshot(after))
        self.assertIn("| libc | 1.0/3.0 (33.33%) | 2.0/5.0 (40.00%) | +6.67% |", report)
        tiny_before = dict(before, done=1340.0, todo=11.0)
        tiny_after = dict(after, done=1341.0, todo=11.0)
        report = progress.report(self.report_snapshot(tiny_before), self.report_snapshot(tiny_after))
        self.assertIn("| +0.00% |", report)

    def test_report_limits_library_rows(self):
        head = self.report_snapshot(*(self.report_library(f"libSce{i:03}", ["Ready"]) for i in range(103)))
        report = progress.report(self.report_snapshot(), head)
        table = report.split("#### Changed libraries (implemented exports)")[1]
        self.assertEqual(sum(line.startswith("| libSce") for line in table.splitlines()), progress.REPORT_ROWS)
        self.assertIn("3 more libraries", table)

    def test_legacy_opcode_enumerators_ignore_comments_and_source_layout(self):
        isa_text = "\n".join(("BUFFER_ATOMIC_ADD VOP3", "BUFFER_ATOMIC_AND VOP3",
                                "BUFFER_ATOMIC_OR VOP3", "BUFFER_ATOMIC_XOR VOP3", ""))
        fixtures = (
            """const char* note = \"enum class RdnaOpcode { BufferAtomicAdd, }\";
            enum class RdnaOpcode : int {
                /* BufferAtomicAdd, */
                BufferAtomicAnd = makeCode(1, 2), BufferAtomicOr = 3, BufferAtomicXor
            };
            """,
            """enum class RdnaOpcode : int {
                BufferAtomicAnd = makeCode(1, 2),
                BufferAtomicOr = 3,
                BufferAtomicXor,
            };
            """,
        )
        results = []
        with tempfile.TemporaryDirectory() as directory:
            opcodes = Path(directory) / "RdnaOpcode.hpp"
            isa = Path(directory) / "rdna_isa.txt"
            isa.write_text(isa_text, encoding="utf-8")
            for source in fixtures:
                opcodes.write_text(source, encoding="utf-8")
                with patch.multiple(progress, OPCODES=opcodes, ISA=isa):
                    results.append(progress.collect_shaders())
        for result in results:
            self.assertEqual(result["done"], 3)
            self.assertEqual(result["total"], 4)
            self.assertEqual(result["extra"], [])
            self.assertEqual(result["groups"][0]["done_names"], [
                "BUFFER_ATOMIC_AND", "BUFFER_ATOMIC_OR", "BUFFER_ATOMIC_XOR"])
            self.assertEqual(result["groups"][0]["todo_names"], ["BUFFER_ATOMIC_ADD"])
        self.assertEqual(results[0], results[1])

    def test_opcodes_counted_through_variants_are_not_listed_as_uncounted(self):
        with tempfile.TemporaryDirectory() as directory:
            opcodes = Path(directory) / "RdnaOpcode.hpp"
            opcodes.write_text("enum class RdnaOpcode : int {\n    VAddI32,\n    VMulLoI32,\n    Count,\n};\n",
                               encoding="utf-8")
            isa = Path(directory) / "rdna_isa.txt"
            isa.write_text("V_ADD_CO_U32 VOP3\n", encoding="utf-8")
            with patch.multiple(progress, OPCODES=opcodes, ISA=isa):
                shaders = progress.collect_shaders()
        self.assertEqual(shaders["done"], 1)
        self.assertEqual(shaders["extra"], ["VMulLoI32"])

    def test_raw_string_example_does_not_declare_an_export(self):
        source = 'const char* example = R"help(\nint APS5_VABI Fake() { return 0; }\n)help";\n'
        source += 'int APS5_VABI Real() { return 7; }\n'
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(source, encoding="utf-8")
            group = progress.scan_library(library)
        self.assertEqual(group["done_names"], ["Real"])
        self.assertEqual(group["todo_names"], [])

    def test_assembly_definitions_are_implementations(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(
                "#ifdef __EMSCRIPTEN__\n"
                "int APS5_VABI capture_nid_postfix(void* context) { NotImplemented_nid_no_patch(__func__); }\n"
                "#else\n"
                "asm(\".text\\n\"\n"
                "    APS5_ASM_FUNCTION(\"capture_nid_postfix\")\n"
                "    \"    call \" APS5_ASM_SYMBOL(\"Finish_nid_no_patch\") \"\\n\"\n"
                "    APS5_ASM_FUNCTION( \"restore_nid_postfix\" )\n"
                "    APS5_ASM_FUNCTION(\"Helper_nid_no_patch\")\n"
                "    APS5_SIGNAL_ASM_FUNCTION(\"signal_nid_postfix\")\n"
                "    APS5_ASM_FUNCTION(\"Forward_nid_no_patch\")\n"
                "    \"    ret\\n\");\n"
                "#endif\n"
                "APS5_EXPORT(\"AAAAAAAAAAA\", Forward_nid_no_patch);\n"
                "// APS5_ASM_FUNCTION(\"Comment_nid_postfix\")\n"
                "/* APS5_ASM_FUNCTION(\"BlockComment_nid_postfix\") */\n"
                "const char* note = R\"(APS5_ASM_FUNCTION(\"Literal_nid_postfix\"))\";\n",
                encoding="utf-8")
            group = progress.scan_library(library)
        self.assertEqual(group["done_names"], ["Forward_nid_no_patch", "capture_nid_postfix", "restore_nid_postfix", "signal_nid_postfix"])
        self.assertEqual(group["todo_names"], [])
        self.assertEqual(group["inert_names"], [])

    def test_internal_linkage_callbacks_are_not_counted(self):
        source = (
            "int APS5_VABI Exported() { return 1; }\n"
            "static int APS5_VABI StaticCallback() { return 2; }\n"
            "namespace {\n"
            "int APS5_VABI AnonCallback() { return 3; }\n"
            "}\n"
            "namespace detail {\n"
            "int APS5_VABI NamedNamespaceExport() { return 4; }\n"
            "}\n")
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(source, encoding="utf-8")
            group = progress.scan_library(library)
        self.assertEqual(group["done_names"], ["Exported", "NamedNamespaceExport"])
        self.assertEqual(group["todo_names"], [])

    def test_internal_linkage_follows_declarations_and_scope(self):
        source = (
            "static int APS5_VABI Forwarded(int);\n"
            "int APS5_VABI Forwarded(int value) { return value + 1; }\n"
            "int APS5_VABI Visible(int value) { return Forwarded(value); }\n"
            "namespace {\n"
            "namespace inner {\n"
            "int APS5_VABI NestedCallback() { return 2; }\n"
            "}\n"
            "}\n"
            "struct Holder {\n"
            "    static int APS5_VABI Member();\n"
            "    static int APS5_VABI Inline() { return 3; }\n"
            "};\n"
            "int APS5_VABI Member() { return 4; }\n"
            "static int APS5_VABI Exported() { return 5; }\n"
            "APS5_EXPORT(\"AAAAAAAAAAA\", Exported);\n")
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(source, encoding="utf-8")
            group = progress.scan_library(library)
        self.assertEqual(group["done_names"], ["Exported", "Inline", "Member", "Visible"])
        self.assertEqual(group["todo_names"], [])

    def test_exports_with_a_trailing_return_type_are_counted(self):
        source = (
            "auto APS5_VABI sceTrailingStub(int value) -> int { return NotImplemented_nid_no_patch(__func__); }\n"
            "auto APS5_VABI sceTrailingDone(int value) noexcept -> int { return value; }\n"
            "static auto APS5_VABI Forwarded(int) -> int;\n"
            "auto APS5_VABI Forwarded(int value) -> int { return value + 1; }\n"
            "auto APS5_VABI sceTrailingTry() -> int try { return Forwarded(1); } catch (...) { return 0; }\n"
            "auto APS5_VABI sceBracedStub() -> decltype(int{}) { return NotImplemented_nid_no_patch(__func__); }\n"
            "auto APS5_VABI sceBracedDone(int value) -> decltype(int{} + 1) { return value; }\n")
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(source, encoding="utf-8")
            group = progress.scan_library(library)
        self.assertEqual(group["done_names"], ["sceBracedDone", "sceTrailingDone", "sceTrailingTry"])
        self.assertEqual(group["todo_names"], ["sceBracedStub", "sceTrailingStub"])

    def test_stub_marker_inside_raw_literals_does_not_mark_implementation_as_stub(self):
        for prefix in ("", "u8", "u", "U", "L"):
            source = ('int APS5_VABI Ready(int value) {\n'
                      'auto message = ' + prefix + 'R"help(\n"quoted" NotImplemented_nid_no_patch(); } {\n)help";\n'
                      'return value + 1;\n}\n')
            with self.subTest(prefix=prefix), tempfile.TemporaryDirectory() as directory:
                library = Path(directory) / "libSceExample"
                library.mkdir()
                (library / "Export.cpp").write_text(source, encoding="utf-8")
                group = progress.scan_library(library)
                self.assertEqual(group["done_names"], ["Ready"])
                self.assertEqual(group["todo_names"], [])

    def test_nonvoid_stub_wrappers_keep_callers_unimplemented(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(
                "static int SupportFormat() { NotImplemented_nid_no_patch(__func__); return 0; }\n"
                "int APS5_VABI sceExampleSupportFormat() { return SupportFormat(); }\n")
            group = progress.scan_library(library)
            self.assertEqual(group["done_names"], [])
            self.assertEqual(group["todo_names"], ["sceExampleSupportFormat"])

    def test_noreturn_stub_wrappers_keep_callers_unimplemented(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(
                "static [[noreturn]] void Unsupported() { NotImplemented_nid_no_patch(__func__); }\n"
                "int APS5_VABI Pending() { Unsupported(); }\n")
            group = progress.scan_library(library)
            self.assertEqual(group["done_names"], [])
            self.assertEqual(group["todo_names"], ["Pending"])

    def test_guest_fault_throws_count_as_implemented(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(
                "int APS5_VABI Ready(void* buffer) {\n"
                "    if (buffer == nullptr) GuestFault_nid_no_patch(__func__);\n"
                "    return *static_cast<int*>(buffer);\n"
                "}\n")
            group = progress.scan_library(library)
        self.assertEqual(group["done_names"], ["Ready"])
        self.assertEqual(group["todo_names"], [])

    def test_not_implemented_calls_still_keep_an_export_pending(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(
                "int APS5_VABI Pending(void* buffer) {\n"
                "    if (buffer == nullptr) GuestFault_nid_no_patch(__func__);\n"
                "    NotImplemented_nid_no_patch(__func__);\n"
                "}\n")
            group = progress.scan_library(library)
        self.assertEqual(group["done_names"], [])
        self.assertEqual(group["todo_names"], ["Pending"])

    def test_guest_fault_wrappers_do_not_keep_callers_pending(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(
                "static [[noreturn]] void Reject(const char* name) { GuestFault_nid_no_patch(name); }\n"
                "int APS5_VABI Ready(void* buffer) { if (buffer == nullptr) Reject(__func__); return 0; }\n")
            group = progress.scan_library(library)
        self.assertEqual(group["done_names"], ["Ready"])
        self.assertEqual(group["todo_names"], [])

    def test_stub_wrapper_calls_allow_whitespace(self):
        for separator in ("", " ", "\t", "\n", " /* separator */ "):
            with self.subTest(separator=separator), tempfile.TemporaryDirectory() as directory:
                library = Path(directory) / "libSceExample"
                library.mkdir()
                (library / "Export.cpp").write_text(
                    "static int Unsupported() { NotImplemented_nid_no_patch(__func__); return 0; }\n"
                    f"int APS5_VABI Pending() {{ return Unsupported{separator}(); }}\n")
                group = progress.scan_library(library)
                self.assertEqual(group["done_names"], [])
                self.assertEqual(group["todo_names"], ["Pending"])

    def test_stub_wrapper_names_match_whole_identifiers(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(
                "static int Unsupported() { NotImplemented_nid_no_patch(__func__); return 0; }\n"
                "static int NotUnsupported(int value) { return value * 2; }\n"
                "int APS5_VABI Ready(int value) { return NotUnsupported(value); }\n")
            group = progress.scan_library(library)
            self.assertEqual(group["done_names"], ["Ready"])
            self.assertEqual(group["todo_names"], [])

    def test_braces_in_literals_and_comments_do_not_delimit_bodies(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(
                "static int Helper() { const char* brace = \"}\"; NotImplemented_nid_no_patch(__func__); return 0; }\n"
                "int APS5_VABI sceExampleOpen(char* out) { *out = '{'; return 0; }\n"
                "int APS5_VABI sceExampleClose(char* out) { *out = '}'; NotImplemented_nid_no_patch(__func__); return 0; }\n"
                "int APS5_VABI sceExampleQuote(std::string& out) { out += \"{\\\"\"; return 0; }\n"
                "int APS5_VABI sceExampleNoted() { // }\n    NotImplemented_nid_no_patch(__func__); return 0; }\n"
                "int APS5_VABI sceExampleBlock() { /* { */ return 0; }\n"
                "int APS5_VABI sceExampleWrapped() { return Helper(); }\n"
                "int APS5_VABI sceExampleReady() { return 0; }\n")
            group = progress.scan_library(library)
            self.assertEqual(group["done_names"], ["sceExampleBlock", "sceExampleOpen", "sceExampleQuote", "sceExampleReady"])
            self.assertEqual(group["todo_names"], ["sceExampleClose", "sceExampleNoted", "sceExampleWrapped"])

    def test_apostrophe_in_a_comment_does_not_pair_with_a_later_literal(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(
                "int APS5_VABI sceExamplePending() {\n    /* it's */ log('}');\n"
                "    NotImplemented_nid_no_patch(__func__);\n    return 0;\n}\n"
                "int APS5_VABI sceExampleReady() { return 0; }\n")
            group = progress.scan_library(library)
            self.assertEqual(group["done_names"], ["sceExampleReady"])
            self.assertEqual(group["todo_names"], ["sceExamplePending"])

    def test_test_sources_do_not_change_library_progress(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "tests" / "prx"
            library = root / "libSceExample"
            source = library / "src"
            source.mkdir(parents=True)
            (source / "Export.cpp").write_text(
                "int APS5_VABI Ready() { return 0; }\n"
                "int APS5_VABI Pending() { NotImplemented_nid_no_patch(__func__); }\n")
            alias = root / "libSceExample.native"
            alias.mkdir()
            (alias / "CMakeLists.txt").write_text('include("${CMAKE_CURRENT_SOURCE_DIR}/../libSceExample/Library.cmake")\n')
            with patch.object(progress, "PRX", root):
                base = progress.collect_libraries()
                self.assertEqual(base["groups"][0]["done_names"], ["Ready"])
                self.assertEqual(base["groups"][0]["todo_names"], ["Pending"])
                tests = library / "tests"
                nested = tests / "fixtures"
                nested.mkdir(parents=True)
                (tests / "Callbacks.cpp").write_text(
                    "int APS5_VABI FixtureReady() { return 0; }\n"
                    "int APS5_VABI Pending() { return 0; }\n"
                    "int APS5_VABI FixturePending() { NotImplemented_nid_no_patch(__func__); }\n")
                (nested / "Callbacks.cpp").write_text("int APS5_VABI NestedFixture() { return 0; }\n")
                (alias / "tests").mkdir()
                (alias / "tests" / "Callbacks.cpp").write_text("int APS5_VABI AliasFixture() { return 0; }\n")
                head = progress.collect_libraries()
                self.assertEqual(head, base)
                self.assertEqual(progress.compare("Libraries", "Library", "functions", base, head), [])

    def test_shared_source_refactor_preserves_functions(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            owner = root / "libSceExample"
            alias = root / "libSceExample.native"
            empty = root / "libSceEmpty"
            for path in (owner, alias, empty):
                path.mkdir()
            source = "int APS5_VABI Ready() { return 0; }\nint APS5_VABI Pending() { NotImplemented_nid_no_patch(__func__); }\n"
            (owner / "Export.cpp").write_text(source)
            (alias / "Export.cpp").write_text(source)
            (owner / "Library.cmake").write_text("add_library(example SHARED Export.cpp)\n")
            (empty / "CMakeLists.txt").write_text('# include(${CMAKE_CURRENT_SOURCE_DIR}/../libSceExample/Library.cmake)\n')
            with patch.object(progress, "PRX", root):
                base = progress.collect_libraries()
                self.assertEqual((base["done"], base["total"]), (2, 4))
                (alias / "Export.cpp").unlink()
                (alias / "CMakeLists.txt").write_text('include("${CMAKE_CURRENT_SOURCE_DIR}/../libSceExample/Library.cmake")\n')
                head = progress.collect_libraries()
                self.assertEqual((head["done"], head["total"]), (1, 2))
                groups = {group["name"]: group for group in head["groups"]}
                self.assertEqual(groups[alias.name]["shared_sources"], owner.name)
                self.assertNotIn("shared_sources", groups[empty.name])
                html = progress.table("Libraries", "Library", head)
                self.assertIn('colspan="3">Shared sources:', html)
                self.assertIn("shared by " + alias.name, "\n".join(progress.treemap("Libraries", head, 0)))
                report = "\n".join(progress.compare("Libraries", "Library", "functions", base, head))
                self.assertIn("sharing sources", report)
                self.assertNotIn("removed", report)
                self.assertNotIn("implemented", report)
                self.assertEqual(progress.compare("Libraries", "Library", "functions", head, head), [])
                (owner / "Export.cpp").write_text(source.replace("return 0;", "NotImplemented_nid_no_patch(__func__);"))
                regressed = progress.collect_libraries()
                report = "\n".join(progress.compare("Libraries", "Library", "functions", base, regressed))
                self.assertIn("-1 reverted", report)
                self.assertIn("Ready", report)
                (owner / "Export.cpp").write_text("int APS5_VABI Ready() { return 0; }\n")
                removed = progress.collect_libraries()
                report = "\n".join(progress.compare("Libraries", "Library", "functions", base, removed))
                self.assertIn("-1 removed", report)
                self.assertIn("Pending", report)

    def test_inert_bodies_are_marked_without_changing_counts(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(
                "static int Support() { return 0; }\n"
                "static int Compute(int x) { return x * 2; }\n"
                "int APS5_VABI A() { return 0; }\n"
                "int APS5_VABI B(const void* p) { (void)p; return SCE_KERNEL_ERROR_EOPNOTSUPP; }\n"
                "int APS5_VABI C(void* p) { (void)p; return 0x8A810001; }\n"
                'const char* APS5_VABI I() { return "constant; { text }"; }\n'
                'int APS5_VABI D() { throw std::runtime_error("no"); }\n'
                'std::string APS5_VABI J() { return std::string("not constant"); }\n'
                "int APS5_VABI E() { return Support(); }\n"
                "int APS5_VABI F(int a, int b) { return a + b; }\n"
                "int APS5_VABI G() { NotImplemented_nid_no_patch(__func__); return 0; }\n"
                "int APS5_VABI H(int a) { return Compute(a); }\n")
            group = progress.scan_library(library)
            self.assertEqual(group["inert_names"], ["A", "B", "C", "D", "E", "I"])
            self.assertEqual(group["done_names"], ["A", "B", "C", "D", "E", "F", "H", "I", "J"])
            self.assertEqual(group["todo_names"], ["G"])

    def test_guest_fault_only_bodies_are_marked_inert(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(
                "int APS5_VABI A() { GuestFault_nid_no_patch(__func__); }\n"
                "int APS5_VABI B() { ::GuestFault_nid_no_patch(__func__); }\n"
                "int APS5_VABI C(int* p) { if (p == nullptr) GuestFault_nid_no_patch(__func__); return *p; }\n")
            group = progress.scan_library(library)
            self.assertEqual(group["inert_names"], ["A", "B"])
            self.assertEqual(group["done_names"], ["A", "B", "C"])
            self.assertEqual(group["todo_names"], [])

    def test_compare_marks_behaviourally_empty_implementations(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            library = root / "libSceExample"
            library.mkdir()
            kept = (
                "int APS5_VABI Ready() { return 0; }\n"
                "int APS5_VABI Stubbed() { NotImplemented_nid_no_patch(__func__); return 0; }\n"
                "static int Compute(int x) { return x * 2; }\n"
                "int APS5_VABI Wrapped(int a) { return Compute(a); }\n")
            added = (
                "static int Support() { return 0; }\n"
                "int APS5_VABI A() { return 0; }\n"
                "int APS5_VABI B(const void* p) { (void)p; return SCE_KERNEL_ERROR_EOPNOTSUPP; }\n"
                "int APS5_VABI C(void* p) { (void)p; return 0x8A810001; }\n"
                'int APS5_VABI D() { throw std::runtime_error("no"); }\n'
                "int APS5_VABI E() { return Support(); }\n"
                "int APS5_VABI F(int a, int b) { return a + b; }\n")
            (library / "Export.cpp").write_text(kept)
            with patch.object(progress, "PRX", root):
                base = progress.collect_libraries()
            for group in base["groups"]:
                del group["inert_names"]
            (library / "Export.cpp").write_text(kept + added)
            with patch.object(progress, "PRX", root):
                head = progress.collect_libraries()
            report = "\n".join(progress.compare("Libraries", "Library", "functions", base, head))
            self.assertIn("+6 implemented", report)
            self.assertIn("<summary>⚪ 5 behaviourally empty (constant return or throw)</summary>", report)
            empty = report.split("behaviourally empty (constant return or throw)</summary>")[1]
            self.assertEqual([line for line in empty.splitlines() if line.startswith("|")],
                             ["| Library | Name |", "| - | - |"]
                             + [f"| libSceExample | `{name}` |" for name in "ABCDE"])
            self.assertEqual(progress.compare("Libraries", "Library", "functions", head, head), [])
            (library / "Export.cpp").write_text("int APS5_VABI Ready() { return 0; }\n")
            with patch.object(progress, "PRX", root):
                before = progress.collect_libraries()
            (library / "Export.cpp").write_text(
                "int APS5_VABI Ready() { return 0; }\nint APS5_VABI F(int a, int b) { return a + b; }\n")
            with patch.object(progress, "PRX", root):
                after = progress.collect_libraries()
            report = "\n".join(progress.compare("Libraries", "Library", "functions", before, after))
            self.assertIn("+1 implemented", report)
            self.assertNotIn("behaviourally empty", report)
            (library / "Export.cpp").write_text(
                "int APS5_VABI Ready() { return 0; }\nint APS5_VABI F(int a, int b) { return a + b; }\nint APS5_VABI A() { return 0; }\n")
            with patch.object(progress, "PRX", root):
                grown = progress.collect_libraries()
            report = "\n".join(progress.compare("Libraries", "Library", "functions", after, grown))
            self.assertIn("+1 implemented", report)
            self.assertIn("| libSceExample | `A` |", report)
            self.assertIn("<summary>⚪ 1 behaviourally empty (constant return or throw)</summary>", report)

    def test_cut_helpers_are_not_system_exports(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(
                "int APS5_VABI Ready_nid_no_patch_cut() { return 1; }\n"
                "int APS5_VABI Pending_nid_no_patch_cut() { NotImplemented_nid_no_patch(__func__); }\n"
                "int APS5_VABI Real() { return 2; }\n", encoding="utf-8")
            group = progress.scan_library(library)
            self.assertEqual(group["done_names"], ["Real"])
            self.assertEqual(group["todo_names"], [])
            self.assertEqual(group["inert_names"], ["Real"])

    def test_explicitly_exported_nid_no_patch_definitions_are_counted(self):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Functions.cpp").write_text(
                "int APS5_VABI Pending_nid_no_patch() { NotImplemented_nid_no_patch(__func__); }\n"
                "int APS5_VABI Ready_nid_no_patch() { return 1; }\n"
                "int APS5_VABI Helper_nid_no_patch() { NotImplemented_nid_no_patch(__func__); }\n"
                "int APS5_VABI Cut_nid_no_patch_cut() { NotImplemented_nid_no_patch(__func__); }\n", encoding="utf-8")
            (library / "Export.cpp").write_text(
                'APS5_EXPORT("AAAAAAAAAAA", Pending_nid_no_patch);\n'
                'APS5_EXPORT(\n    "_ZN3sce7Example5ReadyEv",\n    Ready_nid_no_patch);\n'
                '// APS5_EXPORT("BBBBBBBBBBB", Helper_nid_no_patch);\n'
                'const char* text = "APS5_EXPORT(\\"CCCCCCCCCCC\\", Cut_nid_no_patch_cut)";\n', encoding="utf-8")
            group = progress.scan_library(library)
            self.assertEqual(group["done_names"], ["Ready_nid_no_patch"])
            self.assertEqual(group["todo_names"], ["Pending_nid_no_patch"])

    def test_empty_libraries(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            owner = root / "libSceExample"
            alias = root / "libSceExampleBackend"
            dummy = root / "libSceDummy"
            for path in (owner, alias, dummy):
                path.mkdir()
            (owner / "Export.cpp").write_text("int APS5_VABI Ready() { return 0; }\n")
            (alias / "Export.cpp").write_text('#include "prx/libSceExample/Export.cpp"\n')
            (dummy / "Export.cpp").write_text('#include "prx/libc/include/General.hpp"\nextern "C" {\nAPS5_DUMMY_FUN\n}\n')
            with patch.object(progress, "PRX", root):
                data = progress.collect_libraries()
            groups = {group["name"]: group for group in data["groups"]}
            self.assertEqual(groups[alias.name]["shared_sources"], owner.name)
            self.assertNotIn("shared_sources", groups[dummy.name])
            self.assertEqual((data["done"], data["total"]), (1, 1))
            html = progress.table("Libraries", "Library", data)
            self.assertIn(f'<th scope="row">{alias.name}</th><td colspan="3">Shared sources:', html)
            self.assertIn(f'<th scope="row">{dummy.name}</th><td colspan="3">No exports</td>', html)
            self.assertNotIn("<td>0</td>", html)


    def test_member_calls_do_not_reach_same_named_free_stubs_through_helpers(self):
        source = """struct Reader { void Read(); };
static void Read() { NotImplemented_nid_no_patch(__func__); }
static void ForwardPointer(Reader* reader) { reader->Read(); }
static void ForwardObject(Reader reader) { reader.Read(); }
static void ForwardGlobal() { ::Read(); }
static void ForwardAgain() { ForwardGlobal(); }
int APS5_VABI DirectPointer(Reader* reader) { reader->Read(); return 0; }
int APS5_VABI DirectObject(Reader reader) { reader.Read(); return 0; }
int APS5_VABI ViaPointer(Reader* reader) { ForwardPointer(reader); return 0; }
int APS5_VABI ViaObject(Reader reader) { ForwardObject(reader); return 0; }
int APS5_VABI GlobalCall() { ForwardAgain(); return 0; }
"""
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(source, encoding="utf-8")
            group = progress.scan_library(library)
        self.assertEqual(group["done_names"], ["DirectObject", "DirectPointer", "ViaObject", "ViaPointer"])
        self.assertEqual(group["todo_names"], ["GlobalCall"])

    def test_qualified_calls_match_only_the_global_wrapper(self):
        wrapper = "static void Fail() { NotImplemented_nid_no_patch(__func__); }\n"
        cases = {"obj->Fail();": "done", "obj.Fail();": "done", "X::Fail();": "done",
                 "Foo<int>::Fail();": "done", "::Fail();": "todo", ":: Fail ();": "todo", "Fail();": "todo",
                 "return ::Fail();": "todo", "else ::Fail();": "todo", "if (obj) ::Fail();": "todo"}
        for call, expected in cases.items():
            with self.subTest(call=call), tempfile.TemporaryDirectory() as directory:
                library = Path(directory) / "libSceExample"
                library.mkdir()
                (library / "Export.cpp").write_text(wrapper + "int APS5_VABI Run(Obj* obj) { " + call + " return 0; }\n")
                group = progress.scan_library(library)
                self.assertEqual(group[expected + "_names"], ["Run"])

    def library_snapshot(self):
        libraries = progress.summarize([
            {"name": "libScePad", "label": "Pad", "done": 1, "todo": 1,
             "done_names": ["Ready"], "todo_names": ["Pending"], "inert_names": []},
            {"name": "libSceVideoOut", "label": "VideoOut", "done": 3, "todo": 1,
             "done_names": ["A", "B", "C"], "todo_names": ["D"], "inert_names": []},
            {"name": "libScePad.native", "label": "Pad.native", "done": 0, "todo": 0,
             "done_names": [], "todo_names": [], "inert_names": [], "shared_sources": "libScePad"},
        ])
        shaders = {"done": 2, "total": 4, "percent": 50.0, "groups": [], "extra": []}
        return libraries, shaders

    def test_page_describes_the_map_and_names_the_library_of_each_count(self):
        page = progress.summary(*self.library_snapshot())
        description = re.search(r'<img src="progress\.svg" alt="([^"]+)">', page)[1]
        self.assertIn("System libraries: 66.67% (4/6)", description)
        self.assertIn("System libraries table", description)
        rows = page.partition("<h2>System libraries</h2>")[2].partition("</table>")[0].split("<tr")[2:]
        cells = [re.findall(r'<(th scope="row"|t[hd])[^>]*>(.*?)</t[hd]>', row) for row in rows]
        self.assertEqual([row[0] for row in cells],
                         [('th scope="row"', name) for name in ("libScePad", "libScePad.native", "libSceVideoOut", "Total")])
        self.assertEqual([value for _, value in cells[2]], ["libSceVideoOut", "3", "4", "75%"])
        self.assertEqual([value for _, value in cells[3]], ["Total", "4", "6", "66.67%"])
        self.assertTrue(all(tag == "td" for row in cells for tag, _ in row[1:]))

    def run_main(self, argv, libraries, shaders):
        stdout = io.StringIO()
        with patch.object(progress, "collect_libraries", return_value=libraries), \
             patch.object(progress, "collect_shaders", return_value=shaders), \
             patch.object(progress, "collect_shader_source", return_value=SHADER_SOURCE), \
             patch("sys.stdout", stdout):
            code = progress.main(argv)
        return code, stdout.getvalue()

    def test_shader_source_failure_names_the_scanned_root(self):
        libraries, shaders = self.library_snapshot()
        failure = progress.shader_scan.ScanError("no RdnaOpcode cases in the translator")
        for arguments, expected_code in ((["--json", "--require-shader-source"], 2), (["--json"], 0)):
            with self.subTest(arguments=arguments):
                stderr = io.StringIO()
                stdout = io.StringIO()
                with patch.object(progress, "collect_libraries", return_value=libraries), \
                        patch.object(progress, "collect_shaders", return_value=shaders), \
                        patch.object(progress, "collect_shader_source", side_effect=failure), \
                        patch("sys.stderr", stderr), patch("sys.stdout", stdout):
                    try:
                        code = progress.main(arguments)
                    except SystemExit as error:
                        code = error.code
                self.assertEqual(code, expected_code)
                self.assertIn(str(progress.ROOT), stderr.getvalue())
                self.assertIn("no RdnaOpcode cases in the translator", stderr.getvalue())

    def test_module_filter_recomputes_library_totals(self):
        libraries, shaders = self.library_snapshot()
        selected = progress.select_libraries(libraries, ["libSceVideoOut", "libScePad", "libScePad"])
        self.assertEqual([group["name"] for group in selected["groups"]], ["libScePad", "libSceVideoOut"])
        self.assertEqual((selected["done"], selected["total"], selected["percent"]), (4, 6, 66.67))
        self.assertEqual(shaders["total"], 4)
        wrapper = progress.select_libraries(libraries, ["libScePad.native"])
        self.assertEqual(wrapper["groups"][0]["shared_sources"], "libScePad")
        self.assertEqual((wrapper["done"], wrapper["total"]), (0, 0))
        with self.assertRaisesRegex(ValueError, "unknown libraries: libSceNope, libSceMissing"):
            progress.select_libraries(libraries, ["libScePad", "libSceNope", "libSceMissing", "libSceNope"])

    def test_json_and_module_do_not_require_an_output_directory(self):
        libraries, shaders = self.library_snapshot()
        code, output = self.run_main(["--json", "--module", "libScePad"], libraries, shaders)
        self.assertEqual(code, 0)
        payload = json.loads(output)
        self.assertEqual(payload["libraries"]["groups"][0]["name"], "libScePad")
        self.assertEqual((payload["libraries"]["done"], payload["libraries"]["total"]), (1, 2))
        self.assertEqual(payload["shaders"], shaders)
        self.assertNotIn("libraries 1/2", output)
        code, output = self.run_main(["--module", "libScePad"], libraries, shaders)
        self.assertEqual(output, "libraries 1/2 (50.0%)\nshader opcode names declared 2/4 (50.0%)\n"
                                 "shader forms decoded 3/5 (60.0%), translated 1, unsupported throws 3\n")
        stderr = io.StringIO()
        with patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
            progress.main([])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("the output directory is required", stderr.getvalue())

    def test_progress_map_links_to_standalone_svg(self):
        libraries, shaders = self.library_snapshot()
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            progress.write_site(output, libraries, shaders)
            page = (output / "progress.html").read_text(encoding="utf-8")
            link = re.search(r'<a href="([^"]+)"><img src="progress\.svg" alt="([^"]+)"></a>', page)
            self.assertIsNotNone(link)
            self.assertEqual(link[1], "progress.svg")
            self.assertIn("progress map", link[2].lower())
            self.assertIn("<title>libScePad:", (output / link[1]).read_text(encoding="utf-8"))

    def test_module_filter_is_what_the_site_writes(self):
        libraries, shaders = self.library_snapshot()
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            code, text = self.run_main(["--json", "--module", "libScePad", str(output)], libraries, shaders)
            self.assertEqual(code, 0)
            written = json.loads((output / "progress.json").read_text(encoding="utf-8"))
            self.assertEqual(written, json.loads(text))
            self.assertEqual(written["libraries"]["groups"][0]["name"], "libScePad")
            self.assertEqual(written["shaders"]["done"], 2)
            page = (output / "progress.html").read_text(encoding="utf-8")
            self.assertIn("libScePad", page)
            self.assertNotIn("libSceVideoOut", page)
            for name in ("badge-libraries.svg", "badge-shaders.svg", "progress.svg", "progress.html"):
                self.assertTrue((output / name).is_file())
        original = progress.PRX
        with tempfile.TemporaryDirectory() as directory:
            self.run_main(["--root", directory, "--json"], libraries, shaders)
        self.assertEqual(progress.PRX, original)

    def test_progress_tables_keep_counts_readable_at_narrow_widths(self):
        page = progress.summary(*self.library_snapshot())
        css = page.partition("<style>")[2].partition("</style>")[0]
        narrow = css.partition("@media(max-width:1032px)")[2]
        self.assertIn("table{overflow-wrap:anywhere}", narrow)
        self.assertIn("td:not(:first-child,[colspan],.names){white-space:nowrap}", narrow)
        self.assertIn("@media(max-width:480px){th,td{padding:2px}}", narrow)

    def test_compare_stays_a_report_of_two_snapshots(self):
        def snapshot(names):
            return {"libraries": progress.summarize([
                        {"name": "libScePad", "label": "Pad", "done": len(names), "todo": 0,
                         "done_names": names, "todo_names": [], "inert_names": []}]),
                    "shaders": {"done": 0, "total": 0, "percent": 0, "groups": [], "extra": []}}
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory) / "base.json"
            head = Path(directory) / "head.json"
            base.write_text(json.dumps(snapshot([])), encoding="utf-8")
            head.write_text(json.dumps(snapshot(["Ready"])), encoding="utf-8")
            stdout = io.StringIO()
            with patch("sys.stdout", stdout):
                code = progress.main(["--compare", str(base), str(head)])
            self.assertEqual(code, 0)
            self.assertIn("implemented", stdout.getvalue())
            stderr = io.StringIO()
            with patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
                progress.main(["--compare", str(base), str(head), "--json"])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn("--compare does not combine with --module or --json", stderr.getvalue())


    def test_compare_names_a_snapshot_it_cannot_read(self):
        with tempfile.TemporaryDirectory() as directory:
            good = Path(directory) / "good.json"
            good.write_text("{}", encoding="utf-8")
            broken = Path(directory) / "broken snapshot.json"
            broken.write_text("not json", encoding="utf-8")
            for name, path in (("invalid", broken), ("missing", Path(directory) / "missing snapshot.json")):
                with self.subTest(name):
                    stderr = io.StringIO()
                    with patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
                        progress.main(["--compare", str(good), str(path)])
                    self.assertEqual(raised.exception.code, 2)
                    self.assertIn(str(path), stderr.getvalue())

    def test_snapshots_with_a_duplicate_json_key_are_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            good = Path(directory) / "good.json"
            good.write_text("{}", encoding="utf-8")
            repeated = Path(directory) / "repeated.json"
            repeated.write_text('{"libraries": {}, "nested": {"done_names": ["a", "b"], "done_names": ["a"]}}', encoding="utf-8")
            for arguments in (["--compare", str(good), str(repeated)], ["--compare", str(repeated), str(good)],
                              ["--open-pr-estimate", str(repeated), str(Path(directory) / "output")]):
                with self.subTest(arguments[0], first=arguments[1] == str(repeated)):
                    stderr = io.StringIO()
                    with patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
                        progress.main(arguments)
                    self.assertEqual(raised.exception.code, 2)
                    self.assertIn(f"{repeated}: duplicate JSON key 'done_names'", stderr.getvalue())

    def test_output_directory_that_cannot_be_written_is_named(self):
        libraries, shaders = self.library_snapshot()
        with tempfile.TemporaryDirectory() as directory:
            blocked = Path(directory) / "blocked output"
            blocked.write_text("a file, not a directory", encoding="utf-8")
            stderr = io.StringIO()
            with patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
                self.run_main([str(blocked)], libraries, shaders)
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(str(blocked), stderr.getvalue())
            self.assertNotIn("Traceback", stderr.getvalue())

    def test_file_output_is_rejected_before_collection(self):
        libraries, shaders = self.library_snapshot()
        with tempfile.TemporaryDirectory() as directory:
            blocked = Path(directory) / "blocked output"
            blocked.write_text("a file, not a directory", encoding="utf-8")
            stderr = io.StringIO()
            with patch.object(progress, "collect_libraries", side_effect=AssertionError("libraries collected")) as load_libraries, \
                    patch.object(progress, "collect_shaders", side_effect=AssertionError("shaders collected")) as load_shaders, \
                    patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
                progress.main([str(blocked)])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(str(blocked), stderr.getvalue())
            self.assertIn("report output must be a directory", stderr.getvalue())
            self.assertNotIn("Traceback", stderr.getvalue())
            self.assertFalse(load_libraries.called)
            self.assertFalse(load_shaders.called)
            self.assertEqual(blocked.read_text(encoding="utf-8"), "a file, not a directory")

    def test_output_stat_error_is_a_usage_error(self):
        with tempfile.TemporaryDirectory() as directory:
            blocked = Path(directory) / "blocked output"
            stderr = io.StringIO()
            with patch.object(Path, "lstat", side_effect=OSError(36, "File name too long")), \
                    patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
                progress.main([str(blocked)])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(str(blocked), stderr.getvalue())
            self.assertIn("File name too long", stderr.getvalue())
            self.assertNotIn("Traceback", stderr.getvalue())

    def test_output_below_a_file_is_rejected_before_collection(self):
        with tempfile.TemporaryDirectory() as directory:
            parent = Path(directory) / "parent"
            parent.write_text("a file, not a directory", encoding="utf-8")
            blocked = parent / "child"
            stderr = io.StringIO()
            with patch.object(progress, "collect_libraries", side_effect=AssertionError("libraries collected")) as load_libraries, \
                    patch.object(progress, "collect_shaders", side_effect=AssertionError("shaders collected")) as load_shaders, \
                    patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
                progress.main([str(blocked)])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(str(blocked), stderr.getvalue())
            self.assertIn(str(parent), stderr.getvalue())
            self.assertNotIn("Traceback", stderr.getvalue())
            self.assertFalse(load_libraries.called)
            self.assertFalse(load_shaders.called)

    def test_dangling_symlink_ancestor_is_rejected_before_collection(self):
        with tempfile.TemporaryDirectory() as directory:
            link = Path(directory) / "link"
            try:
                os.symlink(Path(directory) / "missing", link, target_is_directory=True)
            except OSError as error:
                if os.name != "nt":
                    self.skipTest(f"symlinks are unavailable: {error}")
                missing = Path(directory) / "missing"
                missing.mkdir()
                completed = subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(missing)],
                                           capture_output=True, encoding="oem", errors="replace")
                if completed.returncode != 0:
                    self.skipTest(f"symlinks and junctions are unavailable: {error}")
                missing.rmdir()
            blocked = link / "child"
            stderr = io.StringIO()
            with patch.object(progress, "collect_libraries", side_effect=AssertionError("libraries collected")) as load_libraries, \
                    patch.object(progress, "collect_shaders", side_effect=AssertionError("shaders collected")) as load_shaders, \
                    patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
                progress.main([str(blocked)])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(str(blocked), stderr.getvalue())
            self.assertNotIn("Traceback", stderr.getvalue())
            self.assertFalse(load_libraries.called)
            self.assertFalse(load_shaders.called)

    def test_non_file_site_destination_preserves_existing_reports(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "source"
            (root / "core/libs/prx").mkdir(parents=True)
            opcodes = root / progress.OPCODES.relative_to(progress.ROOT)
            opcodes.parent.mkdir(parents=True)
            opcodes.write_text("enum class RdnaOpcode {\n    SEndpgm,\n};\n", encoding="utf-8")
            output = Path(directory) / "site"
            blocked = output / "progress.html"
            blocked.mkdir(parents=True)
            previous = output / "progress.json"
            previous.write_bytes(b"previous JSON report")
            completed = subprocess.run([sys.executable, str(Path(progress.__file__)), "--root", str(root), str(output)],
                                       capture_output=True, text=True, timeout=10)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            self.assertEqual(previous.read_bytes(), b"previous JSON report")
            self.assertIn(f"{blocked}: report destination must be a regular file", completed.stderr)
            self.assertEqual(set(output.iterdir()), {blocked, previous})

    def test_aliased_reports_are_refused_and_left_unchanged(self):
        libraries, shaders = self.library_snapshot()
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "site"
            output.mkdir()
            first, second = output / "progress.json", output / "progress.html"
            first.write_text("json report", encoding="utf-8")
            try:
                os.link(first, second)
            except OSError:
                self.skipTest("hard links are not available")
            others = {name: output / name for name in ("badge-libraries.svg", "badge-shaders.svg", "progress.svg")}
            for name, path in others.items():
                path.write_text(name, encoding="utf-8")
            stderr = io.StringIO()
            with patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
                self.run_main([str(output)], libraries, shaders)
            self.assertEqual(raised.exception.code, 2)
            self.assertIn("progress.json and progress.html", stderr.getvalue())
            self.assertNotIn("Traceback", stderr.getvalue())
            self.assertEqual(first.read_text(encoding="utf-8"), "json report")
            self.assertEqual(second.read_text(encoding="utf-8"), "json report")
            for name, path in others.items():
                self.assertEqual(path.read_text(encoding="utf-8"), name)

    def test_adjacent_aliased_reports_are_refused_when_others_are_missing(self):
        libraries, shaders = self.library_snapshot()
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "site"
            output.mkdir()
            first, second = output / "badge-libraries.svg", output / "badge-shaders.svg"
            first.write_text("badge", encoding="utf-8")
            try:
                os.link(first, second)
            except OSError:
                self.skipTest("hard links are not available")
            stderr = io.StringIO()
            with patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
                self.run_main([str(output)], libraries, shaders)
            self.assertEqual(raised.exception.code, 2)
            self.assertIn("badge-libraries.svg and badge-shaders.svg", stderr.getvalue())
            self.assertEqual(first.read_text(encoding="utf-8"), "badge")
            self.assertFalse((output / "progress.json").exists())

    def test_reports_linked_to_one_missing_target_are_refused(self):
        libraries, shaders = self.library_snapshot()
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "site"
            output.mkdir()
            try:
                os.symlink("shared", output / "progress.json")
                os.symlink("shared", output / "progress.html")
            except OSError:
                self.skipTest("symbolic links are not available")
            stderr = io.StringIO()
            with patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
                self.run_main([str(output)], libraries, shaders)
            self.assertEqual(raised.exception.code, 2)
            self.assertIn("progress.json and progress.html", stderr.getvalue())
            self.assertFalse((output / "shared").exists())

    def test_root_must_be_a_source_tree(self):
        with tempfile.TemporaryDirectory() as directory:
            empty = Path(directory) / "empty tree"
            empty.mkdir()
            half = Path(directory) / "half tree"
            (half / "core" / "libs" / "prx").mkdir(parents=True)
            for name, path in (("missing", Path(directory) / "missing tree"), ("empty", empty), ("no opcodes", half)):
                with self.subTest(name):
                    stderr = io.StringIO()
                    with patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
                        progress.main(["--json", "--root", str(path)])
                    self.assertEqual(raised.exception.code, 2)
                    self.assertIn("is not a source tree", stderr.getvalue())
                    self.assertIn(str(path), stderr.getvalue())

    def test_root_with_an_unreadable_tree_is_not_a_source_tree(self):
        opcodes = progress.OPCODES.relative_to(progress.ROOT)
        with tempfile.TemporaryDirectory() as directory:
            no_enum = Path(directory) / "no enum"
            (no_enum / "core" / "libs" / "prx").mkdir(parents=True)
            (no_enum / opcodes).parent.mkdir(parents=True)
            (no_enum / opcodes).write_text("enum class Other {};\n", encoding="utf-8")
            opcode_directory = Path(directory) / "opcode directory"
            (opcode_directory / "core" / "libs" / "prx").mkdir(parents=True)
            (opcode_directory / opcodes).mkdir(parents=True)
            prx_file = Path(directory) / "prx file"
            (prx_file / "core" / "libs").mkdir(parents=True)
            (prx_file / "core" / "libs" / "prx").write_text("", encoding="utf-8")
            for name, path in (("no enum", no_enum), ("opcode directory", opcode_directory), ("prx file", prx_file)):
                with self.subTest(name):
                    stderr = io.StringIO()
                    with patch("sys.stderr", stderr), self.assertRaises(SystemExit) as raised:
                        progress.main(["--json", "--root", str(path)])
                    self.assertEqual(raised.exception.code, 2)
                    self.assertIn("is not a source tree", stderr.getvalue())
                    self.assertIn(str(path), stderr.getvalue())

    def test_compare_accepts_snapshots_with_utf8_bom(self):
        def snapshot(names):
            return {"libraries": progress.summarize([
                        {"name": "libScePad", "label": "Pad", "done": len(names), "todo": 0,
                         "done_names": names, "todo_names": [], "inert_names": []}]),
                    "shaders": {"done": 0, "total": 0, "percent": 0, "groups": [], "extra": []}}
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory) / "base.json"
            head = Path(directory) / "head.json"
            base.write_text("\ufeff" + json.dumps(snapshot([])), encoding="utf-8")
            head.write_text("\ufeff" + json.dumps(snapshot(["Ready"])), encoding="utf-8")
            stdout = io.StringIO()
            with patch("sys.stdout", stdout):
                code = progress.main(["--compare", str(base), str(head)])
            self.assertEqual(code, 0)
            self.assertIn("implemented", stdout.getvalue())

    def test_main_reconfigures_streams(self):
        class Stream:
            def __init__(self):
                self.encoding = None
                self.errors = None

            def reconfigure(self, encoding=None, errors=None):
                self.encoding = encoding
                self.errors = errors

            def write(self, text):
                pass

            def flush(self):
                pass

        out, err = Stream(), Stream()
        with patch.object(progress.sys, "stdout", out), patch.object(progress.sys, "stderr", err):
            try:
                progress.main([])
            except SystemExit:
                pass
        self.assertEqual(out.encoding, "utf-8")
        self.assertEqual(out.errors, "backslashreplace")
        self.assertEqual(err.encoding, "utf-8")
        self.assertEqual(err.errors, "backslashreplace")


class ProgressConstantReturnTests(unittest.TestCase):
    def scan(self, source):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            (library / "Export.cpp").write_text(source, encoding="utf-8")
            return progress.scan_library(library)

    def test_parameter_returns_are_not_behaviourally_empty(self):
        for name in ("value", "size", "resultCode", "_value", "VALUE", "Failure"):
            with self.subTest(name=name):
                group = self.scan(f"int APS5_VABI Echo(int {name}) {{ return {name}; }}\n")
                self.assertEqual(group["done_names"], ["Echo"])
                self.assertEqual(group["todo_names"], [])
                self.assertEqual(group["inert_names"], [])

    def test_constant_returns_remain_behaviourally_empty(self):
        for value in ("0", "-1", "+2", "0x8A810001u", "true", "false", "nullptr",
                      "SCE_KERNEL_ERROR_EOPNOTSUPP", "Failure", "CryptoNumLocks", "kErrUnexpectedFatal",
                      '"constant text"'):
            with self.subTest(value=value):
                group = self.scan(
                    "constexpr int Failure = -1;\n"
                    "constexpr int CryptoNumLocks = 41;\n"
                    "constexpr int kErrUnexpectedFatal = -2;\n"
                    f"auto APS5_VABI Constant() {{ return {value}; }}\n")
                self.assertEqual(group["inert_names"], ["Constant"])

    def test_constants_in_parameter_types_and_defaults_still_return_constants(self):
        for declaration in ("int value = Failure", "int = Failure", "Array<Failure, 2> value",
                            "int value[Failure]", "int (*callback)(int)"):
            with self.subTest(declaration=declaration):
                group = self.scan(
                    "constexpr int Failure = -1;\n"
                    f"int APS5_VABI Constant({declaration}) {{ return Failure; }}\n")
                self.assertEqual(group["inert_names"], ["Constant"])

    def test_template_defaults_do_not_add_parameters(self):
        for declaration in ("std::array<int, Failure> value = std::array<int, Failure>()",
                            "Array<Array<int, Failure>, 2> value = Array<Array<int, Failure>, 2>()",
                            "int value = Pick<int, Failure>()"):
            with self.subTest(declaration=declaration):
                group = self.scan(
                    "#include <array>\n"
                    "constexpr int Failure = 2;\n"
                    f"int APS5_VABI Constant({declaration}) {{\n"
                    "    return Failure;\n"
                    "}\n")
                self.assertEqual(group["inert_names"], ["Constant"])

    def test_parameters_after_operator_defaults_are_parameters(self):
        for default in ("1 << 2", "Shift << 2", "1 < 2", "Limit <= 2"):
            with self.subTest(default=default):
                group = self.scan(f"int APS5_VABI Echo(int flags = {default}, int value) {{ return value; }}\n")
                self.assertEqual(group["inert_names"], [])

    def test_pointer_and_function_pointer_parameters_are_not_constants(self):
        for declaration in ("const void* value", "int (*value)(int)", "Array<int, 2>& value"):
            with self.subTest(declaration=declaration):
                group = self.scan(f"auto APS5_VABI Echo({declaration}) {{ return value; }}\n")
                self.assertEqual(group["inert_names"], [])

    def test_empty_wrappers_remain_behaviourally_empty(self):
        group = self.scan(
            "static int Empty(int value) { (void)value; return 0; }\n"
            "int APS5_VABI Wrapped(int value) { return Empty(value); }\n")
        self.assertEqual(group["inert_names"], ["Wrapped"])
        group = self.scan(
            "static int Identity(int value) { return value; }\n"
            "int APS5_VABI Wrapped(int value) { return Identity(value); }\n")
        self.assertEqual(group["inert_names"], [])

    def test_multiple_statements_do_not_hide_work(self):
        group = self.scan(
            "int APS5_VABI Discarded(int value) { (void)value; return 0; }\n"
            "int APS5_VABI Updated(int value) { ++value; return 0; }\n")
        self.assertEqual(group["done_names"], ["Discarded", "Updated"])
        self.assertEqual(group["inert_names"], ["Discarded"])


class ProgressOverloadTests(unittest.TestCase):
    def scan(self, files):
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            for name, source in files.items():
                (library / name).parent.mkdir(parents=True, exist_ok=True)
                (library / name).write_text(source, encoding="utf-8")
            return progress.scan_library(library)

    TYPES = ("struct Text { char* data; };\n"
             "struct String { Text* text; };\n"
             "struct Value { String* string; };\n"
             "struct Holder { Value* value; };\n")

    def test_reference_overloads_resolve_by_argument_type(self):
        group = self.scan({"Export.cpp": self.TYPES +
            "void Destroy(String& string) { string.text = nullptr; }\n"
            "void Destroy(Value& value) { NotImplemented_nid_no_patch(__func__); }\n"
            "void APS5_VABI StringDestroy(String* self) { Destroy(*self); }\n"
            "void APS5_VABI ValueDestroy(Value* self) { Destroy(*self); }\n"
            "void APS5_VABI LocalDestroy() { String local{}; Destroy(local); }\n"})
        self.assertEqual(group["done_names"], ["LocalDestroy", "StringDestroy"])
        self.assertEqual(group["todo_names"], ["ValueDestroy"])

    def test_unknown_argument_types_keep_every_overload(self):
        group = self.scan({"Export.cpp": self.TYPES +
            "void Destroy(String& string) { string.text = nullptr; }\n"
            "void Destroy(Value& value) { NotImplemented_nid_no_patch(__func__); }\n"
            "void APS5_VABI Member(Holder* holder) { Destroy(*holder->value); }\n"
            "void APS5_VABI Deduced(String* self) { auto& other = *self; Destroy(other); }\n"
            "void APS5_VABI Shadowed(String* self, Value* other) { [&](Value* self) { Destroy(*self); }(other); }\n"})
        self.assertEqual(group["done_names"], [])
        self.assertEqual(group["todo_names"], ["Deduced", "Member", "Shadowed"])

    def test_overloads_resolve_by_argument_count(self):
        group = self.scan({"Export.cpp":
            "void Release(void* memory) { free(memory); }\n"
            "void Release(int context, void* memory) { NotImplemented_nid_no_patch(__func__); }\n"
            "void Fill(void* memory, int value = 0) { memset(memory, value, 4); }\n"
            "void Fill(void* memory, int value, int count, int stride) { NotImplemented_nid_no_patch(__func__); }\n"
            "void APS5_VABI One(void* memory) { Release(memory); Fill(memory); Fill(memory, 1); }\n"
            "void APS5_VABI Two(void* memory) { Release(0, memory); }\n"
            "void APS5_VABI Four(void* memory) { Fill(memory, 1, 2, 3); }\n"})
        self.assertEqual(group["done_names"], ["One"])
        self.assertEqual(group["todo_names"], ["Four", "Two"])

    def test_inert_helper_overloads_are_classified_independently_of_order(self):
        definitions = [
            "static int Pick(Number& value) { return value; }\n",
            "static int Pick() { return 1; }\n",
            "static int Pick(Value& value) { return 1; }\n",
        ]
        source_tail = (
            "int APS5_VABI Live(Number& value) { return Pick(value); }\n"
            "int APS5_VABI Empty() { return Pick(); }\n"
            "int APS5_VABI EmptyByType(Value& value) { return Pick(value); }\n"
        )
        for ordered in (definitions, list(reversed(definitions))):
            with self.subTest(order=[line.split("(")[0] for line in ordered]):
                group = self.scan({"Export.cpp": "struct Number {};\nstruct Value {};\n" +
                                   "".join(ordered) + source_tail})
                self.assertEqual(group["done_names"], ["Empty", "EmptyByType", "Live"])
                self.assertEqual(group["todo_names"], [])
                self.assertEqual(group["inert_names"], ["Empty", "EmptyByType"])

    def test_ambiguous_and_recursive_helper_overloads_stay_live(self):
        group = self.scan({"Export.cpp":
            "static int Pick(Number& value) { return value; }\n"
            "static int Pick(Value& value) { return 1; }\n"
            "static int First() { return Second(); }\n"
            "static int Second() { return First(); }\n"
            "struct Number {};\nstruct Value {};\n"
            "int APS5_VABI Ambiguous(Unknown& value) { return Pick(value); }\n"
            "int APS5_VABI Recursive() { return First(); }\n"})
        self.assertEqual(group["inert_names"], [])

    def test_templates_packs_and_bases_stay_conservative(self):
        group = self.scan({"Export.cpp": self.TYPES +
            "struct Derived : Value {};\n"
            "using Node = Value;\n"
            "void Destroy(String& string) { string.text = nullptr; }\n"
            "template<typename T>\nvoid Destroy(T*& pointer) { NotImplemented_nid_no_patch(__func__); }\n"
            "void Clear(String& string) { string.text = nullptr; }\n"
            "void Clear(Node& node) { NotImplemented_nid_no_patch(__func__); }\n"
            "template<typename... TArgs>\nvoid Forward(const TArgs&... arguments) { Destroy(arguments...); }\n"
            "void APS5_VABI ByValue(String* self) { Destroy(*self); }\n"
            "void APS5_VABI ByPointer(String* self) { Destroy(self); }\n"
            "void APS5_VABI ByBase(Derived* self) { Clear(*self); }\n"
            "void APS5_VABI ByAlias(Value* self) { Clear(*self); }\n"
            "void APS5_VABI ByPack(String* self) { Forward(*self); }\n"})
        self.assertEqual(group["done_names"], ["ByValue"])
        self.assertEqual(group["todo_names"], ["ByAlias", "ByBase", "ByPack", "ByPointer"])

    def test_exports_follow_the_classification_of_called_exports(self):
        group = self.scan({
            "Export.cpp":
                "int APS5_VABI Primary() { NotImplemented_nid_no_patch(__func__); return 0; }\n"
                "int APS5_VABI Ready() { return 0; }\n"
                "int APS5_VABI PrimaryAlias() { return Primary(); }\n"
                "int APS5_VABI ReadyAlias() { return Ready(); }\n"
                "int APS5_VABI Member(Object* object) { return object->Primary(); }\n"
                "int Forward_nid_no_patch() { return Primary(); }\n"
                "int APS5_VABI Internal() { return Forward_nid_no_patch(); }\n",
            "Other.cpp":
                "int APS5_VABI Primary();\n"
                "static int Helper() { return Primary(); }\n"
                "int APS5_VABI OtherAlias() { return Helper(); }\n"})
        self.assertEqual(group["done_names"], ["Member", "Ready", "ReadyAlias"])
        self.assertEqual(group["todo_names"], ["Internal", "OtherAlias", "Primary", "PrimaryAlias"])

    def test_called_export_with_an_implemented_definition_counts_as_implemented(self):
        group = self.scan({"Export.cpp":
            "#ifdef __EMSCRIPTEN__\n"
            "int APS5_VABI Twice() { NotImplemented_nid_no_patch(__func__); return 0; }\n"
            "#else\n"
            "int APS5_VABI Twice() { return 2; }\n"
            "#endif\n"
            "int APS5_VABI TwiceAlias() { return Twice(); }\n"})
        self.assertEqual(group["done_names"], ["Twice", "TwiceAlias"])
        self.assertEqual(group["todo_names"], [])
class UniqueJsonKeysTests(unittest.TestCase):
    def test_unique_json_keys_rejects_duplicates(self):
        self.assertEqual(progress.unique_json_keys([("a", 1), ("b", 2)]), {"a": 1, "b": 2})
        with self.assertRaises(ValueError):
            progress.unique_json_keys([("a", 1), ("a", 2)])


class BodyEndTests(unittest.TestCase):
    def test_body_end_matches_nested_braces(self):
        text = "x{a{b}c}d"
        self.assertEqual(progress.body_end(text, 1), 7)
        self.assertEqual(text[progress.body_end(text, 1)], "}")
        self.assertEqual(progress.body_end("x{a", 1), len("x{a"))


class CodeTests(unittest.TestCase):
    def test_code_masks_token_runs_like_single_tokens(self):
        samples = ["1'000'000 x", r"""u8"a" uR"x(y)x" xu8"q" R"(" 'a' '\'' "open""", "/* open", "a/b//c\n/*x*/d",
                   """L'x'LR"d(z)d"Ruby u8x""", 'R"abc(no close', ".5e3'x' 'y", "'", '"', "x  \t\n\n  \n y",
                   "#define A \\\n B \\\r\n C", """a u8"x" b L'y' c R"(z)" d U"w" e u'v' f a/b"""]
        for text in samples:
            with self.subTest(text=text):
                joined = text.replace("\\\n", "").replace("\\\r\n", "")
                single = re.sub(r"\n(?:[ \t]*\n)+", "\n", progress.CPP_TOKEN.sub(progress.blank, joined))
                self.assertEqual(progress.code(text), single)


class HelperValueTests(unittest.TestCase):
    def test_camel_capitalises_each_underscore_part(self):
        self.assertEqual(progress.camel("a_b_c"), "ABC")
        self.assertEqual(progress.camel("libsce_foo"), "LibsceFoo")

    def test_template_open_needs_a_name_before_and_no_comparison_after(self):
        self.assertTrue(progress.template_open(["foo", "<", "int"], 1))
        self.assertFalse(progress.template_open(["foo", "<", "="], 1))
        self.assertFalse(progress.template_open(["<"], 0))

    def test_form_label_adds_the_form_only_for_non_base_forms(self):
        self.assertEqual(progress.form_label({"encoding": "VOP2", "form": "base"}), "VOP2")
        self.assertEqual(progress.form_label({"encoding": "VOP2", "form": "vop3"}), "VOP2 vop3")

    def test_exact_delta_is_the_exact_percentage_difference(self):
        self.assertEqual(progress.exact_delta({"done": 1, "total": 4}, {"done": 2, "total": 4}), 25)

    def test_exact_delta_is_none_for_missing_or_empty_totals(self):
        self.assertIsNone(progress.exact_delta({}, {"done": 2, "total": 4}))
        self.assertIsNone(progress.exact_delta({"done": 0, "total": 0}, {"done": 2, "total": 4}))

    def test_small_delta_trims_zeros_and_keeps_the_sign(self):
        from fractions import Fraction
        self.assertEqual(progress.small_delta(Fraction(1, 2)), "+0.5")
        self.assertEqual(progress.small_delta(Fraction(-1, 3)), "-0.3333")
        self.assertEqual(progress.small_delta(Fraction(1, 100000)), "+<0.0001")
class SvgHelperTests(unittest.TestCase):
    def test_rect_formats_coordinates_and_colour(self):
        markup = progress.rect(1, 2, 3, 4, "#fff")
        self.assertTrue(markup.startswith('<rect x="1.00" y="2.00" width="3.00" height="4.00" fill="#fff"'))
        self.assertTrue(markup.endswith('stroke-width="0.5"/>'))

    def test_text_escapes_its_content(self):
        markup = progress.text(1, 2, "<b>&", 16)
        self.assertIn("&lt;b&gt;&amp;", markup)
        self.assertNotIn("<b>", markup)

    def test_plain_text_sets_the_anchor_and_escapes_its_content(self):
        markup = progress.plain_text(0, 0, "a<", size=12, anchor="end")
        self.assertIn('text-anchor="end"', markup)
        self.assertIn("a&lt;", markup)

    def test_heading_shows_the_title_percentage_and_counts(self):
        markup = progress.heading("Shaders", {"percent": 50, "done": 1, "total": 2}, 0, 0)
        self.assertIn("Shaders: 50% (1/2)", markup)
class LayoutTests(unittest.TestCase):
    def test_squarify_tiles_the_whole_rectangle(self):
        rects = progress.squarify([1, 1, 1, 1], 0, 0, 10, 10)
        self.assertEqual(len(rects), 4)
        self.assertAlmostEqual(sum(w * h for _, _, w, h in rects), 100)

    def test_squarify_areas_follow_the_values(self):
        rects = progress.squarify([3, 1], 0, 0, 4, 4)
        self.assertAlmostEqual(rects[0][2] * rects[0][3], 12)
        self.assertAlmostEqual(rects[1][2] * rects[1][3], 4)

    def test_squarify_keeps_every_tile_inside_its_bounds(self):
        for x, y, w, h, rects in ((0, 0, 4, 4, progress.squarify([3, 1], 0, 0, 4, 4)),
                                  (2, 5, 10, 6, progress.squarify([5, 2, 2, 1], 2, 5, 10, 6))):
            for left, top, width, height in rects:
                self.assertGreaterEqual(left, x - 1e-9)
                self.assertGreaterEqual(top, y - 1e-9)
                self.assertLessEqual(left + width, x + w + 1e-9)
                self.assertLessEqual(top + height, y + h + 1e-9)
class BadgeTests(unittest.TestCase):
    def test_badge_colour_follows_the_percentage_thresholds(self):
        for percent, colour in ((95, "#4c1"), (60, "#97ca00"), (30, "#dfb317"), (29, "#fe7d37")):
            with self.subTest(percent=percent):
                self.assertIn(f'fill="{colour}"', progress.badge("x", {"percent": percent}))

    def test_badge_accepts_an_explicit_value_and_colour(self):
        markup = progress.badge("x", {"percent": 95}, value="3/4", color="#000")
        self.assertIn('fill="#000"', markup)
        self.assertNotIn("#4c1", markup)
        self.assertIn('aria-label="x: 3/4"', markup)
class BarAndRatioTests(unittest.TestCase):
    def test_worst_ratio_is_one_for_a_square_and_larger_for_a_skewed_row(self):
        self.assertEqual(progress.worst_ratio([4], 2), 1.0)
        self.assertGreater(progress.worst_ratio([1, 9], 2), 1.0)

    def test_bar_row_has_a_fill_only_with_a_count_and_defaults_the_caption(self):
        self.assertEqual(len(progress.bar_row(0, 0, 'a', 0, 4, '#f')), 3)
        row = progress.bar_row(0, 0, 'a', 2, 4, '#f')
        self.assertEqual(len(row), 4)
        self.assertIn('fill="#f"', row[2])
        self.assertTrue(row[3].endswith('>2</text>'))

    def test_statements_split_on_top_level_semicolons_only(self):
        texts = [text for text in progress.statements('{ a; if (x) { y; } z; }')]
        self.assertIn(' if (x) { y; } z;', texts)
class TileAndPercentTests(unittest.TestCase):
    def test_tile_label_shows_a_label_that_fits_and_hides_short_tiles(self):
        group = {'label': 'Abcdef'}
        self.assertEqual(progress.tile_label(group, 100, 40), 'Abcdef')
        self.assertEqual(progress.tile_label(group, 100, 20), '')
        self.assertEqual(progress.tile_label({'label': 'Abcdefghijklmnop'}, 30, 40), '')

    def test_shader_source_percent_is_the_decoded_share(self):
        self.assertEqual(progress.shader_source_percent({'instructions': {'decoded': 1, 'total': 4}}), 25.0)
        self.assertEqual(progress.shader_source_percent({'instructions': {'decoded': 0, 'total': 0}}), 0)
class DetailsBlockTests(unittest.TestCase):
    def test_details_is_empty_without_items_and_summarises_items_otherwise(self):
        self.assertEqual(progress.details('!', 'x', 'Group', []), [])
        text = '\n'.join(progress.details('!', 'x', 'Group', [('g', 'n')]))
        self.assertIn('<summary>! 1 x</summary>', text)
        self.assertIn('| g | `n` |', text)
class LibraryProgressTests(unittest.TestCase):
    def test_library_progress_names_absent_shared_and_uncounted_libraries(self):
        self.assertEqual(progress.library_progress(None), ('Not present', None))
        self.assertEqual(progress.library_progress({'shared_sources': 'libY'}), ('Shared sources: `libY`', None))
        self.assertEqual(progress.library_progress({'done': 1}), ('Counts unavailable', None))
class DistinctReportTests(unittest.TestCase):
    def test_require_distinct_reports_refuses_hard_linked_reports(self):
        names = progress.SITE_REPORTS[:2]
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            (output / names[0]).write_text('a', encoding='utf-8')
            (output / names[1]).write_text('b', encoding='utf-8')
            progress.require_distinct_reports(output)
            (output / names[1]).unlink()
            os.link(output / names[0], output / names[1])
            with self.assertRaisesRegex(ValueError, 'are the same file'):
                progress.require_distinct_reports(output)
class InertStatementTests(unittest.TestCase):
    def test_inert_statement_accepts_constant_and_bare_returns(self):
        self.assertTrue(progress.inert_statement('return;', set(), set()))
        self.assertTrue(progress.inert_statement('return x;', set(), set()))

    def test_inert_statement_refuses_returning_a_parameter(self):
        self.assertFalse(progress.inert_statement('return x;', set(), {'x'}))

    def test_inert_statement_follows_known_wrapper_calls(self):
        self.assertTrue(progress.inert_statement('return helper();', {'helper'}, set()))
        self.assertFalse(progress.inert_statement('return other();', {'helper'}, set()))
        self.assertIn('a', progress.inert_parameters('int f(int a, const char* b)'))
        self.assertIn('b', progress.inert_parameters('int f(int a, const char* b)'))


class FunctionTryBlockTests(unittest.TestCase):
    def test_handler_stubs_reach_forwarders_without_consuming_the_next_function(self):
        source = """int APS5_VABI Target() try {
    return 1;
} catch (const std::exception&) {
    return 2;
} catch (...) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI Following() {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI Alias() {
    return Target();
}
"""
        with tempfile.TemporaryDirectory() as directory:
            library = Path(directory) / "libSceExample"
            library.mkdir()
            source_path = library / "Export.cpp"
            source_path.write_text(source, encoding="utf-8")
            pending = progress.scan_library(library)
            self.assertTrue({"Target", "Alias", "Following"} <= set(pending["todo_names"]))

            source_path.write_text(source.replace(
                "    NotImplemented_nid_no_patch(__func__);\n}\nint APS5_VABI Following",
                "    return 3;\n}\nint APS5_VABI Following"), encoding="utf-8")
            resolved = progress.scan_library(library)
        self.assertTrue({"Target", "Alias"} <= set(resolved["done_names"]))
        self.assertIn("Following", resolved["todo_names"])


class ParallelLibraryScanTests(unittest.TestCase):
    def test_parallel_scan_matches_serial_scan_and_follows_deleted_and_older_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "core" / "libs" / "prx"
            for name in ("libSceA", "libSceB", "libSceC", "libSceD"):
                (root / name / "src").mkdir(parents=True)
                (root / name / "src" / "Export.cpp").write_text(f"int APS5_VABI {name}Ready() {{ return 0; }}\n")
            source = root / "libSceA" / "src"
            newest = source / "Newest.cpp"
            older = source / "Older.cpp"
            newest.write_text("int APS5_VABI NewestReady() { return 0; }\n")
            older.write_text("int APS5_VABI OlderReady() { return 0; }\n")
            os.utime(older, ns=(1_000_000_000, 1_000_000_000))
            with patch.object(progress, "ROOT", Path(directory)), patch.object(progress, "PRX", root), \
                    patch.object(progress.os, "cpu_count", return_value=4), \
                    patch.object(progress, "ProcessPoolExecutor", wraps=progress.ProcessPoolExecutor) as pool:
                first = progress.collect_libraries()
                self.assertEqual(pool.call_args.kwargs["max_workers"], 4)
                serial = progress.summarize([progress.scan_library(path) for path in sorted(root.iterdir())])
                self.assertEqual(first, serial)
                self.assertIn("OlderReady", first["groups"][0]["done_names"])
                older.unlink()
                deleted = progress.collect_libraries()
                self.assertNotIn("OlderReady", deleted["groups"][0]["done_names"])
                self.assertEqual(deleted["done"], first["done"] - 1)
                added = source / "Added.cpp"
                added.write_text("int APS5_VABI AddedReady() { return 0; }\n")
                os.utime(added, ns=(1_000_000_000, 1_000_000_000))
                grown = progress.collect_libraries()
                self.assertIn("AddedReady", grown["groups"][0]["done_names"])
                self.assertEqual(grown["done"], first["done"])
            self.assertFalse((Path(directory) / ".cache").exists())


class RegenerateFormsTests(unittest.TestCase):
    def test_undecodable_isa_xml_names_the_file(self):
        with tempfile.TemporaryDirectory() as directory:
            xml = Path(directory) / "isa.xml"
            xml.write_bytes(b"\xff\xfe<Spec/>")
            with self.assertRaises(ValueError) as raised:
                progress.regenerate_isa_forms(xml)
            self.assertIn(str(xml), str(raised.exception))
            self.assertIn("can't decode", str(raised.exception))

    def test_undecodable_gfx1013_xml_names_the_file(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            bad = folder / "rdna1.xml"
            bad.write_bytes(b"\xff\xfe<Spec/>")
            good = folder / "rdna2.xml"
            good.write_text("<Spec/>", encoding="utf-8")
            target = folder / "forms.txt"
            stderr = io.StringIO()
            with patch.object(progress, "ISA_GFX1013", target), patch("sys.stderr", stderr), \
                    self.assertRaises(SystemExit) as raised:
                progress.main(["--regenerate-gfx1013-forms", str(bad), str(good)])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(str(bad), stderr.getvalue())
            self.assertFalse(target.exists())


if __name__ == "__main__":
    unittest.main()
