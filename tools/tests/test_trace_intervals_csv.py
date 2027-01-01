import csv
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import trace_digest
import trace_intervals_csv
from test_trace_digest import interval_line


class IntervalCsvTests(unittest.TestCase):
    def test_real_intervals_preserve_values_and_warning_markers(self):
        first = interval_line(0.0, 30.0, 20.0, 5.0, commit="a" * 40)
        second = interval_line(30.0, 60.0, 40.0, 10.0, commit="b" * 40, trace_dropped=True)
        result = trace_digest.digest_intervals([first, second])
        rows = list(csv.DictReader(io.StringIO(trace_intervals_csv.render(result), newline="")))
        self.assertEqual(len(rows), 2)
        self.assertEqual(float(rows[0]["p99_ms"]), first["frame_ms"]["p99"])
        self.assertEqual(float(rows[0]["gpu_busy_ms_per_present"]), 5.0)
        self.assertEqual(rows[0]["identity_changed"], "False")
        self.assertEqual(rows[1]["identity_changed"], "True")
        self.assertEqual(rows[1]["trace_dropped"], "True")
        self.assertEqual(float(rows[1]["start_s"]), 30.0)
        self.assertEqual(rows[1]["interval"], "2")

    def test_transfer_bytes_are_exported_per_present(self):
        first = interval_line(0.0, 30.0, 20.0, 5.0, transfer_bytes={"staging_copy_in": 1800 * 1024 * 1024, "detile_upload": 900 * 1024 * 1024, "total": 2700 * 1024 * 1024})
        second = interval_line(30.0, 60.0, 20.0, 5.0)
        rows = list(csv.DictReader(io.StringIO(trace_intervals_csv.render(trace_digest.digest_intervals([first, second])), newline="")))
        self.assertEqual(float(rows[0]["transfer_mib_per_present"]), 1.5)
        self.assertEqual(float(rows[0]["staging_copy_in_mib_per_present"]), 1.0)
        self.assertEqual(float(rows[0]["detile_upload_mib_per_present"]), 0.5)
        self.assertEqual(float(rows[0]["host_import_bound_mib_per_present"]), 0.0)
        self.assertEqual(rows[1]["transfer_mib_per_present"], "")
        self.assertEqual(rows[1]["staging_copy_in_mib_per_present"], "")

    def test_text_quoting_and_absent_maps_round_trip(self):
        name = 'phase, "界"\r\nnext'
        first = interval_line(0.0, 30.0, 20.0, 5.0, top_phases_ms_per_frame={name: 7.5}, worker_busy_pct={name: 120.0})
        second = interval_line(30.0, 60.0, 20.0, 5.0)
        second.pop("worker_busy_pct", None)
        second.pop("top_phases_ms_per_frame", None)
        rows = list(csv.DictReader(io.StringIO(trace_intervals_csv.render(trace_digest.digest_intervals([first, second])), newline="")))
        self.assertEqual(rows[0]["top_phase"], name)
        self.assertEqual(rows[0]["busiest_worker"], name)
        self.assertEqual(float(rows[0]["busiest_worker_pct"]), 120.0)
        self.assertTrue(all(rows[1][key] == "" for key in ("top_phase", "top_phase_ms_per_frame", "busiest_worker", "busiest_worker_pct")))

    def test_spreadsheet_safe_mode_escapes_formula_names_without_changing_default_csv(self):
        for name in ("=1+1", "   @SUM(1)", "\uff1d1+1", "\r\n+1"):
            with self.subTest(name=name):
                line = interval_line(0.0, 30.0, 20.0, 5.0, worker_busy_pct={name: 70.0},
                                     top_phases_ms_per_frame={name: 3.0})
                result = trace_digest.digest_intervals([line])
                raw = list(csv.DictReader(io.StringIO(trace_intervals_csv.render(result), newline="")))[0]
                self.assertEqual((raw["busiest_worker"], raw["top_phase"]), (name, name))
                safe = list(csv.DictReader(io.StringIO(trace_intervals_csv.render(result, spreadsheet_safe=True), newline="")))[0]
                self.assertEqual((safe["busiest_worker"], safe["top_phase"]), ("\t" + name, "\t" + name))
                self.assertEqual(safe["p50_ms"], raw["p50_ms"])

    def test_spreadsheet_safe_cli_writes_escaped_name(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.jsonl"
            line = interval_line(0.0, 30.0, 20.0, 5.0, worker_busy_pct={"=1+1": 70.0})
            path.write_text(json.dumps(line) + "\n", encoding="utf-8")
            completed = subprocess.run([sys.executable, str(Path(trace_intervals_csv.__file__)), str(path), "--spreadsheet-safe"],
                                       capture_output=True)
            self.assertEqual(completed.returncode, 0, completed.stderr)
            row = list(csv.DictReader(io.StringIO(completed.stdout.decode(), newline="")))[0]
            self.assertEqual(row["busiest_worker"], "\t=1+1")

    def test_spreadsheet_safe_cli_distinguishes_flags_from_numbers(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.jsonl"
            first = interval_line(0.0, 30.0, 20.0, 5.0, commit="a" * 40)
            second = interval_line(30.0, 60.0, 40.0, 10.0, commit="b" * 40, trace_dropped=True)
            path.write_text("\n".join(map(json.dumps, (first, second))) + "\n", encoding="utf-8")
            command = [sys.executable, str(Path(trace_intervals_csv.__file__)), str(path), "--spreadsheet-safe"]
            completed = subprocess.run(command, capture_output=True)
            self.assertEqual(completed.returncode, 0, completed.stderr)
            rows = list(csv.DictReader(io.StringIO(completed.stdout.decode(), newline=""), quoting=csv.QUOTE_NONNUMERIC))
            self.assertEqual([(row["trace_dropped"], row["identity_changed"]) for row in rows],
                             [("False", "False"), ("True", "True")])
            self.assertEqual([row["gpu_busy_ms_per_present"] for row in rows], [5.0, 10.0])

    def test_spreadsheet_safe_cli_with_complete_capture_requirement(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.jsonl"
            line = interval_line(0.0, 30.0, 20.0, 5.0, worker_busy_pct={"=1+1": 70.0})
            command = [sys.executable, str(Path(trace_intervals_csv.__file__)), str(path),
                       "--require-complete", "--spreadsheet-safe"]
            path.write_text(json.dumps(line) + "\n", encoding="utf-8")
            complete = subprocess.run(command, capture_output=True)
            self.assertEqual(complete.returncode, 0, complete.stderr)
            row = list(csv.DictReader(io.StringIO(complete.stdout.decode(), newline="")))[0]
            self.assertEqual(row["busiest_worker"], "\t=1+1")
            line["trace_dropped"] = True
            path.write_text(json.dumps(line) + "\n", encoding="utf-8")
            dropped = subprocess.run(command, capture_output=True)
            self.assertEqual(dropped.returncode, 2, dropped.stderr)
            self.assertEqual(dropped.stdout, b"")

    def test_cli_handles_a_reader_that_closes_before_the_csv_header(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.jsonl"
            path.write_bytes(b"")
            read_end, write_end = os.pipe()
            os.close(read_end)
            with os.fdopen(write_end, "wb") as output:
                completed = subprocess.run([sys.executable, trace_intervals_csv.__file__, str(path)],
                                           stdout=output, stderr=subprocess.PIPE, timeout=10)
            self.assertEqual(completed.returncode, 0, completed.stderr)
            self.assertEqual(completed.stderr, b"")

    def test_actual_cli_and_empty_input(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.jsonl"
            line = interval_line(0.0, 30.0, 20.0, 5.0)
            path.write_text(json.dumps(line) + "\n", encoding="utf-8")
            command = [sys.executable, str(Path(trace_intervals_csv.__file__)), str(path)]
            completed = subprocess.run(command, capture_output=True)
            self.assertEqual(completed.returncode, 0, completed.stderr)
            self.assertNotIn(b"\r\r\n", completed.stdout)
            self.assertEqual(completed.stdout, trace_intervals_csv.render(trace_digest.digest_intervals([line])).encode())
            path.write_bytes(b"")
            empty = subprocess.run(command, capture_output=True)
            self.assertEqual(empty.returncode, 0, empty.stderr)
            self.assertEqual(len(list(csv.reader(io.StringIO(empty.stdout.decode())))), 1)

    def test_present_ranges_are_opt_in_and_blank_without_window_metadata(self):
        first = interval_line(0, 30, 20, 5)
        second = interval_line(30, 60, 20, 5)
        second["window"]["first_present"] = first["presents"]
        without_window = interval_line(60, 90, 20, 5)
        del without_window["window"]
        records = [first, second, without_window]
        result = trace_digest.digest_intervals(records)
        default = trace_intervals_csv.render(result)
        self.assertEqual(csv.DictReader(io.StringIO(default)).fieldnames, list(trace_intervals_csv.COLUMNS))
        rows = list(csv.DictReader(io.StringIO(trace_intervals_csv.render(result, present_ranges=True, records=records))))
        self.assertEqual(list(rows[0])[-2:], ["first_present", "end_present_exclusive"])
        self.assertEqual([(row["first_present"], row["end_present_exclusive"]) for row in rows],
                         [("0", str(first["presents"])),
                          (str(first["presents"]), str(first["presents"] + second["presents"])),
                          ("", "")])
        self.assertEqual({key: value for key, value in rows[0].items() if key not in trace_intervals_csv.PRESENT_RANGE_COLUMNS},
                         {key: value for key, value in next(csv.DictReader(io.StringIO(default))).items()})

    def test_require_complete_needs_a_recorded_drop_status_for_every_interval(self):
        first = interval_line(0, 30, 20, 5)
        second = interval_line(30, 60, 20, 5)
        second["window"]["first_present"] = first["presents"]
        del second["trace_dropped"]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.jsonl"
            path.write_text("\n".join(map(json.dumps, (first, second))), encoding="utf-8")
            command = [sys.executable, trace_intervals_csv.__file__, str(path)]
            regular = subprocess.run(command, capture_output=True)
            self.assertEqual(regular.returncode, 0, regular.stderr)
            strict = subprocess.run([*command, "--require-complete"], capture_output=True)
            self.assertEqual(strict.returncode, 2)
            self.assertEqual(strict.stdout, b"")
            self.assertIn(b"interval 2", strict.stderr)
            self.assertIn(b"trace_dropped", strict.stderr)

    def test_require_complete_rejects_contradictory_drop_details(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.jsonl"
            command = [sys.executable, trace_intervals_csv.__file__, str(path), "--require-complete"]
            first = interval_line(0, 30, 20, 5)
            worker = {"events_lost": 0, "totals_full": False}
            second = interval_line(30, 60, 20, 5, trace_dropped_threads={"worker": worker})
            second["window"]["first_present"] = first["presents"]
            path.write_text("\n".join(map(json.dumps, (first, second))), encoding="utf-8")
            complete = subprocess.run(command, capture_output=True)
            self.assertEqual(complete.returncode, 0, complete.stderr)
            worker["events_lost"] = 7
            path.write_text("\n".join(map(json.dumps, (first, second))), encoding="utf-8")
            lost = subprocess.run(command, capture_output=True)
            self.assertEqual(lost.returncode, 2, lost.stderr)
            self.assertEqual(lost.stdout, b"")
            self.assertIn(b"summary.jsonl:2: trace_dropped_threads.worker disagrees with trace_dropped", lost.stderr)

    def test_require_complete_rejects_empty_capture_and_changed_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.jsonl"
            command = [sys.executable, str(Path(trace_intervals_csv.__file__)), str(path), "--require-complete"]
            first = interval_line(0.0, 30.0, 20.0, 5.0, commit="a" * 40)
            second = interval_line(30.0, 60.0, 20.0, 5.0, commit="b" * 40)
            for contents in (b"", (json.dumps(first) + "\n" + json.dumps(second) + "\n").encode()):
                with self.subTest(contents=contents[:20]):
                    path.write_bytes(contents)
                    completed = subprocess.run(command, capture_output=True)
                    self.assertEqual(completed.returncode, 2, completed.stderr)
                    self.assertEqual(completed.stdout, b"")
                    self.assertIn(b"error: capture is empty, has dropped events or changing identity", completed.stderr)
            second = interval_line(30.0, 60.0, 20.0, 5.0, commit="a" * 40)
            second["window"]["first_present"] = first["presents"]
            path.write_text("\n".join(map(json.dumps, (first, second))) + "\n", encoding="utf-8")
            same = subprocess.run(command, capture_output=True)
            self.assertEqual(same.returncode, 0, same.stderr)
            self.assertEqual(len(list(csv.DictReader(io.StringIO(same.stdout.decode(), newline="")))), 2)

    def test_require_complete_rejects_gaps_and_overlaps_in_present_numbers(self):
        first = interval_line(0, 30, 20, 5)
        second = interval_line(30, 60, 20, 5)
        expected = first["window"]["first_present"] + first["presents"]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.jsonl"
            command = [sys.executable, trace_intervals_csv.__file__, str(path)]
            for start in (expected - 1, expected + 1):
                with self.subTest(start=start):
                    second["window"]["first_present"] = start
                    path.write_text("\n".join(map(json.dumps, (first, second))), encoding="utf-8")
                    regular = subprocess.run(command, capture_output=True)
                    self.assertEqual(regular.returncode, 0, regular.stderr)
                    strict = subprocess.run([*command, "--require-complete"], capture_output=True)
                    self.assertEqual(strict.returncode, 2, strict.stderr)
                    self.assertEqual(strict.stdout, b"")
                    self.assertIn(f"starts at present {start}; expected present {expected}".encode(), strict.stderr)

    def test_unusable_input_is_a_cli_error(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "bad.jsonl"
            for contents in (None, b"not json", b"\xff", b'{"interval_start_s":0}'):
                if contents is not None:
                    path.write_bytes(contents)
                completed = subprocess.run([sys.executable, str(Path(trace_intervals_csv.__file__)), str(path)], capture_output=True)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                self.assertEqual(completed.stdout, b"")
                self.assertNotIn(b"Traceback", completed.stderr)
                self.assertIn(path.name.encode(), completed.stderr)


if __name__ == "__main__":
    unittest.main()
