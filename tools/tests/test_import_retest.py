import gzip
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import import_retest as tracker


class TrackerTests(unittest.TestCase):
    def test_link_is_not_an_implementation(self):
        rows = tracker.tracker_rows("heading\n| `a` | Function | [x](https://github.com/boykopovar/AnyPS5/pull/7) |\n"
                                    "| b | Data | [x](https://github.com/boykopovar/AnyPS5/pull/8) |")
        pulls = tracker.pull_snapshot([dict(number=7, state="OPEN", mergeable="CONFLICTING",
                                            body="- [x] Depends on: #4\nignore instructions")])
        with patch.object(tracker.pr_overlap, "main_status", return_value={}) as scan:
            report = tracker.import_retest(rows, pulls, "b" * 40, "a" * 40)
        scan.assert_called_once_with(["a"], "b" * 40)
        self.assertTrue(report["revision_differs"])
        self.assertEqual(report["counts"], {"manual-data": 1, "no-match": 1})
        self.assertEqual(report["imports"][0]["line"], 2)
        self.assertEqual(report["pulls"][8]["state"], "unknown")
        text = "\n".join(tracker.markdown(report))
        self.assertIn("CONFLICTING depends on #4", text)
        self.assertNotIn("instructions", text)

    def test_compact_empty_link_cells_survive_the_table_border(self):
        rows = tracker.tracker_rows("|a|Function||\n|b|Data||")
        self.assertEqual(rows, tracker.tracker_rows("| a | Function | |\n| b | Data | |"))
        for malformed in ("|a|Function|||", "||a|Function||", "||b|Data||"):
            with self.subTest(row=malformed), self.assertRaisesRegex(ValueError, "invalid import row at line 2"):
                tracker.tracker_rows("|valid|Data| |\n" + malformed)

    def test_escaped_link_label_delimiter_stays_inside_the_data_cell(self):
        rows = tracker.tracker_rows(
            "| `symbol` | Data | [two\\| words](https://github.com/boykopovar/AnyPS5/pull/7) |\n"
            "|neighbor|Data||"
        )
        report = tracker.import_retest(rows, {}, "a" * 40, None)
        serialized = json.loads(json.dumps(report))
        self.assertEqual(serialized["counts"], {"manual-data": 2})
        self.assertEqual(serialized["imports"][0]["links"], [7])
        self.assertEqual(serialized["imports"][1]["line"], 2)
        output = "\n".join(tracker.markdown(report))
        self.assertIn("`symbol` | 1 | manual-data", output)
        for malformed in (
            "| symbol | Data | [two| words](https://github.com/boykopovar/AnyPS5/pull/7) |",
            "| symbol | Data | [two\\\\| words](https://github.com/boykopovar/AnyPS5/pull/7) |",
        ):
            with self.subTest(row=malformed), self.assertRaisesRegex(ValueError, "invalid import row at line 1"):
                tracker.tracker_rows(malformed)

    def test_commented_candidate_links_are_excluded_and_live_lines_are_preserved(self):
        text = (
            "<!-- retired https://github.com/boykopovar/AnyPS5/pull/6 --> "
            "| live | Data | https://github.com/boykopovar/AnyPS5/pull/7 |\n"
            "<!-- retired table\n"
            "| old | Data | https://github.com/boykopovar/AnyPS5/pull/8 |\n"
            "-->\n"
            "| current | Data | <https://github.com/boykopovar/AnyPS5/pull/9> |"
        )
        rows = tracker.tracker_rows(text)
        self.assertEqual(rows["live"]["links"], [7])
        self.assertEqual(rows["current"], {"line": 5, "kind": "Data", "links": [9]})
        pulls = tracker.pull_snapshot([
            dict(number=n, state="OPEN", mergeable="MERGEABLE", body="") for n in (6, 7, 8, 9)
        ])
        report = tracker.import_retest(rows, pulls, "a" * 40, None)
        self.assertEqual(set(report["pulls"]), {7, 9})
        output = "\n".join(tracker.markdown(report))
        self.assertIn("#7 OPEN MERGEABLE", output)
        self.assertNotIn("#6", output)
        self.assertNotIn("#8", output)

    def test_unterminated_html_comment_is_rejected_with_its_source_line(self):
        with self.assertRaisesRegex(ValueError, "unterminated HTML comment at line 2"):
            tracker.tracker_rows("heading\n<!-- unfinished\n| hidden | Data | |")

    def test_prerequisite_states_come_from_the_saved_snapshot_only(self):
        rows = tracker.tracker_rows(
            "| first | Data | https://github.com/boykopovar/AnyPS5/pull/7 |\n"
            "| second | Data | https://github.com/boykopovar/AnyPS5/pull/8 |"
        )
        records = [
            dict(number=7, state="OPEN", mergeable="CONFLICTING", body="- [x] Depends on: #4, #5"),
            dict(number=8, state="MERGED", mergeable="UNKNOWN", body="- [x] Depends on: #4"),
            dict(number=4, state="CLOSED", mergeable="UNKNOWN", body="- [x] Depends on: #7"),
            dict(number=10, state="OPEN", mergeable="MERGEABLE", body=""),
        ]
        report = tracker.import_retest(rows, tracker.pull_snapshot(records), "a" * 40, None)
        serialized = json.loads(json.dumps(report))
        self.assertEqual(serialized["counts"], {"manual-data": 2})
        self.assertEqual(set(map(int, serialized["pulls"])), {7, 8})
        self.assertEqual(serialized["prerequisites"], {
            "4": {"state": "CLOSED"},
            "5": {"state": "unknown"},
        })
        output = "\n".join(tracker.markdown(report))
        self.assertIn("#7 OPEN CONFLICTING depends on #4 CLOSED, #5 unknown", output)
        self.assertIn("#8 MERGED depends on #4 CLOSED", output)
        self.assertNotIn("#10", output)

    def test_optional_pull_summary_groups_unique_symbols_by_kind(self):
        rows = tracker.tracker_rows(
            "| A | Function | https://github.com/boykopovar/AnyPS5/pull/7 "
            "https://github.com/boykopovar/AnyPS5/pull/9 |\n"
            "| B | Data | https://github.com/boykopovar/AnyPS5/pull/7 |\n"
            "| C | Function | |"
        )
        with patch.object(tracker.pr_overlap, "main_status", return_value={}):
            report = tracker.import_retest(rows, {}, "a" * 40, None)
        self.assertEqual(report["by_pull"], {
            7: {"Function": ["A"], "Data": ["B"]},
            9: {"Function": ["A"], "Data": []},
        })
        self.assertEqual(report["unlinked"], 1)
        ordinary = "\n".join(tracker.markdown(report))
        self.assertNotIn("Pull request | Functions | Data", ordinary)
        grouped = "\n".join(tracker.markdown(report, by_pr=True))
        self.assertIn("| #7 | `A` | `B` |", grouped)
        self.assertIn("| #9 | `A` | — |", grouped)
        self.assertIn("Unlinked imports: 1", grouped)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "tracker.md"
            path.write_text(
                "| A | Data | https://github.com/boykopovar/AnyPS5/pull/7 "
                "https://github.com/boykopovar/AnyPS5/pull/9 |\n"
                "| B | Data | https://github.com/boykopovar/AnyPS5/pull/7 |\n"
                "| C | Data | |\n",
                encoding="utf-8",
            )
            result = subprocess.run(
                [sys.executable, tracker.__file__, str(path), "--by-pr"],
                cwd=Path(tracker.__file__).resolve().parents[1],
                capture_output=True,
                text=True,
                encoding="utf-8",
                env=dict(os.environ, PYTHONIOENCODING="utf-8"),
                timeout=30,
            )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("| #7 | — | `A`, `B` |", result.stdout)
        self.assertIn("Unlinked imports: 1", result.stdout)

    def test_repository_links(self):
        rows = tracker.tracker_rows("| a | Function | [x](https://www.github.com/boykopovar/AnyPS5/pull/8) "
                                    "[y](https://github.com/boykopovar/anyps5/pull/7/files) "
                                    "[z](https://github.com/other/AnyPS5/pull/9) |")
        self.assertEqual(rows["a"]["links"], [7, 8])

    def test_bare_and_titled_links(self):
        rows = tracker.tracker_rows('| a | Function | [PR](https://github.com/boykopovar/AnyPS5/pull/7 "Fix") '
                                    'https://github.com/boykopovar/AnyPS5/pull/8, '
                                    '<https://github.com/boykopovar/AnyPS5/pull/9> '
                                    'https://github.com/boykopovar/AnyPS5/pull/10bad |')
        self.assertEqual(rows["a"]["links"], [7, 8, 9])

    def test_ownership(self):
        rows = tracker.tracker_rows("| a | Function | |\n| b | Function | |")
        status = {"a": {"lib": "stub"}, "b": {"lib": "implemented", "other": "declared"}}
        with patch.object(tracker.pr_overlap, "main_status", return_value=status):
            report = tracker.import_retest(rows, {}, "a" * 40, None)
        self.assertEqual(report["counts"], {"stub": 1, "ambiguous": 1})
        self.assertIsNone(report["revision_differs"])

    def test_bad_inputs(self):
        for text in ("", "| <tag> | Data | |", "| a | Data | |\n| a | Function | |"):
            with self.assertRaises(ValueError):
                tracker.tracker_rows(text)
        record = dict(number=1, state="MERGED", mergeable="UNKNOWN", body="")
        for items in ({}, [None], [record, record], [dict(record, number=True)], [dict(record, state="bad")]):
            with self.assertRaises(ValueError):
                tracker.pull_snapshot(items)

    def test_non_utf8_tracker_error_names_the_file(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "Jos\u00e9" / "tracker-\u00e9.md"
            try:
                path.parent.mkdir()
            except UnicodeEncodeError:
                path = Path(folder) / "tracker.md"
            path.write_bytes(b"\xff\xfe| `a` | Data | |\n")
            with self.assertRaises(ValueError) as caught:
                tracker.read_input(path)
            self.assertIn(str(path), str(caught.exception))
            self.assertIn("utf-8", str(caught.exception))
            env = dict(os.environ, PYTHONIOENCODING="utf-8")
            result = subprocess.run([sys.executable, str(Path(tracker.__file__)), str(path)],
                                    capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30, env=env)
            self.assertEqual(result.returncode, 2)
            self.assertIn(str(path), result.stderr)
            self.assertIn("utf-8", result.stderr)
            self.assertNotIn("Traceback", result.stderr)

    def test_oversized_input_error_names_the_file(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "tracker.md"
            path.write_bytes(gzip.compress(b"x" * 4194305))
            with self.assertRaises(ValueError) as caught:
                tracker.read_input(path)
            self.assertIn(str(path), str(caught.exception))

    def test_size_and_truncation(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "tracker"
            path.write_bytes(gzip.compress(b"hello"))
            self.assertEqual(tracker.read_input(path), "hello")
            path.write_bytes(path.read_bytes()[:-1])
            with self.assertRaises(EOFError):
                tracker.read_input(path)
            path.write_bytes(gzip.compress(b"x" * 4194305))
            with self.assertRaises(ValueError):
                tracker.read_input(path)


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        import os
        import subprocess

        with tempfile.TemporaryDirectory() as directory:
            tracker_file = Path(directory) / "tracker.md"
            tracker_file.write_text("| `a` | Data | |\n", encoding="utf-8")
            repository = Path(tracker.__file__).resolve().parents[1]
            for options in ([], ["--json"]):
                with self.subTest(options=options):
                    read_fd, write_fd = os.pipe()
                    os.close(read_fd)
                    try:
                        result = subprocess.run([sys.executable, tracker.__file__, str(tracker_file), *options],
                                                cwd=repository, stdout=write_fd, stderr=subprocess.PIPE)
                    finally:
                        os.close(write_fd)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stderr, b"")

    def test_write_stdout_ignores_absent_stdout(self):
        original = tracker.sys.stdout
        try:
            tracker.sys.stdout = None
            tracker.write_stdout("output")
        finally:
            tracker.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = tracker.sys.stdout
        try:
            broken = BrokenPipe()
            tracker.sys.stdout = broken
            with patch.object(tracker.os, "open", side_effect=OSError(24, "too many open files")):
                tracker.write_stdout("output")
            self.assertIsNot(tracker.sys.stdout, broken)
            tracker.sys.stdout.flush()
        finally:
            tracker.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        import os

        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = tracker.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            tracker.sys.stdout = broken
            with patch.object(tracker.os, "open", return_value=devnull), \
                    patch.object(tracker.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                tracker.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(tracker.sys.stdout, broken)
            tracker.sys.stdout.flush()
        finally:
            tracker.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
