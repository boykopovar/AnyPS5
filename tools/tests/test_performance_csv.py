import copy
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
import performance_compare
import performance_csv
from test_performance_compare import SUMMARY


class PerformanceCsvTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.before = copy.deepcopy(SUMMARY)
        self.after = copy.deepcopy(SUMMARY)
        self.after.update(commit="def456", trace="candidate.json.gz")
        self.after["frame_ms"] = {"p50": 10, "p90": 20, "p99": 30, "max": 35}
        self.baseline = self.root / "before.jsonl"
        self.candidate = self.root / "after.jsonl"

    def run_csv(self, *arguments):
        self.baseline.write_text(json.dumps(self.before) + "\n", encoding="utf-8")
        self.candidate.write_text(json.dumps(self.after) + "\n", encoding="utf-8")
        return subprocess.run([sys.executable, str(Path(performance_csv.__file__)), str(self.baseline),
                               str(self.candidate), *arguments], capture_output=True, timeout=5,
                              env={**os.environ, "PYTHONIOENCODING": "ascii:strict"})

    def rows(self, result):
        self.assertEqual(result.returncode, 0, result.stderr.decode("utf-8"))
        self.assertEqual(result.stderr, b"")
        return list(csv.DictReader(io.StringIO(result.stdout.decode("utf-8"), newline="")))

    def test_cli_handles_a_closed_csv_reader(self):
        self.baseline.write_text(json.dumps(self.before) + "\n", encoding="utf-8")
        self.candidate.write_text(json.dumps(self.after) + "\n", encoding="utf-8")
        reader, writer = os.pipe()
        os.close(reader)
        try:
            done = subprocess.run([sys.executable, performance_csv.__file__, str(self.baseline), str(self.candidate)],
                                  stdout=writer, stderr=subprocess.PIPE, timeout=10)
        finally:
            os.close(writer)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(done.stderr, b"")

    def test_numeric_results_preserve_the_existing_comparison(self):
        result = self.run_csv()
        rows = self.rows(result)
        row = next(row for row in rows if row["kind"] == "metric" and row["name"] == "frame_ms.p50")
        self.assertEqual(row["unit"], "ms")
        self.assertEqual([float(row[key]) for key in ("baseline", "candidate", "change", "change_pct")], [20, 10, -10, -50])
        report = performance_compare.compare(self.before, self.after)
        metrics = [row for row in rows if row["kind"] == "metric"]
        self.assertCountEqual([row["name"] for row in metrics], list(report["metrics_ms"]))
        for row in metrics:
            for field in ("baseline", "candidate", "change", "change_pct"):
                expected = report["metrics_ms"][row["name"]][field]
                self.assertEqual(None if row[field] == "" else float(row[field]), expected)

    def test_gpu_busy_metric_uses_milliseconds_per_present(self):
        self.before["gpu_busy_ms_per_present"] = 5.0
        self.after["gpu_busy_ms_per_present"] = 3.0
        rows = self.rows(self.run_csv())
        gpu = next(row for row in rows if row["kind"] == "metric" and row["name"] == "gpu_busy_ms_per_present")
        self.assertEqual(gpu["unit"], "ms/present")
        self.assertEqual([float(gpu[field]) for field in ("baseline", "candidate", "change", "change_pct")],
                         [5.0, 3.0, -2.0, -40.0])

    def test_cpu_time_per_present_preserves_process_and_thread_deltas(self):
        self.before.update(process_cpu_ms_per_present=12.0, thread_cpu_ms_per_present={"presenter": 3.0, "queue": 4.0})
        self.after.update(process_cpu_ms_per_present=9.0, thread_cpu_ms_per_present={"presenter": 0.0})
        rows = {row["name"]: row for row in self.rows(self.run_csv()) if row["kind"] == "cpu"}
        expected = {"process": [12, 9, -3, -25], "thread presenter": [3, 0, -3, -100],
                    "thread queue": [4, None, None, None]}
        self.assertEqual(set(rows), set(expected))
        for name, values in expected.items():
            row = rows[name]
            self.assertEqual(row["unit"], "ms/present")
            self.assertEqual([float(row[key]) if row[key] else None for key in ("baseline", "candidate", "change", "change_pct")], values)

    def test_graphics_track_rates_are_not_lost_by_csv_export(self):
        self.before["graphics_track"] = {"Graphics.RenderPass": 8, "Graphics.RenderPass.Continued": 40,
                                        "Graphics.Barrier.draw": 80, "Graphics.BarrierMerged.draw": 16,
                                        "Graphics.Copy": 4, "Graphics.Copy.bytes": 4 * 1024 * 1024}
        self.after["graphics_track"] = {"Graphics.RenderPass": 12, "Graphics.RenderPass.Continued": 20,
                                       "Graphics.Barrier.draw": 120, "Graphics.BarrierMerged.draw": 0,
                                       "Graphics.Copy": 6, "Graphics.Copy.bytes": 2 * 1024 * 1024}
        rows = {row["name"]: row for row in self.rows(self.run_csv()) if row["kind"] == "graphics"}
        expected = {"render_passes": [2, 3, 1, 50], "continued_draws": [10, 5, -5, -50],
                    "barriers": [20, 30, 10, 50], "merged_barriers": [4, 0, -4, -100],
                    "copies": [1, 1.5, 0.5, 50], "copy_mib": [1, 0.5, -0.5, -50]}
        self.assertEqual(set(rows), set(expected))
        for name, values in expected.items():
            self.assertEqual(rows[name]["unit"], "MiB/present" if name == "copy_mib" else "count/present")
            self.assertEqual([float(rows[name][key]) for key in ("baseline", "candidate", "change", "change_pct")], values)

    def test_missing_graphics_track_is_empty_while_reported_zero_is_zero(self):
        self.before.pop("graphics_track", None)
        self.after["graphics_track"] = {}
        rows = [row for row in self.rows(self.run_csv()) if row["kind"] == "graphics"]
        self.assertEqual(len(rows), 6)
        for row in rows:
            self.assertEqual((row["baseline"], row["change"], row["change_pct"]), ("", "", ""))
            self.assertEqual(float(row["candidate"]), 0)

    def test_absent_graphics_tracks_add_no_csv_rows(self):
        self.before.pop("graphics_track", None)
        self.after.pop("graphics_track", None)
        self.assertFalse([row for row in self.rows(self.run_csv()) if row["kind"] == "graphics"])

    def test_worker_rows_keep_percentage_points_and_missing_values(self):
        name = 'queue, "worker"\n\u6e2c\u8a66'
        self.before["worker_busy_pct"] = {name: 50, "gone": 10, "idle": 0}
        self.after["worker_busy_pct"] = {name: 75, "new": 20, "idle": 5}
        rows = {row["name"]: row for row in self.rows(self.run_csv()) if row["kind"] == "worker"}
        self.assertEqual(set(rows), {name, "gone", "new", "idle"})
        self.assertEqual(rows[name]["unit"], "%")
        self.assertEqual([float(rows[name][key]) for key in ("baseline", "candidate", "change", "change_pct")],
                         [50, 75, 25, 50])
        self.assertEqual(rows["idle"]["change_pct"], "")
        self.assertEqual(rows["new"]["baseline"], "")
        self.assertEqual(rows["gone"]["candidate"], "")
        for key in ("new", "gone"):
            self.assertEqual((rows[key]["change"], rows[key]["change_pct"]), ("", ""))

    def test_unicode_commas_quotes_and_newlines_round_trip_as_csv(self):
        name = 'Driver, "phase"\r\n\u6e2c\u8a66'
        self.before["top_phases_ms_per_frame"] = {name: 12}
        self.after["top_phases_ms_per_frame"] = {name: 6}
        self.before["trace"] = 'capture, "before"\r\n\u8cc7\u6599.json.gz'
        rows = self.rows(self.run_csv())
        phase = next(row for row in rows if row["kind"] == "phase")
        self.assertEqual(phase["name"], name)
        self.assertEqual(float(phase["change"]), -6)
        trace = next(row for row in rows if row["kind"] == "capture" and row["name"] == "trace")
        self.assertEqual(trace["baseline"], self.before["trace"])

    def test_missing_phases_and_zero_baselines_are_empty_not_zero(self):
        self.before["gpu_busy_ms_per_present"] = 0
        self.before["top_phases_ms_per_frame"] = {"before": 1}
        self.after["top_phases_ms_per_frame"] = {"after": 2}
        rows = self.rows(self.run_csv())
        phases = [(row["name"], row["baseline"], row["candidate"], row["change"], row["change_pct"])
                  for row in rows if row["kind"] == "phase"]
        self.assertCountEqual(phases, [("before", "1", "", "", ""), ("after", "", "2", "", "")])
        gpu = next(row for row in rows if row["name"] == "gpu_busy_ms_per_present")
        self.assertEqual(gpu["change_pct"], "")

    def test_context_differences_and_notes_are_preserved_or_explicitly_rejected(self):
        self.after["driver"] = "different driver"
        rows = self.rows(self.run_csv())
        context = next(row for row in rows if row["kind"] == "configuration" and row["name"] == "driver")
        self.assertEqual(context["candidate"], "different driver")
        self.assertTrue(any(row["kind"] == "note" and "do not isolate" in row["name"] for row in rows))
        result = self.run_csv("--require-matching-context")
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, b"")
        self.assertIn(b"recorded configuration differs", result.stderr)

    def test_trace_output_directory_does_not_block_csv_export(self):
        self.before["env"]["APS5_TRACE_DIR"] = "baseline"
        self.after["env"]["APS5_TRACE_DIR"] = "candidate"
        rows = self.rows(self.run_csv("--require-matching-context"))
        self.assertTrue(any(row["kind"] == "metric" for row in rows))
        self.assertFalse(any(row["kind"] == "configuration" for row in rows))

    def test_missing_and_empty_context_values_stay_distinct(self):
        self.before.pop("cpu", None)
        self.after["cpu"] = ""
        self.before["env"]["EMPTY"] = ""
        self.after["env"].pop("EMPTY", None)
        rows = self.rows(self.run_csv())
        cpu = next(row for row in rows if row["kind"] == "configuration" and row["name"] == "cpu")
        env = next(row for row in rows if row["kind"] == "configuration" and row["name"] == "env.EMPTY")
        self.assertEqual((cpu["baseline"], cpu["candidate"]), ("<missing>", ""))
        self.assertEqual((env["baseline"], env["candidate"]), ("", "<missing>"))

    def test_missing_marker_cannot_collide_with_recorded_strings(self):
        self.before.pop("cpu", None)
        self.after["cpu"] = "<missing>"
        self.before["env"]["SLASH"] = r"\<missing>"
        self.after["env"].pop("SLASH", None)
        rows = self.rows(self.run_csv())
        cpu = next(row for row in rows if row["kind"] == "configuration" and row["name"] == "cpu")
        env = next(row for row in rows if row["kind"] == "configuration" and row["name"] == "env.SLASH")
        self.assertEqual((cpu["baseline"], cpu["candidate"]), ("<missing>", r"\<missing>"))
        self.assertEqual((env["baseline"], env["candidate"]), (r"\\<missing>", "<missing>"))

    def test_invalid_input_does_not_emit_a_partial_csv(self):
        self.after["frame_ms"]["p50"] = -1
        result = self.run_csv()
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, b"")
        self.assertNotIn(b"Traceback", result.stderr)

    def test_lone_surrogate_cannot_collide_with_a_literal_escape_spelling(self):
        self.before["top_phases_ms_per_frame"] = {"worker\ud800": 12, "worker\\ud800": 9}
        self.after["top_phases_ms_per_frame"] = {"worker\ud800": 6, "worker\\ud800": 4}
        result = self.run_csv()
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, b"")
        self.assertNotIn(b"Traceback", result.stderr)
        self.assertIn(b"not valid UTF-8", result.stderr)
        self.assertIn(b"lone surrogate", result.stderr)

    def test_distinct_worker_names_remain_distinct_rows(self):
        self.before["top_phases_ms_per_frame"] = {"worker\\ud800": 9}
        self.after["top_phases_ms_per_frame"] = {"worker\\ud800": 4}
        rows = self.rows(self.run_csv())
        phase = next(row for row in rows if row["kind"] == "phase")
        self.assertEqual(phase["name"], "worker\\ud800")
    def run_intervals(self, *arguments):
        self.baseline.write_text(json.dumps(self.before) + "\n", encoding="utf-8")
        self.candidate.write_text(json.dumps(self.after) + "\n", encoding="utf-8")
        return subprocess.run([sys.executable, str(Path(performance_csv.__file__)), str(self.baseline),
                               str(self.candidate), *arguments], capture_output=True, timeout=5,
                              env={**os.environ, "PYTHONIOENCODING": "ascii:strict"})

    def test_paired_interval_files_export_tail_and_hitch_rows(self):
        base = self.root / "base.json"
        cand = self.root / "cand.json"
        base.write_text(json.dumps([16, 100]), encoding="utf-8")
        cand.write_text(json.dumps([16, 40]), encoding="utf-8")
        rows = self.rows(self.run_intervals("--frame-intervals-base", str(base), "--frame-intervals-candidate", str(cand)))
        interval = {row["name"]: row for row in rows if row["kind"] == "interval"}
        self.assertEqual(float(interval["hitches_100ms"]["baseline"]), 1)
        self.assertEqual(float(interval["hitches_100ms"]["candidate"]), 0)
        self.assertEqual(interval["hitches_100ms"]["unit"], "count")
        self.assertEqual(float(interval["p99_ms"]["baseline"]), 100)
        self.assertEqual(float(interval["p99_ms"]["candidate"]), 40)
        self.assertEqual(interval["p99_ms"]["unit"], "ms")
        self.assertEqual(interval["one_pct_low_fps"]["unit"], "fps")
        self.assertEqual(interval["hitches_100ms_per_min"]["unit"], "events/min")

    def test_frame_output_handle_excludes_other_outputs(self):
        path = self.root / "timing.log"
        path.write_text("[FrameTiming] output=1 flip_interval_ms=16\n"
                        "[FrameTiming] output=11 flip_interval_ms=100\n", encoding="utf-8")
        rows = self.rows(self.run_intervals("--frame-intervals-base", str(path), "--frame-intervals-candidate", str(path),
                                            "--frame-output-handle", "1"))
        interval = {row["name"]: row for row in rows if row["kind"] == "interval"}
        self.assertEqual(float(interval["p99_ms"]["baseline"]), 16)
        self.assertEqual(float(interval["hitches_100ms"]["candidate"]), 0)
        self.assertIn("Frame intervals selected for output handle 1.", [row["name"] for row in rows if row["kind"] == "note"])

    def test_replay_intervals_include_zero_milliseconds(self):
        base = self.root / "base.json"
        cand = self.root / "cand.json"
        base.write_text(json.dumps({"frame_ms": {"each": [0, 0, 16, 52]}}), encoding="utf-8")
        cand.write_text(json.dumps({"frame_ms": {"each": [0, 0]}}), encoding="utf-8")
        args = ("--frame-intervals-base", str(base), "--frame-intervals-candidate", str(cand))
        rows = {row["name"]: row for row in self.rows(self.run_csv(*args)) if row["kind"] == "interval"}
        self.assertEqual(float(rows["count"]["baseline"]), 4)
        self.assertEqual(float(rows["mean_ms"]["baseline"]), 17)
        self.assertEqual(float(rows["p50_ms"]["baseline"]), 0)
        self.assertAlmostEqual(float(rows["hitches_50ms_per_min"]["baseline"]), 60000 / 68)
        self.assertAlmostEqual(float(rows["one_pct_low_fps"]["baseline"]), 1000 / 52)
        self.assertEqual(float(rows["hitches_50ms"]["candidate"]), 0)
        for name in ("hitches_50ms_per_min", "hitches_100ms_per_min", "one_pct_low_fps"):
            self.assertEqual([rows[name][key] for key in ("candidate", "change", "change_pct")], ["", "", ""])
        base.write_text("0,16", encoding="utf-8")
        self.assertEqual(self.run_csv(*args).returncode, 2)

    def test_one_interval_file_is_refused_without_csv(self):
        base = self.root / "base.json"
        base.write_text(json.dumps([16, 100]), encoding="utf-8")
        result = self.run_intervals("--frame-intervals-base", str(base))
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, b"")
        self.assertNotIn(b"Traceback", result.stderr)

    def test_omitted_interval_options_keep_the_export_unchanged(self):
        rows = self.rows(self.run_intervals())
        self.assertFalse(any(row["kind"] == "interval" for row in rows))

    def test_duplicate_json_field_does_not_emit_an_ambiguous_csv(self):
        baseline = json.dumps(self.before).replace(
            '"commit": "abc123"', '"commit": "wrong", "commit": "abc123"', 1)
        self.baseline.write_text(baseline + "\n", encoding="utf-8")
        self.candidate.write_text(json.dumps(self.after) + "\n", encoding="utf-8")
        result = subprocess.run(
            [sys.executable, str(Path(performance_csv.__file__)), str(self.baseline), str(self.candidate)],
            capture_output=True, timeout=5)
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, b"")
        self.assertIn(b"duplicate JSON field: 'commit'", result.stderr)
        self.assertNotIn(b"Traceback", result.stderr)

    def test_trace_selection_uses_the_existing_jsonl_selection_contract(self):
        self.baseline.write_text(json.dumps(self.before) + "\n" + json.dumps(self.after) + "\n", encoding="utf-8")
        self.candidate.write_bytes(self.baseline.read_bytes())
        result = subprocess.run([sys.executable, str(Path(performance_csv.__file__)), str(self.baseline), str(self.candidate),
                                 "--baseline-trace", self.before["trace"], "--candidate-trace", self.after["trace"]],
                                capture_output=True, timeout=5)
        rows = self.rows(result)
        commit = next(row for row in rows if row["kind"] == "capture" and row["name"] == "commit")
        self.assertEqual((commit["baseline"], commit["candidate"]), (self.before["commit"], self.after["commit"]))

    def test_line_selector_can_be_combined_with_trace_selector_for_the_other_input(self):
        self.before["trace"] = ""
        other = dict(self.after, trace="")
        self.baseline.write_text(json.dumps(other) + "\n\n" + json.dumps(self.before) + "\n", encoding="utf-8")
        self.candidate.write_text(json.dumps(self.after) + "\n", encoding="utf-8")
        result = subprocess.run(
            [sys.executable, str(Path(performance_csv.__file__)), str(self.baseline), str(self.candidate),
             "--baseline-line", "3", "--candidate-trace", self.after["trace"]], capture_output=True, timeout=5)
        rows = self.rows(result)
        commit = next(row for row in rows if row["kind"] == "capture" and row["name"] == "commit")
        self.assertEqual((commit["baseline"], commit["candidate"]), (self.before["commit"], self.after["commit"]))

    def test_default_output_retains_raw_format_byte_for_byte(self):
        report = performance_compare.compare(self.before, self.after)
        default_render = performance_csv.render_csv(report)
        explicit_false_render = performance_csv.render_csv(report, spreadsheet_safe=False)
        self.assertEqual(default_render, explicit_false_render)
        result = self.run_csv()
        self.assertEqual(result.stdout.decode("utf-8"), default_render)
        self.assertNotIn('"', default_render.splitlines()[0])
        minimal = {
            "baseline": {"commit": "a", "trace": "x", "presents": 1, "window": {"ms": 10}},
            "candidate": {"commit": "b", "trace": "y", "presents": 2, "window": {"ms": 20}},
            "metrics_ms": {}, "top_phases_ms_per_frame": {}, "worker_busy_pct": {},
            "configuration_differences": {}, "notes": [],
        }
        self.assertEqual(performance_csv.render_csv(minimal),
                         "kind,name,unit,baseline,candidate,change,change_pct\r\n"
                         "capture,commit,,a,b,,\r\n"
                         "capture,trace,,x,y,,\r\n"
                         "capture,presents,count,1,2,,\r\n"
                         "capture,window.ms,ms,10,20,,\r\n")

    def test_spreadsheet_safe_help_text(self):
        result = subprocess.run([sys.executable, str(Path(performance_csv.__file__)), "--help"],
                                capture_output=True, timeout=5, text=True)
        self.assertEqual(result.returncode, 0)
        self.assertIn("--spreadsheet-safe", result.stdout)
        self.assertIn("opt-in tab prefix changes text cells; spreadsheet behavior varies and save/reopen not guaranteed", " ".join(result.stdout.split()))

    def test_spreadsheet_safe_quotes_text_and_preserves_numeric_and_empty_cells(self):
        self.before["worker_busy_pct"] = {"w1": 50, "idle": 0}
        self.after["worker_busy_pct"] = {"w1": 25, "new": 10}
        report = performance_compare.compare(self.before, self.after)
        raw_csv = performance_csv.render_csv(report, spreadsheet_safe=True)
        self.assertTrue(raw_csv.startswith('"kind","name","unit","baseline","candidate","change","change_pct"\r\n'))
        self.assertIn(',50,25,-25,-50.0\r\n', raw_csv)
        self.assertIn('"worker","new","%","",10,"",""\r\n', raw_csv)
        result = self.run_csv("--spreadsheet-safe")
        self.assertEqual(result.stdout.decode("utf-8"), raw_csv)
        reader = list(csv.reader(io.StringIO(raw_csv, newline=""), quoting=csv.QUOTE_NONNUMERIC))
        w1 = next(row for row in reader if row[0] == "worker" and row[1] == "w1")
        self.assertEqual(w1, ["worker", "w1", "%", 50.0, 25.0, -25.0, -50.0])
        new_worker = next(row for row in reader if row[0] == "worker" and row[1] == "new")
        self.assertEqual(new_worker, ["worker", "new", "%", "", 10.0, "", ""])

    def test_spreadsheet_safe_prefixes_dangerous_cells_throughout_row_types(self):
        self.before["commit"] = "=deadbeef"
        self.after["commit"] = "+cafebabe"
        self.before["trace"] = "-base.json.gz"
        self.after["trace"] = "@cand.json.gz"
        self.before["top_phases_ms_per_frame"] = {"+phase": 10}
        self.after["top_phases_ms_per_frame"] = {"+phase": 20}
        self.before["worker_busy_pct"] = {"-worker": 10}
        self.after["worker_busy_pct"] = {"-worker": 20}
        self.after["driver"] = "=driver_candidate"
        self.before["env"]["@CONFIG"] = "+base_env"
        self.after["env"]["@CONFIG"] = "-cand_env"
        self.before["env"]["APOSTROPHE"] = "'benign_apostrophe'"
        self.after["env"]["APOSTROPHE"] = "'benign_apostrophe'"
        report = performance_compare.compare(self.before, self.after)
        report["configuration_differences"]["=config_key"] = {"baseline": "base_val", "candidate": "cand_val"}
        report["notes"].append("-custom dangerous note")
        raw_csv = performance_csv.render_csv(report, spreadsheet_safe=True)
        reader = list(csv.reader(io.StringIO(raw_csv, newline="")))
        commit_row = next(row for row in reader if row[0] == "capture" and row[1] == "commit")
        self.assertEqual((commit_row[3], commit_row[4]), ("\t=deadbeef", "\t+cafebabe"))
        trace_row = next(row for row in reader if row[0] == "capture" and row[1] == "trace")
        self.assertEqual((trace_row[3], trace_row[4]), ("\t-base.json.gz", "\t@cand.json.gz"))
        phase_row = next(row for row in reader if row[0] == "phase")
        self.assertEqual(phase_row[1], "\t+phase")
        worker_row = next(row for row in reader if row[0] == "worker")
        self.assertEqual(worker_row[1], "\t-worker")
        driver_row = next(row for row in reader if row[0] == "configuration" and row[1] == "driver")
        self.assertEqual(driver_row[4], "\t=driver_candidate")
        config_row = next(row for row in reader if row[0] == "configuration" and row[1] == "env.@CONFIG")
        self.assertEqual((config_row[3], config_row[4]), ("\t+base_env", "\t-cand_env"))
        dangerous_key_row = next(row for row in reader if row[0] == "configuration" and row[1] == "\t=config_key")
        self.assertEqual((dangerous_key_row[3], dangerous_key_row[4]), ("base_val", "cand_val"))
        note_row = next(row for row in reader if row[0] == "note" and "-custom dangerous note" in row[1])
        self.assertEqual(note_row[1], "\t-custom dangerous note")
        benign_note = next(row for row in reader if row[0] == "note" and "Changes are candidate minus baseline" in row[1])
        self.assertFalse(benign_note[1].startswith("\t"))

    def test_spreadsheet_safe_triggers_whitespace_controls_and_fullwidth(self):
        cases = [
            ("   =formula", "\t   =formula"),
            ("   +calc", "\t   +calc"),
            ("   -value", "\t   -value"),
            ("   @mention", "\t   @mention"),
            ("\uff1dformula", "\t\uff1dformula"),
            ("\uff0bcalc", "\t\uff0bcalc"),
            ("\uff0dvalue", "\t\uff0dvalue"),
            ("\uff20mention", "\t\uff20mention"),
            ("   \uff1dindented", "\t   \uff1dindented"),
            ("\tcommand", "\t\tcommand"),
            ("\rcommand", "\t\rcommand"),
            ("\ncommand", "\t\ncommand"),
            ("\r\ncommand", "\t\r\ncommand"),
            ("  \tpreceded", "\t  \tpreceded"),
            ("  \rpreceded", "\t  \rpreceded"),
            ("  \npreceded", "\t  \npreceded"),
            ("hello", "hello"),
            ("hello\tworld", "hello\tworld"),
            ("Driver, \"phase\"\r\n\u6e2c\u8a66", "Driver, \"phase\"\r\n\u6e2c\u8a66"),
            ("'single'", "'single'"),
            (None, "<missing>"),
            ("<missing>", "\\<missing>"),
            ("\\<missing>", "\\\\<missing>"),
            ("   ", "   "),
        ]
        for candidate_val, expected_val in cases:
            report = {
                "baseline": {"commit": "c", "trace": "t", "presents": 1, "window": {"ms": 10.0}},
                "candidate": {"commit": "c", "trace": "t", "presents": 1, "window": {"ms": 10.0}},
                "metrics_ms": {},
                "top_phases_ms_per_frame": {},
                "worker_busy_pct": {},
                "configuration_differences": {"field": {"baseline": "base", "candidate": candidate_val}},
                "notes": [],
            }
            raw_csv = performance_csv.render_csv(report, spreadsheet_safe=True)
            reader = list(csv.reader(io.StringIO(raw_csv, newline="")))
            cfg_row = next(row for row in reader if row[0] == "configuration")
            self.assertEqual(cfg_row[4], expected_val)

    def test_spreadsheet_safe_configuration_cell_marker_encoding_preserved(self):
        self.before.pop("cpu", None)
        self.after["cpu"] = "<missing>"
        self.before["env"]["SLASH"] = r"\<missing>"
        self.after["env"].pop("SLASH", None)
        self.after["env"]["DANGEROUS_SLASH"] = r"\-dangerous"
        self.before["env"].pop("DANGEROUS_SLASH", None)
        rows = list(csv.reader(io.StringIO(self.run_csv("--spreadsheet-safe").stdout.decode("utf-8"), newline="")))
        cpu = next(row for row in rows if row[0] == "configuration" and row[1] == "cpu")
        env = next(row for row in rows if row[0] == "configuration" and row[1] == "env.SLASH")
        slash = next(row for row in rows if row[0] == "configuration" and row[1] == "env.DANGEROUS_SLASH")
        self.assertEqual((cpu[3], cpu[4]), ("<missing>", r"\<missing>"))
        self.assertEqual((env[3], env[4]), (r"\\<missing>", "<missing>"))
        self.assertEqual((slash[3], slash[4]), ("<missing>", r"\\-dangerous"))


