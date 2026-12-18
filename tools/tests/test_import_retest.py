import gzip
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


if __name__ == "__main__":
    unittest.main()
