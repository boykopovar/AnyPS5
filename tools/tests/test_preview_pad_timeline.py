import copy
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pad_timeline
import preview_pad_timeline


DOCUMENT = {"version": 1, "events": [{"at_ms": 10, "hold_ms": 25, "buttons": ["cross"]},
                                     {"at_ms": 50, "hold_ms": 10, "buttons": ["release"]}]}


class TimelinePreviewTests(unittest.TestCase):
    def test_unavailable_stdout_and_failed_broken_pipe_fallback_are_clean(self):
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            timeline.write_text(json.dumps(DOCUMENT), encoding="utf-8")
            for options in ([], ["--json"]):
                with patch.object(preview_pad_timeline.sys, "stdout", None):
                    self.assertEqual(preview_pad_timeline.main([str(timeline), *options]), 0)

            class BrokenPipe:
                def write(self, text):
                    raise BrokenPipeError()

                def flush(self):
                    pass

            with patch.object(preview_pad_timeline.sys, "stdout", BrokenPipe()), \
                    patch("pad_input.os.open", side_effect=OSError("null device unavailable")):
                self.assertEqual(preview_pad_timeline.main([str(timeline), "--json"]), 0)

    def test_timing_summary_totals_scheduled_intervals_and_neighboring_gap(self):
        document = {"version": 1, "events": [
            {"at_ms": 10, "hold_ms": 5, "buttons": ["cross"]},
            {"at_ms": 35, "hold_ms": 10, "buttons": ["release"]},
        ]}
        result = preview_pad_timeline.preview(document, timing_summary=True)
        self.assertEqual(result["duration_ms"], 45)
        self.assertEqual(result["timing_summary"], {
            "initial_delay_ms": 10, "scheduled_hold_ms": 15, "between_event_idle_ms": 20,
            "longest_gap": {"start_ms": 15, "end_ms": 35, "duration_ms": 20,
                            "previous_event_index": 0, "next_event_index": 1}})
        repeated = preview_pad_timeline.preview(document, repeat=2, gap_ms=7, timing_summary=True)
        self.assertEqual(repeated["timing_summary"]["between_event_idle_ms"], 57)
        self.assertEqual(repeated["timing_summary"]["longest_gap"]["duration_ms"], 20)
        self.assertNotIn("timing_summary", preview_pad_timeline.preview(document))

    def test_timing_summary_cli_supports_json_and_text(self):
        document = {"version": 1, "events": [
            {"at_ms": 10, "hold_ms": 5, "buttons": ["cross"]},
            {"at_ms": 35, "hold_ms": 10, "buttons": ["release"]},
        ]}
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            timeline.write_text(json.dumps(document), encoding="utf-8")
            result = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), "--json", "--timing-summary"],
                                    capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(json.loads(result.stdout)["timing_summary"]["scheduled_hold_ms"], 15)
            text = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), "--timing-summary"],
                                  capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(text.returncode, 0, text.stderr)
            self.assertIn("20 ms between events", text.stdout)

    def test_annotated_repeats_identify_iteration_and_source_row(self):
        document = {"version": 1, "events": [
            {"at_ms": 5, "hold_ms": 10, "buttons": ["cross"]},
            {"at_ms": 20, "hold_ms": 5, "buttons": ["circle"]},
        ]}
        result = preview_pad_timeline.preview(document, repeat=3, gap_ms=7, annotate_events=True)
        self.assertEqual((result["events"][4]["iteration"], result["events"][4]["source_index"]), (3, 0))
        self.assertEqual(result["events"][4]["at_ms"], 69)
        self.assertNotIn("iteration", preview_pad_timeline.preview(document, repeat=3)["events"][4])

    def test_annotated_repeat_cli_preserves_compiled_timestamps(self):
        document = {"version": 1, "events": [
            {"at_ms": 5, "hold_ms": 10, "buttons": ["cross"]},
            {"at_ms": 20, "hold_ms": 5, "buttons": ["circle"]},
        ]}
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            timeline.write_text(json.dumps(document), encoding="utf-8")
            result = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), "--repeat", "3",
                                     "--gap-ms", "7", "--annotate-events", "--json"], capture_output=True,
                                    text=True, encoding="utf-8", timeout=5)
            self.assertEqual(result.returncode, 0, result.stderr)
            event = json.loads(result.stdout)["events"][4]
            self.assertEqual((event["at_ms"], event["iteration"], event["source_index"]), (69, 3, 0))

    def test_longest_button_hold_merges_contiguous_rows_but_not_gaps(self):
        document = {"version": 1, "events": [
            {"at_ms": 0, "hold_ms": 40, "buttons": ["cross"]},
            {"at_ms": 40, "hold_ms": 20, "buttons": ["cross", "l1"]},
        ]}
        result = preview_pad_timeline.preview(document, button_holds=True)
        self.assertEqual(result["button_holds"], [
            {"button": "l1", "longest_hold_ms": 20}, {"button": "cross", "longest_hold_ms": 60}])
        document["events"][1]["at_ms"] = 41
        result = preview_pad_timeline.preview(document, button_holds=True)
        self.assertEqual(result["button_holds"], [
            {"button": "l1", "longest_hold_ms": 20}, {"button": "cross", "longest_hold_ms": 40}])
        self.assertNotIn("button_holds", preview_pad_timeline.preview(document))

    def test_longest_button_hold_cli_reports_json_and_text(self):
        document = {"version": 1, "events": [
            {"at_ms": 0, "hold_ms": 40, "buttons": ["cross"]},
            {"at_ms": 40, "hold_ms": 20, "buttons": ["cross", "l1"]},
        ]}
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            timeline.write_text(json.dumps(document), encoding="utf-8")
            for options in (("--json",), ()):
                result = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline),
                                         "--button-holds", *options], capture_output=True, text=True,
                                        encoding="utf-8", timeout=5)
                self.assertEqual(result.returncode, 0, result.stderr)
                if options:
                    holds = json.loads(result.stdout)["button_holds"]
                    self.assertEqual(holds[-1], {"button": "cross", "longest_hold_ms": 60})
                else:
                    self.assertIn("cross 60 ms", result.stdout)

    def test_at_ms_uses_half_open_intervals_and_distinguishes_neutral_events(self):
        document = {"version": 1, "events": [
            {"at_ms": 5, "hold_ms": 10, "buttons": ["cross"]},
            {"at_ms": 15, "hold_ms": 4, "buttons": []},
        ]}
        result = preview_pad_timeline.preview(document, at_ms=4)
        self.assertEqual(result["timeline_state"], {"at_ms": 4, "state": "idle"})
        for timestamp in (5, 14):
            state = preview_pad_timeline.preview(document, at_ms=timestamp)["timeline_state"]
            self.assertEqual((state["state"], state["buttons"], state["event_index"]), ("event", 0x4000, 0))
        neutral = preview_pad_timeline.preview(document, at_ms=15)["timeline_state"]
        self.assertEqual((neutral["state"], neutral["buttons"], neutral["event_index"]), ("event", 0, 1))
        self.assertEqual(preview_pad_timeline.preview(document, at_ms=19)["timeline_state"]["state"], "idle")
        with self.assertRaisesRegex(ValueError, "non-negative"):
            preview_pad_timeline.preview(document, at_ms=-1)

    def test_at_ms_cli_reports_event_and_idle_in_json_and_text(self):
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            timeline.write_text(json.dumps({"version": 1, "events": [{"at_ms": 5, "hold_ms": 10, "buttons": ["cross"]}]}),
                                encoding="utf-8")
            event = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), "--at-ms", "5"],
                                   capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(event.returncode, 0, event.stderr)
            self.assertIn("State at 5 ms: event 0 0x4000", event.stdout)
            idle = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), "--json", "--at-ms", "15"],
                                  capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(idle.returncode, 0, idle.stderr)
            self.assertEqual(json.loads(idle.stdout)["timeline_state"], {"at_ms": 15, "state": "idle"})
            invalid = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), "--at-ms", "-1"],
                                     capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(invalid.returncode, 2)
            self.assertIn("non-negative", invalid.stderr)

    def test_byte_budget_reports_exact_encoded_size_with_maximum_sequence_width(self):
        document = {"version": 1, "events": [{"at_ms": 0, "hold_ms": 1, "buttons": [], "left_stick": [255, 128]}]}
        result = preview_pad_timeline.preview(document, repeat=3, gap_ms=20, byte_budget=True)
        compiled = pad_timeline.compile_timeline(document, pad_timeline.MAX_SEQUENCE, repeat=3, gap_ms=20)
        budget = result["byte_budget"]
        self.assertEqual(budget["encoded_bytes"], len(compiled.encode("ascii")))
        self.assertEqual(budget["remaining_bytes"], 65536 - len(compiled.encode("ascii")))
        self.assertEqual(budget["encoded_bytes"] + budget["remaining_bytes"], 65536)
        self.assertEqual(budget["sequence_width"], 20)

    def test_byte_budget_cli_is_opt_in_and_reports_capacity(self):
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            timeline.write_text(json.dumps(DOCUMENT), encoding="utf-8")
            default = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline)], capture_output=True,
                                     text=True, encoding="utf-8", timeout=5)
            self.assertEqual(default.returncode, 0, default.stderr)
            self.assertFalse(any("Command bytes:" in line for line in default.stdout.splitlines()))
            result = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), "--json", "--byte-budget"],
                                    capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(result.returncode, 0, result.stderr)
            budget = json.loads(result.stdout)["byte_budget"]
            self.assertEqual(budget["encoded_bytes"] + budget["remaining_bytes"], 65536)

    def test_button_names_are_optional_and_follow_button_order(self):
        document = {"version": 1, "events": [
            {"at_ms": 0, "hold_ms": 10, "buttons": ["cross", "r1"]},
            {"at_ms": 20, "hold_ms": 10, "buttons": [], "left_stick": [255, 128]},
        ]}
        plain = preview_pad_timeline.preview(document)
        named = preview_pad_timeline.preview(document, button_names=True)
        self.assertNotIn("button_names", plain["events"][0])
        self.assertEqual(named["events"][0]["button_names"], ["r1", "cross"])
        self.assertEqual(named["events"][0]["buttons"], 0x4800)
        self.assertEqual(named["events"][1]["button_names"], [])
        self.assertEqual(named["events"][1]["left_stick"], [255, 128])

    def test_button_names_cli_supports_json_and_text_without_changing_default(self):
        document = {"version": 1, "events": [{"at_ms": 0, "hold_ms": 10, "buttons": ["cross", "r1"]}]}
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            timeline.write_text(json.dumps(document), encoding="utf-8")
            default = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline)],
                                     capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(default.returncode, 0, default.stderr)
            self.assertEqual(default.stdout.splitlines()[-1], "0 10 0x4800")
            text = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), "--button-names"],
                                  capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(text.returncode, 0, text.stderr)
            self.assertEqual(text.stdout.splitlines()[-1], "0 10 0x4800 [r1, cross]")
            data = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), "--json", "--button-names"],
                                  capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(data.returncode, 0, data.stderr)
            self.assertEqual(json.loads(data.stdout)["events"][0]["button_names"], ["r1", "cross"])

    def test_cli_accepts_utf8_bom_without_changing_input(self):
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            timeline.write_text(json.dumps(DOCUMENT), encoding="utf-8-sig")
            original = timeline.read_bytes()
            for options in ([], ["--json"]):
                result = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), *options],
                                        capture_output=True, timeout=5)
                self.assertEqual(result.returncode, 0, result.stderr)
                if options:
                    self.assertEqual(json.loads(result.stdout), preview_pad_timeline.preview(DOCUMENT))
                else:
                    self.assertIn(b"Preview only: 2 events", result.stdout)
                self.assertEqual(timeline.read_bytes(), original)

    def test_repetition_and_gap_match_the_production_compiler(self):
        result = preview_pad_timeline.preview(DOCUMENT, repeat=2, gap_ms=20)
        self.assertEqual(result["event_count"], 4)
        self.assertEqual(result["duration_ms"], 140)
        self.assertEqual([event["at_ms"] for event in result["events"]], [10, 50, 90, 130])
        self.assertEqual([event["buttons"] for event in result["events"]], [pad_timeline.BUTTONS["cross"], 0] * 2)
        compiled = pad_timeline.compile_timeline(DOCUMENT, 999, repeat=2, gap_ms=20)
        self.assertEqual([list(map(int, line.split())) for line in compiled.splitlines()[1:]],
                         [[event["at_ms"], event["hold_ms"], event["buttons"]] for event in result["events"]])

    def test_preview_lists_leading_and_inter_event_idle_intervals(self):
        document = {"version": 1, "events": [
            {"at_ms": 50, "hold_ms": 20, "buttons": ["cross"]},
            {"at_ms": 100, "hold_ms": 15, "buttons": ["release"]},
        ]}
        result = preview_pad_timeline.preview(document)
        self.assertEqual(result["idle_intervals"], [
            {"start_ms": 0, "end_ms": 50}, {"start_ms": 70, "end_ms": 100},
        ])
        touching = {"version": 1, "events": [
            {"at_ms": 0, "hold_ms": 10, "buttons": ["cross"]},
            {"at_ms": 10, "hold_ms": 5, "buttons": ["release"]},
        ]}
        self.assertEqual(preview_pad_timeline.preview(touching)["idle_intervals"], [])

    def test_poll_interval_flags_short_holds_and_repeat_boundary_gaps_only(self):
        document = {"version": 1, "events": [
            {"at_ms": 0, "hold_ms": 10, "buttons": ["cross"]},
            {"at_ms": 100, "hold_ms": 100, "buttons": ["release"]},
            {"at_ms": 300, "hold_ms": 16, "buttons": ["r1"]},
        ]}
        result = preview_pad_timeline.preview(document, repeat=2, gap_ms=5, poll_interval_ms=16)
        self.assertEqual(result["sampling_warnings"], [
            {"kind": "hold", "event_index": 0, "start_ms": 0, "duration_ms": 10},
            {"kind": "idle", "start_ms": 316, "duration_ms": 5},
            {"kind": "hold", "event_index": 3, "start_ms": 321, "duration_ms": 10},
        ])
        self.assertEqual(result["poll_interval_ms"], 16)
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            timeline.write_text(json.dumps(document), encoding="utf-8")
            cli = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), "--repeat", "2",
                                  "--gap-ms", "5", "--poll-interval-ms", "16", "--json"],
                                 capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(cli.returncode, 0, cli.stderr)
            self.assertEqual(json.loads(cli.stdout), result)
            text = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), "--repeat", "2",
                                   "--gap-ms", "5", "--poll-interval-ms", "16"],
                                  capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(text.returncode, 0, text.stderr)
            self.assertIn("State-only polling every 16 ms may miss these short intervals:", text.stdout)
            self.assertIn("event 0 at 0 ms: 10 ms hold", text.stdout)
            self.assertIn("idle [316, 321) ms: 5 ms", text.stdout)
            for interval in ("0", "-1"):
                invalid = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline),
                                          "--poll-interval-ms", interval], capture_output=True, text=True,
                                         encoding="utf-8", timeout=5)
                self.assertEqual(invalid.returncode, 2)
                self.assertEqual(invalid.stdout, "")
                self.assertIn("positive integer", invalid.stderr)

    def test_start_delay_offsets_preview_once_and_preserves_repeat_period(self):
        result = preview_pad_timeline.preview(DOCUMENT, repeat=2, gap_ms=20, start_delay_ms=500)
        self.assertEqual([event["at_ms"] for event in result["events"]], [510, 550, 590, 630])
        self.assertEqual(result["duration_ms"], 640)
        self.assertEqual(result["idle_intervals"], [
            {"start_ms": 0, "end_ms": 510}, {"start_ms": 535, "end_ms": 550},
            {"start_ms": 560, "end_ms": 590}, {"start_ms": 615, "end_ms": 630},
        ])
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            timeline.write_text(json.dumps(DOCUMENT), encoding="utf-8")
            cli = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), "--repeat", "2",
                                  "--gap-ms", "20", "--start-delay-ms", "500", "--json"],
                                 capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(cli.returncode, 0, cli.stderr)
            self.assertEqual(json.loads(cli.stdout), result)

    def test_stick_positions_are_previewed(self):
        document = {"version": 1, "events": [{"at_ms": 0, "hold_ms": 300, "buttons": [], "left_stick": [255, 128]},
                                             {"at_ms": 400, "hold_ms": 100, "buttons": ["cross"]}]}
        result = preview_pad_timeline.preview(document)
        self.assertEqual(result["events"][0], {"at_ms": 0, "hold_ms": 300, "buttons": 0, "left_stick": [255, 128], "right_stick": [128, 128]})
        self.assertEqual(result["events"][1], {"at_ms": 400, "hold_ms": 100, "buttons": pad_timeline.BUTTONS["cross"]})

    def test_cli_text_output_lists_stick_positions(self):
        document = {"version": 1, "events": [{"at_ms": 0, "hold_ms": 300, "buttons": [], "left_stick": [255, 128]},
                                             {"at_ms": 400, "hold_ms": 100, "buttons": ["cross"]}]}
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            timeline.write_text(json.dumps(document), encoding="utf-8")
            result = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline)],
                                    capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout.splitlines(), [
                "Preview only: 2 events, ending at 500 ms. No controller command file was written.",
                "Idle intervals: [300, 400) ms.",
                "at_ms hold_ms button_mask",
                "0 300 0x0 left [255, 128] right [128, 128]",
                f"400 100 0x{pad_timeline.BUTTONS['cross']:x}"])

    def test_missing_timeline_is_a_usage_error_without_a_preview(self):
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "missing.json"
            for options in ([], ["--json"]):
                with self.subTest(options=options):
                    result = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), *options],
                                            capture_output=True, text=True, encoding="utf-8", timeout=5)
                    self.assertEqual(result.returncode, 2)
                    self.assertEqual(result.stdout, "")
                    self.assertTrue(result.stderr.startswith("preview_pad_timeline.py: "), result.stderr)
                    self.assertIn("missing.json", result.stderr)
                    self.assertNotIn("Traceback", result.stderr)
                    self.assertEqual(list(Path(directory).iterdir()), [])

    def test_cli_previews_without_creating_or_changing_command_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline = root / "timeline.json"
            timeline.write_text(json.dumps(DOCUMENT), encoding="utf-8")
            command = root / "commands.txt"
            original = b"777 0 100\n"
            command.write_bytes(original)
            before = {path.name: (path.read_bytes(), path.stat().st_mtime_ns) for path in root.iterdir()}
            for options in ([], ["--json"]):
                result = subprocess.run([sys.executable, str(Path(preview_pad_timeline.__file__)), str(timeline),
                                         "--repeat", "2", "--gap-ms", "20", *options], capture_output=True,
                                        env={**os.environ, "PYTHONIOENCODING": "ascii:strict"}, timeout=5)
                self.assertEqual(result.returncode, 0, result.stderr.decode("utf-8"))
                if options:
                    value = json.loads(result.stdout)
                    self.assertTrue(value["preview"])
                    self.assertEqual(value["event_count"], 4)
                    self.assertNotIn("sequence", value)
                else:
                    self.assertIn(b"Preview only: 4 events", result.stdout)
                    self.assertNotIn(b"APS5_PAD_TIMELINE", result.stdout)
                self.assertEqual({path.name: (path.read_bytes(), path.stat().st_mtime_ns) for path in root.iterdir()}, before)

    def test_existing_validation_errors_remain_errors(self):
        for field, value in (("at_ms", 0), ("hold_ms", 0), ("buttons", ["unknown"])):
            document = copy.deepcopy(DOCUMENT)
            document["events"][1][field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                preview_pad_timeline.preview(document)
        for repeat, gap in ((0, 20), (1, -1), (4097, 0)):
            with self.subTest(repeat=repeat, gap=gap), self.assertRaises(ValueError):
                preview_pad_timeline.preview(DOCUMENT, repeat, gap)

    def test_cli_distinguishes_event_overlap_from_one_hour_overrun(self):
        cases = (
            ({"version": 1, "events": [
                {"at_ms": 0, "hold_ms": 100, "buttons": ["cross"]},
                {"at_ms": 95, "hold_ms": 10, "buttons": ["release"]},
            ]}, "events[1] [95, 105) ms overlaps events[0] [0, 100) ms by 5 ms"),
            ({"version": 1, "events": [
                {"at_ms": 3599999, "hold_ms": 10, "buttons": ["cross"]},
            ]}, "one-hour limit is 3600000 ms; events[0] ends at 3600009 ms"),
        )
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            for document, message in cases:
                with self.subTest(message=message):
                    timeline.write_text(json.dumps(document), encoding="utf-8")
                    result = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), "--json"],
                                            capture_output=True, text=True, encoding="utf-8", timeout=5)
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertIn(message, result.stderr)
                    self.assertEqual(result.stdout, "")

    def test_preview_accounts_for_full_command_header(self):
        document = {"version": 1, "events": [{"at_ms": 0, "hold_ms": 1, "buttons": ["cross"],
                                                "left_stick": [255, 255], "right_stick": [255, 255]}]}
        self.assertEqual(preview_pad_timeline.preview(document, repeat=2296, gap_ms=0)["event_count"], 2296)
        with self.assertRaisesRegex(ValueError, "largest legal repeat is 2296"):
            preview_pad_timeline.preview(document, repeat=2297, gap_ms=0)

    def test_bad_json_and_invalid_events_return_usage_errors_without_a_preview(self):
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            for text in ("{", json.dumps({"version": 1, "events": []})):
                timeline.write_text(text, encoding="utf-8")
                result = subprocess.run([sys.executable, str(Path(preview_pad_timeline.__file__)), str(timeline), "--json"],
                                        capture_output=True, timeout=5)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, b"")
                self.assertIn(str(timeline).encode("utf-8"), result.stderr)
                self.assertNotIn(b"Traceback", result.stderr)

    def test_duplicate_json_fields_are_not_previewed(self):
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            timeline.write_text('{"version":1,"events":[{"at_ms":0,"hold_ms":100,"buttons":["cross"],"buttons":["circle"]}]}',
                                encoding="utf-8")
            result = subprocess.run([sys.executable, str(Path(preview_pad_timeline.__file__)), str(timeline), "--json"],
                                    capture_output=True, timeout=5)
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertIn(b"duplicate timeline field 'buttons'", result.stderr)
            self.assertEqual(result.stdout, b"")


    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            timeline = Path(directory) / "timeline.json"
            timeline.write_text(json.dumps(DOCUMENT), encoding="utf-8")
            for options in ([], ["--json"]):
                with self.subTest(options=options):
                    read_fd, write_fd = os.pipe()
                    os.close(read_fd)
                    try:
                        result = subprocess.run([sys.executable, preview_pad_timeline.__file__, str(timeline), *options],
                                                stdout=write_fd, stderr=subprocess.PIPE)
                    finally:
                        os.close(write_fd)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stderr, b"")


if __name__ == "__main__":
    unittest.main()