class SafeCellTests(unittest.TestCase):
    def test_formula_and_control_prefixes_get_a_leading_tab(self):
        for value in ("=1+1", "+1", "-1", "@SUM(A1)", "  =x", "\tx", "\rx", "\nx", "\uff1dx", "\uff0bx", "\uff0dx", "\uff20x"):
            with self.subTest(value=value):
                self.assertEqual(performance_csv.safe_cell(value), "\t" + value)

    def test_ordinary_values_are_unchanged(self):
        for value in ("abc", "1-2", " x", "", 5, 2.5, None):
            with self.subTest(value=value):
                self.assertEqual(performance_csv.safe_cell(value), value)

class CellEscapeTests(unittest.TestCase):
    def test_safe_cell_prefixes_formula_triggers_with_a_tab(self):
        for value in ('=1+1', '+x', '-y', '@z'):
            with self.subTest(value=value):
                self.assertEqual(performance_csv.safe_cell(value), '\t' + value)
        self.assertEqual(performance_csv.safe_cell('plain'), 'plain')
        self.assertEqual(performance_csv.safe_cell(3), 3)

    def test_configuration_cell_names_missing_values_and_escapes_backslashes(self):
        self.assertEqual(performance_csv.configuration_cell(None), '<missing>')
        self.assertEqual(performance_csv.configuration_cell('<missing>'), '\\<missing>')
        self.assertEqual(performance_csv.configuration_cell('\\lead'), '\\\\lead')
        self.assertEqual(performance_csv.configuration_cell('value'), 'value')


if __name__ == "__main__":
    unittest.main()
